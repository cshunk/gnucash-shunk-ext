/********************************************************************\
 * gnc-cloud-s3-store.cpp -- Keeps book files in an S3 bucket.     *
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

#include "gnc-cloud-s3-store.hpp"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

#include <curl/curl.h>
#include <glib.h>

#include "gnc-cloud-files.hpp"

namespace fs = std::filesystem;

namespace gnc::cloud
{

namespace
{

using Kind = StoreError::Kind;

constexpr const char* md5_header = "x-amz-meta-gnc-md5";
constexpr const char* empty_sha256 = "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855";
constexpr int max_attempts = 3;
/* Enough for any answer but a file. */
constexpr size_t max_body = 65536;

bool
only_has (const std::string& text, const char* others)
{
    return std::all_of (text.begin (), text.end (), [others] (char c)
    {
        return g_ascii_islower (c) || g_ascii_isdigit (c) || std::string_view {others}.contains (c);
    });
}

std::string
trim_slashes (const std::string& text)
{
    auto first = text.find_first_not_of ('/');
    return first == text.npos ? "" : text.substr (first, text.find_last_not_of ('/') - first + 1);
}

/* S3 signatures need everything but these characters encoded. */
std::string
encode_path (const std::string& path)
{
    std::string result;
    for (unsigned char c : path)
    {
        if (c < 128 && (g_ascii_isalnum (c) || std::string_view {"-._~/"}.contains (c)))
            result += c;
        else
        {
            char code[4];
            std::snprintf (code, sizeof code, "%%%02X", c);
            result += code;
        }
    }
    return result;
}

/* The content of the first such element in an S3 answer, which is simple enough for this. */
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

/* Check the endpoint, and return it without a slash at the end. */
std::string
checked_endpoint (const std::string& endpoint)
{
    std::unique_ptr<CURLU, decltype (&curl_url_cleanup)> url {curl_url (), curl_url_cleanup};
    auto part = [&url] (CURLUPart which) -> std::string
    {
        char *text = nullptr;
        if (curl_url_get (url.get (), which, &text, 0) != CURLUE_OK)
            return {};
        std::string result {text};
        curl_free (text);
        return result;
    };
    if (curl_url_set (url.get (), CURLUPART_URL, endpoint.c_str (), 0) != CURLUE_OK ||
        part (CURLUPART_PATH) != "/" || !part (CURLUPART_QUERY).empty () ||
        !part (CURLUPART_FRAGMENT).empty () || !part (CURLUPART_USER).empty ())
        throw StoreError {Kind::failed, "The endpoint isn't a web address: " + endpoint};

    auto scheme = part (CURLUPART_SCHEME), host = part (CURLUPART_HOST), port = part (CURLUPART_PORT);
    auto is_here = host == "localhost" || host == "127.0.0.1" || host == "[::1]";
    if (scheme != "https" && !(scheme == "http" && is_here))
        throw StoreError {Kind::failed, "The endpoint must start with https://"};
    return scheme + "://" + host + (port.empty () ? "" : ":" + port);
}

} // namespace

struct S3Store::Request
{
    const char* method;
    std::string path;                       ///< Encoded, starting with the bucket.
    std::vector<std::string> headers {};
    std::string sha256 {empty_sha256};      ///< Of the content sent.
    const fs::path* source {};              ///< The file to send, if any.
    const fs::path* dest {};                ///< Where to write the content received, if it's a file.
};

struct S3Store::Response
{
    long status {};
    std::map<std::string, std::string> headers;     ///< With names in lower case.
    std::string body;                               ///< Unless it was written to a file.

    std::string header (const std::string& name) const
    {
        auto it = headers.find (name);
        return it == headers.end () ? "" : it->second;
    }

    Version version () const
    {
        Version result {header ("etag"), header (md5_header), 0};
        if (result.id.empty ())
            throw StoreError {Kind::failed, "The store didn't say which version of the file it has"};
        if (result.md5.size () != 32 || !only_has (result.md5, ""))
            result.md5.clear ();
        result.modified = std::max<time_t> (curl_getdate (header ("last-modified").c_str (), nullptr), 0);
        return result;
    }
};

