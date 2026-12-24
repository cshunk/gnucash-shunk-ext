/********************************************************************\
 * gnc-cloud-google.cpp -- Signs in with Google, in the browser.    *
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

#include "gnc-cloud-google.hpp"

#include <memory>
#include <sstream>
#include <vector>

#include <boost/property_tree/json_parser.hpp>
#include <boost/property_tree/ptree.hpp>
#include <gio/gio.h>

#ifdef G_OS_WIN32
#include <windows.h>
#include <bcrypt.h>
#else
#include <unistd.h>
#ifdef __APPLE__
#include <sys/random.h>
#endif
#endif

#include "gnc-cloud-http.hpp"
#include "gnc-cloud-store.hpp"

namespace gnc::cloud
{

namespace
{

using Kind = StoreError::Kind;
using Clock = std::chrono::system_clock;
namespace pt = boost::property_tree;

std::string
base64url (const unsigned char* data, size_t size)
{
    std::unique_ptr<char, decltype (&g_free)> encoded {g_base64_encode (data, size), g_free};
    std::string result {encoded.get ()};
    for (auto& c : result)
        c = c == '+' ? '-' : c == '/' ? '_' : c;
    return result.substr (0, result.find ('='));
}

std::string
from_base64url (std::string text)
{
    for (auto& c : text)
        c = c == '-' ? '+' : c == '_' ? '/' : c;
    text.append ((4 - text.size () % 4) % 4, '=');
    gsize size = 0;
    std::unique_ptr<guchar, decltype (&g_free)>
        decoded {g_base64_decode (text.c_str (), &size), g_free};
    return {reinterpret_cast<const char*> (decoded.get ()), size};
}

/* Random text that can't be guessed, from the operating system. */
std::string
random_text (size_t bytes)
{
    std::vector<unsigned char> data (bytes);
#ifdef G_OS_WIN32
    auto ok = BCryptGenRandom (nullptr, data.data (), static_cast<ULONG> (bytes),
                               BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
#else
    auto ok = getentropy (data.data (), bytes) == 0;
#endif
    if (!ok)
        throw StoreError {Kind::failed, "This computer can't make the random numbers for a sign-in"};
    return base64url (data.data (), data.size ());
}

std::string
sha256_base64url (const std::string& text)
{
    std::unique_ptr<GChecksum, decltype (&g_checksum_free)>
        checksum {g_checksum_new (G_CHECKSUM_SHA256), g_checksum_free};
    g_checksum_update (checksum.get (), reinterpret_cast<const guchar*> (text.data ()), text.size ());
    guint8 digest[32];
    gsize size = sizeof digest;
    g_checksum_get_digest (checksum.get (), digest, &size);
    return base64url (digest, size);
}

std::string
escape (const std::string& text)
{
    std::unique_ptr<char, decltype (&g_free)>
        result {g_uri_escape_string (text.c_str (), nullptr, FALSE), g_free};
    return result.get ();
}

pt::ptree
read_json (const std::string& text)
{
    pt::ptree tree;
    try
    {
        std::istringstream in {text};
        pt::read_json (in, tree);
    }
    catch (const pt::json_parser_error&)
    {
    }
    return tree;
}

/* Tokens from Google's answer to a request for them. */
GoogleTokens
tokens_from (const http::Response& response, const GoogleClient& client, bool refreshing)
{
    auto tree = read_json (response.body);
    if (response.status != 200)
    {
        auto error = tree.get<std::string> ("error", "");
        if (refreshing && error == "invalid_grant")
            throw StoreError {Kind::not_signed_in, "Google has ended this computer's sign-in"};
        if (error == "invalid_client" || error == "unauthorized_client")
            throw StoreError {Kind::failed, "Google doesn't accept the client ID or its secret"};
        auto details = tree.get<std::string> ("error_description", "");
        throw StoreError {Kind::failed, "Google answered with error " + std::to_string (response.status) +
                          (error.empty () ? "" : " (" + error + ")") +
                          (details.empty () ? "" : ": " + details)};
    }

    GoogleTokens tokens;
    tokens.id_token = tree.get<std::string> ("id_token", "");
    tokens.refresh_token = tree.get<std::string> ("refresh_token", "");
    if (tokens.id_token.empty ())
        throw StoreError {Kind::failed, "Google didn't say who signed in"};
    /* Relative, so that this computer's clock doesn't matter. */
    tokens.expires = Clock::now () + std::chrono::seconds {tree.get<long> ("expires_in", 3600)};
    tokens.account = account_of (tokens.id_token, client.id);
    return tokens;
}

void
send_page (GSocket* socket, const char* status, const std::string& text)
{
    auto body = "<!DOCTYPE html><html><head><meta charset=\"utf-8\"><title>GnuCash</title></head>"
        "<body style=\"font-family: sans-serif; margin: 3em\"><p>" + text + "</p></body></html>";
    auto answer = std::string {"HTTP/1.1 "} + status + "\r\nContent-Type: text/html; charset=utf-8\r\n"
        "Content-Length: " + std::to_string (body.size ()) + "\r\nConnection: close\r\n"
        "Cache-Control: no-store\r\n\r\n" + body;
    g_socket_send (socket, answer.data (), answer.size (), nullptr, nullptr);
}

/* The first line and headers of a request, or empty if none arrives in time. */
std::string
read_request (GSocket* socket)
{
    std::string request;
    char buffer[1024];
    while (request.size () < 16384 && !request.contains ("\r\n\r\n"))
    {
        auto size = g_socket_receive (socket, buffer, sizeof buffer, nullptr, nullptr);
        if (size <= 0)
            return {};
        request.append (buffer, size);
    }
    return request;
}

} // namespace

