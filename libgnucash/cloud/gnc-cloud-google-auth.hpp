/********************************************************************\
 * gnc-cloud-google-auth.hpp -- Gets AWS credentials with a Google  *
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

#ifndef GNC_CLOUD_GOOGLE_AUTH_HPP
#define GNC_CLOUD_GOOGLE_AUTH_HPP

#include <chrono>
#include <functional>
#include <mutex>
#include <optional>
#include <string>

#include "gnc-cloud-google.hpp"
#include "gnc-cloud-s3-store.hpp"

namespace gnc::cloud
{

struct TemporaryCredentials
{
    S3Credentials credentials;
    std::chrono::system_clock::time_point expires;
};

/** The address of AWS's sign-in service (STS) for a region. */
std::string sts_url (const std::string& region);

/** Exchange a Google ID token for an AWS role's temporary credentials, with AWS's sign-in service, which
 *  needs no AWS key. Throws StoreError: not_signed_in if AWS doesn't accept the token, and failed, with
 *  the Google account ID, if the role doesn't let the account in. */
TemporaryCredentials assume_role (const std::string& sts_url, const std::string& role_arn,
                                  const std::string& id_token, const GoogleAccount& account);

/** Where a computer's Google sign-in is kept between runs: by default, the credential storage. */
struct SavedSignIn
{
    std::function<std::optional<std::string> ()> load;
    std::function<void (const std::string&)> save;
    std::function<void ()> remove;

    /** In the credential storage, under a name for the client. */
    static SavedSignIn in_credential_storage (const std::string& client_id);
};

/** Temporary AWS credentials for an S3 store, from this computer's Google sign-in.
 *
 *  It never opens the browser itself. Without a sign-in it throws StoreError (not_signed_in), and the
 *  caller can decide whether to ask the user, with BrowserSignIn, then give the result to signed_in().
 *  All of it can be used from several threads. */
class GoogleAuth
{
public:
    struct Settings
    {
        GoogleClient client;
        std::string role_arn;
        std::string sts_url;
    };

    GoogleAuth (Settings settings, SavedSignIn saved);

    const Settings& settings () const { return m_settings; }

    /** Credentials that last a few minutes more at least. They are renewed as needed, with no browser,
     *  for as long as Google keeps the saved sign-in. */
    S3Credentials credentials ();

    /** Whether there is a sign-in that may still work. */
    bool has_sign_in ();

    /** Who is signed in, if anyone. */
    std::optional<GoogleAccount> account ();

    /** Keep the result of a browser sign-in. */
    void signed_in (const GoogleTokens& tokens);

    /** Forget the sign-in on this computer, and ask Google to end it. */
    void sign_out ();

private:
    struct Saved
    {
        std::string refresh_token;
        GoogleAccount account;
    };

    std::optional<Saved> load_saved ();
    void save (const Saved& saved);
    const GoogleTokens& id_token (bool renew);

    Settings m_settings;
    SavedSignIn m_saved;
    std::mutex m_mutex;
    std::optional<GoogleTokens> m_tokens;
    std::optional<TemporaryCredentials> m_aws;
};

} // namespace gnc::cloud

#endif