namespace
{

/* What the callbacks below work with. */
struct Transfer
{
    CURL* curl;
    std::map<std::string, std::string>& headers;
    std::string& body;
    std::ifstream in;
    std::ofstream out;
};

size_t
receive_header (char* data, size_t, size_t size, void* user)
{
    auto transfer = static_cast<Transfer*> (user);
    std::string line {data, size};
    /* Each answer starts afresh, such as the real one after "100 Continue". */
    if (line.starts_with ("HTTP/"))
        transfer->headers.clear ();
    if (auto colon = line.find (':'); colon != line.npos)
    {
        std::string name = line.substr (0, colon), value = line.substr (colon + 1);
        std::transform (name.begin (), name.end (), name.begin (), g_ascii_tolower);
        auto first = value.find_first_not_of (" \t\r\n");
        transfer->headers[name] = first == value.npos
            ? "" : value.substr (first, value.find_last_not_of (" \t\r\n") - first + 1);
    }
    return size;
}

size_t
receive_body (char* data, size_t, size_t size, void* user)
{
    auto transfer = static_cast<Transfer*> (user);
    long status = 0;
    curl_easy_getinfo (transfer->curl, CURLINFO_RESPONSE_CODE, &status);
    if (transfer->out.is_open () && status == 200)
        return transfer->out.write (data, size) ? size : 0;
    transfer->body.append (data, std::min (size, max_body - transfer->body.size ()));
    return size;
}

size_t
send_body (char* data, size_t, size_t size, void* user)
{
    auto transfer = static_cast<Transfer*> (user);
    transfer->in.read (data, size);
    return transfer->in.bad () ? CURL_READFUNC_ABORT : transfer->in.gcount ();
}

int
rewind_body (void* user, curl_off_t offset, int origin)
{
    auto transfer = static_cast<Transfer*> (user);
    transfer->in.clear ();
    return origin == SEEK_SET && transfer->in.seekg (offset) ? CURL_SEEKFUNC_OK : CURL_SEEKFUNC_FAIL;
}

[[noreturn]] void
throw_file_error (const char* what, const fs::path& path)
{
    throw fs::filesystem_error {what, path, std::make_error_code (std::errc::io_error)};
}

} // namespace

S3Store::S3Store (S3Settings settings, CredentialSource credentials)
    : m_settings {std::move (settings)}, m_credentials {std::move (credentials)}
{
    static std::once_flag once;
    std::call_once (once, [] { curl_global_init (CURL_GLOBAL_DEFAULT); });

    m_settings.endpoint = checked_endpoint (m_settings.endpoint);
    m_settings.folder = trim_slashes (m_settings.folder);
    auto& bucket = m_settings.bucket;
    if (bucket.size () < 3 || bucket.size () > 63 || !only_has (bucket, ".-") ||
        bucket.contains ("..") || bucket.starts_with ('.'))
        throw StoreError {Kind::failed, "This isn't a bucket name: " + bucket};
    /* These have a special meaning in web addresses. */
    auto parts = "/" + m_settings.folder + "/";
    if (parts.contains ("/./") || parts.contains ("/../"))
        throw StoreError {Kind::failed, "This folder name can't be used: " + m_settings.folder};
    if (m_settings.region.empty () || !only_has (m_settings.region, "-"))
        throw StoreError {Kind::failed, "This isn't a region: " + m_settings.region};
}

std::string
S3Store::identity () const
{
    return "s3:" + m_settings.endpoint + "/" + m_settings.bucket + "/" + m_settings.folder;
}

std::string
S3Store::object_path (const std::string& name) const
{
    return encode_path ("/" + m_settings.bucket + "/" +
                        (m_settings.folder.empty () ? "" : m_settings.folder + "/") + name);
}