BrowserSignIn::BrowserSignIn (GoogleClient client) : m_client {std::move (client)}
{
    if (m_client.id.empty () || m_client.secret.empty ())
        throw StoreError {Kind::failed, "The Google client ID and its secret are needed to sign in"};
    m_client.auth_url = http::checked_url (m_client.auth_url, false);
    m_client.token_url = http::checked_url (m_client.token_url, false);

    GError* error = nullptr;
    m_socket = g_socket_new (G_SOCKET_FAMILY_IPV4, G_SOCKET_TYPE_STREAM, G_SOCKET_PROTOCOL_TCP, &error);
    std::unique_ptr<GSocketAddress, decltype (&g_object_unref)>
        address {g_inet_socket_address_new_from_string ("127.0.0.1", 0),
                 reinterpret_cast<void (*)(void*)> (g_object_unref)};
    if (m_socket)
        g_socket_set_blocking (m_socket, FALSE);
    if (!m_socket || !g_socket_bind (m_socket, address.get (), FALSE, &error) ||
        !g_socket_listen (m_socket, &error))
    {
        std::string reason = error ? error->message : "";
        g_clear_error (&error);
        if (m_socket)
            g_object_unref (m_socket);
        throw StoreError {Kind::failed, "Can't wait for the browser to come back: " + reason};
    }
    std::unique_ptr<GSocketAddress, decltype (&g_object_unref)>
        local {g_socket_get_local_address (m_socket, nullptr),
               reinterpret_cast<void (*)(void*)> (g_object_unref)};
    auto port = g_inet_socket_address_get_port (G_INET_SOCKET_ADDRESS (local.get ()));

    m_verifier = random_text (48);
    m_state = random_text (24);
    m_redirect = "http://127.0.0.1:" + std::to_string (port);
    m_url = m_client.auth_url + (m_client.auth_url.contains ('?') ? "&" : "?") +
        "client_id=" + escape (m_client.id) +
        "&redirect_uri=" + escape (m_redirect) +
        "&response_type=code&scope=openid%20email" +
        "&code_challenge=" + sha256_base64url (m_verifier) + "&code_challenge_method=S256" +
        "&state=" + m_state;
}

BrowserSignIn::~BrowserSignIn ()
{
    g_socket_close (m_socket, nullptr);
    g_object_unref (m_socket);
}

