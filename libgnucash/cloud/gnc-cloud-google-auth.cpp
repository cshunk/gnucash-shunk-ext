/********************************************************************\
 * gnc-cloud-google-auth.cpp -- Gets AWS credentials with a Google  *
 * sign-in.                                                         *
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

#include "gnc-cloud-google-auth.hpp"

#include <algorithm>
#include <memory>
#include <sstream>

#include <boost/property_tree/json_parser.hpp>
#include <boost/property_tree/ptree.hpp>
#include <glib.h>

#include "gnc-cloud-http.hpp"
#include "gnc-cloud-secrets.hpp"

namespace gnc::cloud
{

namespace
{

using Kind = StoreError::Kind;
using Clock = std::chrono::system_clock;
namespace pt = boost::property_tree;

/* Renew credentials this long before they expire, so that a long upload can finish with them. */
constexpr std::chrono::minutes aws_margin {10};
constexpr std::chrono::minutes google_margin {5};

/* AWS's time, such as 2026-12-24T01:02:03Z. */
std::optional<Clock::time_point>
parse_time (const std::string& text)
{
    std::unique_ptr<GDateTime, decltype (&g_date_time_unref)>
        time {g_date_time_new_from_iso8601 (text.c_str (), nullptr), g_date_time_unref};
    if (!time)
        return std::nullopt;
    return Clock::from_time_t (g_date_time_to_unix (time.get ()));
}

std::string
describe (const GoogleAccount& account)
{
    return account.email.empty () ? account.id : account.email + ", whose Google account ID is " + account.id;
}

} // namespace

std::string
sts_url (const std::string& region)
{
    if (region.empty () || !std::all_of (region.begin (), region.end (), [] (char c)
    {
        return g_ascii_islower (c) || g_ascii_isdigit (c) || c == '-';
    }))
        throw StoreError {Kind::failed, "This isn't a region: " + region};
    return "https://sts." + region + ".amazonaws.com/";
}

TemporaryCredentials
assume_role (const std::string& url, const std::string& role_arn, const std::string& id_token,
             const GoogleAccount& account)
{
    if (!role_arn.starts_with ("arn:") || !role_arn.contains (":role/"))
        throw StoreError {Kind::failed, "This isn't the ARN of an AWS role: " + role_arn};
    /* AWS asks for at most an hour unless the role allows more, and these roles don't. */
    auto response = http::post_form (http::checked_url (url, false), {
            {"Action", "AssumeRoleWithWebIdentity"}, {"Version", "2011-06-15"},
            {"RoleArn", role_arn}, {"RoleSessionName", "gnucash"}, {"DurationSeconds", "3600"},
            {"WebIdentityToken", id_token}});

    using http::xml_element;
    if (response.status == 200)
    {
        TemporaryCredentials result {{xml_element (response.body, "AccessKeyId"),
                                      xml_element (response.body, "SecretAccessKey"),
                                      xml_element (response.body, "SessionToken")}, {}};
        if (result.credentials.key_id.empty () || result.credentials.secret.empty () ||
            result.credentials.session_token.empty ())
            throw StoreError {Kind::failed, "AWS's sign-in service didn't give credentials"};
        /* Never trust them for longer than was asked, whatever this computer's clock says. */
        auto most = Clock::now () + std::chrono::hours {1};
        auto expires = parse_time (xml_element (response.body, "Expiration"));
        result.expires = std::min (expires.value_or (most), most);
        return result;
    }

    auto code = xml_element (response.body, "Code");
    if (code == "AccessDenied")
        throw StoreError {Kind::failed, "AWS doesn't let " + describe (account) + " use the role " +
                          role_arn + ". The role must list that Google account ID, and this app's "
                          "Google client ID."};
    if (code == "InvalidIdentityToken" || code == "ExpiredTokenException")
        throw StoreError {Kind::not_signed_in, "AWS didn't accept the sign-in with Google (" + code + ")"};
    if (code == "IDPCommunicationError")
        throw StoreError {Kind::unreachable, "AWS couldn't check the sign-in with Google. Try again later."};
    auto message = xml_element (response.body, "Message");
    throw StoreError {Kind::failed, "AWS's sign-in service answered with error " +
                      std::to_string (response.status) + (code.empty () ? "" : " (" + code + ")") +
                      (message.empty () ? "" : ": " + message)};
}

