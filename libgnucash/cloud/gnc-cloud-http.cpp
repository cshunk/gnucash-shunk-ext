/********************************************************************\
 * gnc-cloud-http.cpp -- What the cloud services' clients share.    *
 *                                                                  *
 * Copyright (C) 2026 the gnucash-shunk-ext authors                 *
 *                                                                  *
 * This program is free software; you can redistribute it and/or    *
 * modify it under the terms of the GNU General Public License as   *
 * published by the Free Software Foundation; either version 2 of   *
 * the License, or (at your option) any later version.              *
 *                                                                  *
 * This program is distributed in the hope that it will be useful,  *
 * but WITHOUT ANY WARRANTY; without even the implied warranty of   *
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the    *
 * GNU General Public License for more details.                     *
 *                                                                  *
 * You should have received a copy of the GNU General Public License*
 * along with this program; if not, see                             *
 * <https://www.gnu.org/licenses/>                                  *
\********************************************************************/

#include "gnc-cloud-http.hpp"

#include <algorithm>
#include <memory>
#include <mutex>

#include <glib.h>

#include "gnc-cloud-store.hpp"

namespace gnc::cloud::http
{

namespace
{

using Kind = StoreError::Kind;

/* Enough for any answer that these clients read whole. */
constexpr size_t max_body = 65536;

size_t
receive (char* data, size_t, size_t size, void* user)
{
    auto body = static_cast<std::string*> (user);
    body->append (data, std::min (size, max_body - body->size ()));
    return size;
}

std::string
escape (const std::string& text)
{
    std::unique_ptr<char, decltype (&g_free)>
        result {g_uri_escape_string (text.c_str (), nullptr, FALSE), g_free};
    return result.get ();
}

} // namespace

void
init ()
{
    static std::once_flag once;
    std::call_once (once, [] { curl_global_init (CURL_GLOBAL_DEFAULT); });
}

std::string
checked_url (const std::string& url, bool base_only)
{
    std::unique_ptr<CURLU, decltype (&curl_url_cleanup)> parsed {curl_url (), curl_url_cleanup};
    auto part = [&parsed] (CURLUPart which) -> std::string
    {
        char *text = nullptr;
        if (curl_url_get (parsed.get (), which, &text, 0) != CURLUE_OK)
            return {};
        std::string result {text};
        curl_free (text);
        return result;
    };
    if (curl_url_set (parsed.get (), CURLUPART_URL, url.c_str (), 0) != CURLUE_OK ||
        !part (CURLUPART_FRAGMENT).empty () || !part (CURLUPART_USER).empty () ||
        (base_only && (part (CURLUPART_PATH) != "/" || !part (CURLUPART_QUERY).empty ())))
        throw StoreError {Kind::failed, "This isn't a web address that can be used: " + url};

    auto scheme = part (CURLUPART_SCHEME), host = part (CURLUPART_HOST), port = part (CURLUPART_PORT);
    auto is_here = host == "localhost" || host == "127.0.0.1" || host == "[::1]";
    if (scheme != "https" && !(scheme == "http" && is_here))
        throw StoreError {Kind::failed, "This web address must start with https://: " + url};
    if (base_only)
        return scheme + "://" + host + (port.empty () ? "" : ":" + port);
    return part (CURLUPART_URL);
}

void
set_common_options (CURL* curl, const std::string& url, char* error, long slow_seconds)
{
    curl_easy_setopt (curl, CURLOPT_URL, url.c_str ());
    curl_easy_setopt (curl, CURLOPT_PROTOCOLS_STR, url.starts_with ("https:") ? "https" : "http");
    curl_easy_setopt (curl, CURLOPT_USERAGENT, "GnuCash");
    curl_easy_setopt (curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt (curl, CURLOPT_ERRORBUFFER, error);
#ifdef G_OS_WIN32
    /* Trust what Windows trusts, wherever GnuCash is installed. */
    curl_easy_setopt (curl, CURLOPT_SSL_OPTIONS, static_cast<long> (CURLSSLOPT_NATIVE_CA));
#endif
    /* Give up on a service that doesn't answer. A user may be waiting. */
    curl_easy_setopt (curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt (curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt (curl, CURLOPT_LOW_SPEED_TIME, slow_seconds);
}

Response
post_form (const std::string& url, const Fields& fields)
{
    init ();
    std::unique_ptr<CURL, decltype (&curl_easy_cleanup)> handle {curl_easy_init (), curl_easy_cleanup};
    auto curl = handle.get ();
    if (!curl)
        throw StoreError {Kind::failed, "Cannot start a transfer"};

    std::string form;
    for (const auto& [name, value] : fields)
        form += (form.empty () ? "" : "&") + escape (name) + "=" + escape (value);

    Response response;
    char error[CURL_ERROR_SIZE] {};
    set_common_options (curl, url, error, 20L);
    curl_easy_setopt (curl, CURLOPT_POSTFIELDS, form.c_str ());
    curl_easy_setopt (curl, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t> (form.size ()));
    curl_easy_setopt (curl, CURLOPT_WRITEFUNCTION, receive);
    curl_easy_setopt (curl, CURLOPT_WRITEDATA, &response.body);

    auto result = curl_easy_perform (curl);
    /* Don't leave the sign-in in memory longer than needed. */
    std::fill (form.begin (), form.end (), '\0');
    if (result != CURLE_OK)
        throw StoreError {Kind::unreachable, *error ? error : curl_easy_strerror (result)};
    curl_easy_getinfo (curl, CURLINFO_RESPONSE_CODE, &response.status);
    return response;
}

std::string
xml_element (const std::string& xml, const std::string& name)
{
    auto start = xml.find ("<" + name + ">");
    if (start == xml.npos)
        return {};
    start += name.size () + 2;
    auto end = xml.find ("</" + name + ">", start);
    return end == xml.npos ? "" : xml.substr (start, end - start);
}

} // namespace gnc::cloud::http