/* Answer the browser until it brings the code, which proves that the user signed in. */
std::string
BrowserSignIn::wait_for_code (std::chrono::steady_clock::time_point deadline)
{
    while (true)
    {
        if (m_cancelled)
            throw StoreError {Kind::not_signed_in, "The sign-in with Google was cancelled"};
        if (std::chrono::steady_clock::now () > deadline)
            throw StoreError {Kind::not_signed_in, "The sign-in with Google wasn't finished in time"};
        if (!g_socket_condition_timed_wait (m_socket, G_IO_IN, 200000, nullptr, nullptr))
            continue;
        std::unique_ptr<GSocket, decltype (&g_object_unref)>
            client {g_socket_accept (m_socket, nullptr, nullptr),
                    reinterpret_cast<void (*)(void*)> (g_object_unref)};
        if (!client)
            continue;
        /* Don't let a connection that sends nothing hold up the one that matters. */
        g_socket_set_blocking (client.get (), TRUE);
        g_socket_set_timeout (client.get (), 3);
        auto request = read_request (client.get ());

        /* Only "GET /?..." can be the browser coming back. */
        std::string target;
        if (request.starts_with ("GET "))
            target = request.substr (4, request.find (' ', 4) - 4);
        if (!target.starts_with ("/?"))
        {
            send_page (client.get (), "404 Not Found", "Not found.");
            continue;
        }
        std::unique_ptr<GHashTable, decltype (&g_hash_table_unref)>
            params {g_uri_parse_params (target.c_str () + 2, -1, "&", G_URI_PARAMS_WWW_FORM, nullptr),
                    g_hash_table_unref};
        auto param = [&params] (const char* name) -> std::string
        {
            auto value = params ? static_cast<const char*> (g_hash_table_lookup (params.get (), name))
                                : nullptr;
            return value ? value : "";
        };
        /* Something else on this computer could send a request, but it can't know the state. */
        if (param ("state") != m_state)
        {
            send_page (client.get (), "400 Bad Request", "This isn't the sign-in that GnuCash started.");
            continue;
        }
        if (auto error = param ("error"); !error.empty ())
        {
            send_page (client.get (), "200 OK", "GnuCash wasn't signed in. You can close this page.");
            throw StoreError {Kind::not_signed_in, error == "access_denied"
                              ? "The sign-in with Google was declined"
                              : "Google didn't finish the sign-in (" + error + ")"};
        }
        if (auto code = param ("code"); !code.empty ())
        {
            send_page (client.get (), "200 OK",
                       "You're signed in with Google. You can close this page and go back to GnuCash.");
            return code;
        }
        send_page (client.get (), "400 Bad Request", "Google didn't send what GnuCash needs.");
    }
}

GoogleTokens
BrowserSignIn::finish (std::chrono::seconds limit)
{
    auto code = wait_for_code (std::chrono::steady_clock::now () + limit);
    auto response = http::post_form (m_client.token_url, {
            {"code", code}, {"client_id", m_client.id}, {"client_secret", m_client.secret},
            {"redirect_uri", m_redirect}, {"grant_type", "authorization_code"},
            {"code_verifier", m_verifier}});
    return tokens_from (response, m_client, false);
}

GoogleTokens
refresh_google (const GoogleClient& client, const std::string& refresh_token)
{
    auto response = http::post_form (http::checked_url (client.token_url, false), {
            {"client_id", client.id}, {"client_secret", client.secret},
            {"refresh_token", refresh_token}, {"grant_type", "refresh_token"}});
    return tokens_from (response, client, true);
}

void
revoke_google (const GoogleClient& client, const std::string& token)
{
    try
    {
        http::post_form (http::checked_url (client.revoke_url, false), {{"token", token}});
    }
    catch (const StoreError&)
    {
    }
}

GoogleAccount
account_of (const std::string& id_token, const std::string& client_id)
{
    auto first = id_token.find ('.'), second = id_token.find ('.', first + 1);
    if (first == id_token.npos || second == id_token.npos)
        throw StoreError {Kind::failed, "Google's answer doesn't say who signed in"};
    auto claims = read_json (from_base64url (id_token.substr (first + 1, second - first - 1)));
    GoogleAccount account {claims.get<std::string> ("sub", ""), claims.get<std::string> ("email", "")};
    if (account.id.empty ())
        throw StoreError {Kind::failed, "Google's answer doesn't say who signed in"};
    if (claims.get<std::string> ("aud", "") != client_id)
        throw StoreError {Kind::failed, "Google's sign-in is for another app"};
    return account;
}

} // namespace gnc::cloud