SavedSignIn
SavedSignIn::in_credential_storage (const std::string& client_id)
{
    auto name = "google-sign-in:" + client_id;
    auto wrap = [] (auto action)
    {
        try
        {
            return action ();
        }
        catch (const SecretsError& error)
        {
            throw StoreError {Kind::failed, error.what ()};
        }
    };
    return {[=] { return wrap ([&] { return secrets::find (name); }); },
            [=] (const std::string& value) { wrap ([&] { secrets::store (name, value); }); },
            [=] { wrap ([&] { secrets::remove (name); }); }};
}

GoogleAuth::GoogleAuth (Settings settings, SavedSignIn saved)
    : m_settings {std::move (settings)}, m_saved {std::move (saved)}
{
}

std::optional<GoogleAuth::Saved>
GoogleAuth::load_saved ()
{
    auto text = m_saved.load ();
    if (!text)
        return std::nullopt;
    try
    {
        pt::ptree tree;
        std::istringstream in {*text};
        pt::read_json (in, tree);
        Saved saved {tree.get<std::string> ("refresh_token", ""),
                     {tree.get<std::string> ("account_id", ""), tree.get<std::string> ("email", "")}};
        if (!saved.refresh_token.empty ())
            return saved;
    }
    catch (const pt::json_parser_error&)
    {
    }
    return std::nullopt;
}

void
GoogleAuth::save (const Saved& saved)
{
    pt::ptree tree;
    tree.put ("refresh_token", saved.refresh_token);
    tree.put ("account_id", saved.account.id);
    tree.put ("email", saved.account.email);
    std::ostringstream out;
    pt::write_json (out, tree, false);
    m_saved.save (out.str ());
}

/* An ID token that lasts a few minutes more, renewed if it doesn't or if renew is set. */
const GoogleTokens&
GoogleAuth::id_token (bool renew)
{
    if (!renew && m_tokens && m_tokens->expires - Clock::now () > google_margin)
        return *m_tokens;
    auto saved = load_saved ();
    if (!saved)
        throw StoreError {Kind::not_signed_in, "This computer isn't signed in with Google"};
    GoogleTokens tokens;
    try
    {
        tokens = refresh_google (m_settings.client, saved->refresh_token);
    }
    catch (const StoreError& error)
    {
        /* It will never work again, so the next sign-in has to be in the browser. */
        if (error.kind () == Kind::not_signed_in)
        {
            m_saved.remove ();
            m_tokens.reset ();
        }
        throw;
    }
    if (!tokens.refresh_token.empty () || tokens.account.email != saved->account.email ||
        tokens.account.id != saved->account.id)
        save ({tokens.refresh_token.empty () ? saved->refresh_token : tokens.refresh_token,
               tokens.account});
    m_tokens = std::move (tokens);
    return *m_tokens;
}

S3Credentials
GoogleAuth::credentials ()
{
    std::lock_guard lock {m_mutex};
    if (m_aws && m_aws->expires - Clock::now () > aws_margin)
        return m_aws->credentials;

    for (bool renew : {false, true})
    {
        const auto& tokens = id_token (renew);
        try
        {
            m_aws = assume_role (m_settings.sts_url, m_settings.role_arn, tokens.id_token, tokens.account);
            return m_aws->credentials;
        }
        catch (const StoreError& error)
        {
            /* The ID token may have been refused for its age, so try once with a new one. */
            if (error.kind () != Kind::not_signed_in || renew)
                throw;
        }
    }
    throw StoreError {Kind::not_signed_in, "This computer isn't signed in with Google"};
}

bool
GoogleAuth::has_sign_in ()
{
    std::lock_guard lock {m_mutex};
    return (m_tokens && m_tokens->expires - Clock::now () > google_margin) || load_saved ();
}

std::optional<GoogleAccount>
GoogleAuth::account ()
{
    std::lock_guard lock {m_mutex};
    if (m_tokens)
        return m_tokens->account;
    if (auto saved = load_saved ())
        return saved->account;
    return std::nullopt;
}

void
GoogleAuth::signed_in (const GoogleTokens& tokens)
{
    std::lock_guard lock {m_mutex};
    m_aws.reset ();
    m_tokens = tokens;
    if (!tokens.refresh_token.empty ())
        save ({tokens.refresh_token, tokens.account});
    else if (auto saved = load_saved ())
        /* Google gives a refresh token only the first time, so keep the one from then. */
        save ({saved->refresh_token, tokens.account});
}

void
GoogleAuth::sign_out ()
{
    std::lock_guard lock {m_mutex};
    auto saved = load_saved ();
    m_aws.reset ();
    m_tokens.reset ();
    m_saved.remove ();
    if (saved)
        revoke_google (m_settings.client, saved->refresh_token);
}

} // namespace gnc::cloud