S3Store::Response
S3Store::send_once (const Request& request) const
{
    auto credentials = m_credentials ();
    std::unique_ptr<CURL, decltype (&curl_easy_cleanup)> handle {curl_easy_init (), curl_easy_cleanup};
    auto curl = handle.get ();
    if (!curl)
        throw StoreError {Kind::failed, "Cannot start a transfer"};

    Response response;
    Transfer transfer {curl, response.headers, response.body, {}, {}};
    char error[CURL_ERROR_SIZE] {};

    curl_slist* list = nullptr;
    auto add = [&list] (const std::string& header) { list = curl_slist_append (list, header.c_str ()); };
    for (const auto& header : request.headers)
        add (header);
    add ("x-amz-content-sha256: " + request.sha256);
    if (!credentials.session_token.empty ())
        add ("x-amz-security-token: " + credentials.session_token);
    std::unique_ptr<curl_slist, decltype (&curl_slist_free_all)> headers {list, curl_slist_free_all};

    auto url = m_settings.endpoint + request.path;
    auto signing = "aws:amz:" + m_settings.region + ":s3";
    auto user = credentials.key_id + ":" + credentials.secret;
    curl_easy_setopt (curl, CURLOPT_URL, url.c_str ());
    curl_easy_setopt (curl, CURLOPT_PROTOCOLS_STR, url.starts_with ("https:") ? "https" : "http");
    curl_easy_setopt (curl, CURLOPT_AWS_SIGV4, signing.c_str ());
    curl_easy_setopt (curl, CURLOPT_USERPWD, user.c_str ());
    curl_easy_setopt (curl, CURLOPT_HTTPHEADER, headers.get ());
    curl_easy_setopt (curl, CURLOPT_USERAGENT, "GnuCash");
    curl_easy_setopt (curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt (curl, CURLOPT_ERRORBUFFER, error);
#ifdef G_OS_WIN32
    /* Trust what Windows trusts, wherever GnuCash is installed. */
    curl_easy_setopt (curl, CURLOPT_SSL_OPTIONS, static_cast<long> (CURLSSLOPT_NATIVE_CA));
#endif

    /* Give up on a store that doesn't answer. A user may be waiting to open a file. */
    curl_easy_setopt (curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt (curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt (curl, CURLOPT_LOW_SPEED_TIME, request.source ? 60L : 20L);

    curl_easy_setopt (curl, CURLOPT_HEADERFUNCTION, receive_header);
    curl_easy_setopt (curl, CURLOPT_HEADERDATA, &transfer);
    curl_easy_setopt (curl, CURLOPT_WRITEFUNCTION, receive_body);
    curl_easy_setopt (curl, CURLOPT_WRITEDATA, &transfer);

    if (request.dest)
    {
        transfer.out.open (*request.dest, std::ios::binary | std::ios::trunc);
        if (!transfer.out)
            throw_file_error ("cannot write", *request.dest);
    }
    if (request.source)
    {
        transfer.in.open (*request.source, std::ios::binary);
        if (!transfer.in)
            throw_file_error ("cannot read", *request.source);
        curl_easy_setopt (curl, CURLOPT_UPLOAD, 1L);
        curl_easy_setopt (curl, CURLOPT_INFILESIZE_LARGE,
                          static_cast<curl_off_t> (fs::file_size (*request.source)));
        curl_easy_setopt (curl, CURLOPT_READFUNCTION, send_body);
        curl_easy_setopt (curl, CURLOPT_READDATA, &transfer);
        curl_easy_setopt (curl, CURLOPT_SEEKFUNCTION, rewind_body);
        curl_easy_setopt (curl, CURLOPT_SEEKDATA, &transfer);
    }
    else if (std::string_view {request.method} == "HEAD")
        curl_easy_setopt (curl, CURLOPT_NOBODY, 1L);
    else
        curl_easy_setopt (curl, CURLOPT_CUSTOMREQUEST, request.method);

    auto result = curl_easy_perform (curl);
    if (request.dest)
    {
        transfer.out.close ();
        if (!transfer.out)
            throw_file_error ("cannot write", *request.dest);
    }
    if (result != CURLE_OK)
        throw StoreError {Kind::unreachable, *error ? error : curl_easy_strerror (result)};
    curl_easy_getinfo (curl, CURLINFO_RESPONSE_CODE, &response.status);
    return response;
}

/* Send a request, again if the store is busy. Being offline isn't retried, so that the user finds out
 * quickly. */
S3Store::Response
S3Store::send (const Request& request) const
{
    auto delay = m_settings.retry_delay;
    for (int attempt = 1;; ++attempt)
    {
        auto response = send_once (request);
        auto status = response.status;
        /* S3 answers 409 when two conditional uploads meet. */
        auto is_busy = status == 409 || status == 429 || status == 500 || status == 502 ||
            status == 503 || status == 504;
        /* S3 can also find out that a copy failed after it has answered 200. */
        if (status == 200 && xml_element (response.body, "Code") == "InternalError")
            is_busy = true;
        if (!is_busy || attempt == max_attempts)
            return response;
        std::this_thread::sleep_for (delay);
        delay *= 2;
    }
}

/* Throw the error that an answer stands for. The answer itself is never logged or shown whole, because
 * S3 puts parts of the request in it. */
void
S3Store::fail (const Response& response) const
{
    auto code = xml_element (response.body, "Code");
    if (code == "PreconditionFailed" || response.status == 412)
        throw StoreError {Kind::changed, "The file in the store has changed"};
    if (code == "ExpiredToken" || code == "TokenRefreshRequired")
        throw StoreError {Kind::not_signed_in, "The sign-in to the store has ended"};
    if (code == "InvalidAccessKeyId" || code == "SignatureDoesNotMatch" || code == "InvalidToken")
        throw StoreError {Kind::not_signed_in, "The store doesn't accept the access key or its secret"};
    if (code == "AccessDenied" || (code.empty () && response.status == 403))
        throw StoreError {Kind::failed, "The store refused access to the file"};
    if (code == "NoSuchBucket")
        throw StoreError {Kind::failed, "There is no bucket named " + m_settings.bucket};
    if (code == "RequestTimeTooSkewed")
        throw StoreError {Kind::failed, "This computer's clock is wrong, so the store refused access"};
    if (auto region = response.header ("x-amz-bucket-region");
        !region.empty () && region != m_settings.region && only_has (region, "-"))
        throw StoreError {Kind::failed, "The bucket is in another region: " + region};

    auto message = xml_element (response.body, "Message");
    throw StoreError {Kind::failed, "The store answered with error " +
                      std::to_string (response.status) + (code.empty () ? "" : " (" + code + ")") +
                      (message.empty () ? "" : ": " + message)};
}

std::optional<Version>
S3Store::current (const std::string& name)
{
    auto path = object_path (name);
    auto response = send ({"HEAD", path});
    if (response.status == 200)
        return response.version ();

    /* The answer to HEAD has no details, so ask again in a way that gives them. This is what tells a
     * missing file from a missing bucket. */
    response = send ({"GET", path, {"Range: bytes=0-0"}});
    if (response.status == 404 && xml_element (response.body, "Code") != "NoSuchBucket")
        return std::nullopt;
    fail (response);
}

Version
S3Store::download (const std::string& name, const fs::path& dest)
{
    Request request {"GET", object_path (name)};
    request.dest = &dest;
    auto response = send (request);
    if (response.status == 404 && xml_element (response.body, "Code") != "NoSuchBucket")
        throw StoreError {Kind::failed, "There is no such file in the store"};
    if (response.status != 200)
        fail (response);
    return response.version ();
}

void
S3Store::archive (const std::string& name, const std::string& history_name,
                  const std::string& expected)
{
    auto source = object_path (name);
    auto wanted = from_utf8 (history_name);
    for (int i = 1; i < 100; ++i)
    {
        auto candidate = to_utf8 (wanted.stem ()) + (i == 1 ? "" : "-" + std::to_string (i)) +
            to_utf8 (wanted.extension ());
        /* Not every service checks the condition on the copy, so look first. */
        if (current ("history/" + candidate))
            continue;

        Request request {"PUT", object_path ("history/" + candidate),
                         {"x-amz-copy-source: " + source, "x-amz-copy-source-if-match: " + expected,
                          "If-None-Match: *"}};
        auto response = send (request);
        if (response.status == 501)
        {
            request.headers.pop_back ();
            response = send (request);
        }
        if (response.status == 200 && xml_element (response.body, "Code").empty ())
            return;
        if (response.status != 412)
            fail (response);
        /* Either the file has changed, or something else has just taken the name. */
        auto version = current (name);
        if (!version || version->id != expected)
            fail (response);
    }
    throw StoreError {Kind::failed, "There are too many files named " + history_name};
}

Version
S3Store::upload (const std::string& name, const fs::path& source,
                 const std::optional<std::string>& expected)
{
    auto md5 = file_md5 (source);
    Request request {"PUT", object_path (name)};
    request.sha256 = file_sha256 (source);
    request.source = &source;
    request.headers = {std::string {md5_header} + ": " + md5,
                       expected ? "If-Match: " + *expected : "If-None-Match: *"};

    auto response = send (request);
    if (response.status == 200)
    {
        response.headers[md5_header] = md5;
        auto version = response.version ();
        version.modified = std::time (nullptr);
        return version;
    }
    /* If an answer was lost and the request sent again, the upload is itself the change. */
    if (response.status == 412)
        if (auto version = current (name); version && version->md5 == md5)
            return *version;
    /* The file was to be replaced, but is gone. */
    if (response.status == 404 && expected && xml_element (response.body, "Code") == "NoSuchKey")
        throw StoreError {Kind::changed, "The file in the store has been deleted"};
    fail (response);
}

} // namespace gnc::cloud
