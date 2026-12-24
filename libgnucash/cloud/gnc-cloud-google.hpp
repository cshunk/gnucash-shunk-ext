/********************************************************************\
 * gnc-cloud-google.hpp -- Signs in with Google, in the browser.    *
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

#ifndef GNC_CLOUD_GOOGLE_HPP
#define GNC_CLOUD_GOOGLE_HPP

#include <atomic>
#include <chrono>
#include <string>

typedef struct _GSocket GSocket;

namespace gnc::cloud
{

/** A Google client of the "desktop app" type, which the user registers with Google. Its secret isn't
 *  really secret, since every copy of an app has it, but it is the user's, so it isn't in GnuCash. */
struct GoogleClient
{
    std::string id;
    std::string secret;
    /** Google's addresses. Tests change them. */
    std::string auth_url {"https://accounts.google.com/o/oauth2/v2/auth"};
    std::string token_url {"https://oauth2.googleapis.com/token"};
    std::string revoke_url {"https://oauth2.googleapis.com/revoke"};
};

struct GoogleAccount
{
    /** The Google account ID, which never changes. An AWS role lists the accounts it lets in by this. */
    std::string id;
    std::string email;
};

struct GoogleTokens
{
    /** Proves to AWS who signed in, to which client, until it expires. */
    std::string id_token;
    std::chrono::system_clock::time_point expires;
    /** Gets new ID tokens without the browser. Google may leave it out, if it gave one before. */
    std::string refresh_token;
    GoogleAccount account;
};

/** One sign-in in the browser, using PKCE and a redirect to this computer. It asks only for the user's
 *  Google account ID and email.
 *
 *  Waiting for it blocks, so do that in another thread. Throws StoreError: not_signed_in if the user
 *  doesn't finish, failed if Google refuses. */
class BrowserSignIn
{
public:
    explicit BrowserSignIn (GoogleClient client);
    ~BrowserSignIn ();
    BrowserSignIn (const BrowserSignIn&) = delete;
    BrowserSignIn& operator= (const BrowserSignIn&) = delete;

    /** The page to open in the browser. */
    const std::string& url () const { return m_url; }

    /** Wait for the browser to come back, then get the tokens. Gives up after limit. */
    GoogleTokens finish (std::chrono::seconds limit);

    /** Make finish() give up. Call it from any thread. */
    void cancel () { m_cancelled = true; }

private:
    std::string wait_for_code (std::chrono::steady_clock::time_point deadline);

    GoogleClient m_client;
    std::string m_verifier, m_state, m_redirect, m_url;
    GSocket* m_socket {};
    std::atomic<bool> m_cancelled {false};
};

/** New tokens from a refresh token. Throws StoreError: not_signed_in if Google has ended the sign-in. */
GoogleTokens refresh_google (const GoogleClient& client, const std::string& refresh_token);

/** Tell Google to end a sign-in. Failure is ignored: the user can still remove the app's access in
 *  their Google account. */
void revoke_google (const GoogleClient& client, const std::string& token);

/** Who an ID token is for. The token isn't checked, since AWS does that; only its client is. */
GoogleAccount account_of (const std::string& id_token, const std::string& client_id);

} // namespace gnc::cloud

#endif
