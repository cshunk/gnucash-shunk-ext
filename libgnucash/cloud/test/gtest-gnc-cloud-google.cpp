/********************************************************************\
 * gtest-gnc-cloud-google.cpp -- Tests signing in with Google.      *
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

/* An imitation of Google and of AWS's sign-in service answers these, and the tests play the browser.
 *
 * One test signs in with Google for real, in the browser, if GNC_GOOGLE_TEST_CLIENT_ID and
 * GNC_GOOGLE_TEST_CLIENT_SECRET name a Google client of the desktop type. It reports nothing about the
 * account, and ends the sign-in afterwards.
 *
 * Another goes on to use a real S3 bucket through an AWS role, if GNC_S3_TEST_BUCKET, GNC_S3_TEST_ROLE and
 * GNC_S3_TEST_REGION are also set. It writes only in the bucket's folder "gnucash-check": the made-up file
 * check.gnucash, replaced each time, and one copy of it in that folder's history per run. It never
 * deletes, so it also works where the role isn't allowed to. */

#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <future>
#include <map>
#include <memory>
#include <thread>

#include <curl/curl.h>
#include <gio/gio.h>

#include "fake-s3-server.hpp"
#include "gnc-cloud-google.hpp"
#include "gnc-cloud-google-auth.hpp"
#include "gnc-cloud-http.hpp"
#include "gnc-cloud-s3-store.hpp"

using namespace gnc::cloud;
using namespace std::chrono_literals;
using Kind = StoreError::Kind;
using Answer = FakeS3Server::Answer;
using Request = FakeS3Server::Request;

namespace
{

constexpr const char* client_id = "test-client.apps.googleusercontent.com";

std::map<std::string, std::string>
params_of (const std::string& text)
{
    std::map<std::string, std::string> result;
    std::unique_ptr<GHashTable, decltype (&g_hash_table_unref)>
        table {g_uri_parse_params (text.c_str (), -1, "&", G_URI_PARAMS_WWW_FORM, nullptr),
               g_hash_table_unref};
    if (!table)
        return result;
    GHashTableIter iter;
    gpointer key, value;
    g_hash_table_iter_init (&iter, table.get ());
    while (g_hash_table_iter_next (&iter, &key, &value))
        result[static_cast<char*> (key)] = static_cast<char*> (value);
    return result;
}

std::string
base64url (const std::string& text)
{
    std::unique_ptr<char, decltype (&g_free)>
        encoded {g_base64_encode (reinterpret_cast<const guchar*> (text.data ()), text.size ()), g_free};
    std::string result {encoded.get ()};
    for (auto& c : result)
        c = c == '+' ? '-' : c == '/' ? '_' : c;
    return result.substr (0, result.find ('='));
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
    return base64url ({reinterpret_cast<char*> (digest), size});
}

std::string
id_token (const std::string& sub, const std::string& email, const std::string& aud = client_id)
{
    return base64url (R"({"alg":"RS256"})") + "." +
        base64url (R"({"iss":"https://accounts.google.com","aud":")" + aud + R"(","azp":")" + aud +
                   R"(","sub":")" + sub + R"(","email":")" + email + R"("})") + ".signature";
}

/* What a browser does with an address: fetch it, and return the status. */
long
browse_to (const std::string& url)
{
    std::unique_ptr<CURL, decltype (&curl_easy_cleanup)> curl {curl_easy_init (), curl_easy_cleanup};
    curl_easy_setopt (curl.get (), CURLOPT_URL, url.c_str ());
    curl_easy_setopt (curl.get (), CURLOPT_WRITEFUNCTION, +[] (char*, size_t, size_t size, void*) { return size; });
    curl_easy_setopt (curl.get (), CURLOPT_TIMEOUT, 10L);
    if (curl_easy_perform (curl.get ()) != CURLE_OK)
        return 0;
    long status = 0;
    curl_easy_getinfo (curl.get (), CURLINFO_RESPONSE_CODE, &status);
    return status;
}

template <typename Action> std::pair<Kind, std::string>
failure (Action action)
{
    try
    {
        action ();
    }
    catch (const StoreError& error)
    {
        return {error.kind (), error.what ()};
    }
    ADD_FAILURE () << "expected an error";
    return {};
}

std::string
sts_answer (const std::string& key_id, const std::string& expiration)
{
    return "<AssumeRoleWithWebIdentityResponse><AssumeRoleWithWebIdentityResult><Credentials>"
        "<AccessKeyId>" + key_id + "</AccessKeyId><SecretAccessKey>secret-of-" + key_id +
        "</SecretAccessKey><SessionToken>session-of-" + key_id + "</SessionToken>"
        "<Expiration>" + expiration + "</Expiration></Credentials>"
        "</AssumeRoleWithWebIdentityResult></AssumeRoleWithWebIdentityResponse>";
}

std::string
in_an_hour ()
{
    std::unique_ptr<GDateTime, decltype (&g_date_time_unref)>
        now {g_date_time_new_now_utc (), g_date_time_unref},
        later {g_date_time_add_hours (now.get (), 1), g_date_time_unref};
    std::unique_ptr<char, decltype (&g_free)>
        text {g_date_time_format (later.get (), "%Y-%m-%dT%H:%M:%SZ"), g_free};
    return text.get ();
}

/* Google and AWS's sign-in service, with what they were sent. */
class CloudGoogle : public testing::Test
{
protected:
    CloudGoogle ()
    {
        http::init ();
        server.intercept = [this] (const Request& request) -> std::optional<Answer>
        {
            auto fields = params_of (request.body);
            if (request.path == "/token")
                return token (fields);
            if (request.path == "/revoke")
            {
                revoked.push_back (fields["token"]);
                return Answer {200};
            }
            if (request.path == "/sts/")
            {
                sts_tokens.push_back (fields["WebIdentityToken"]);
                if (sts_error.empty ())
                    return Answer {200, {}, sts_answer ("key-" + std::to_string (sts_tokens.size ()),
                                                        sts_expiration)};
                auto code = sts_error;
                if (sts_error_once)
                    sts_error.clear ();
                return FakeS3Server::error (code == "AccessDenied" ? 403 : 400, code);
            }
            return Answer {404};
        };
        client.id = client_id;
        client.secret = "client-secret";
        client.auth_url = server.endpoint () + "/auth";
        client.token_url = server.endpoint () + "/token";
        client.revoke_url = server.endpoint () + "/revoke";
    }

    Answer token (std::map<std::string, std::string> fields)
    {
        token_requests.push_back (fields);
        if (fields["client_secret"] != "client-secret")
            return {401, {}, R"({"error":"invalid_client"})"};
        if (fields["grant_type"] == "authorization_code")
        {
            if (fields["code"] != "the-code" || sha256_base64url (fields["code_verifier"]) != challenge)
                return {400, {}, R"({"error":"invalid_grant"})"};
            return {200, {}, R"({"id_token":")" + id_token ("1234567890", "user@example.com") +
                    R"(","refresh_token":"refresh-1","expires_in":3599})"};
        }
        if (fields["grant_type"] == "refresh_token")
        {
            if (fields["refresh_token"] != valid_refresh)
                return {400, {}, R"({"error":"invalid_grant","error_description":"Token has been expired or revoked."})"};
            return {200, {}, R"({"id_token":")" + id_token ("1234567890", "user@example.com") +
                    R"(","expires_in":)" + std::to_string (refresh_lifetime) + "}"};
        }
        return {400, {}, R"({"error":"unsupported_grant_type"})"};
    }

    /* Start a sign-in, and note what the browser would be sent to. */
    std::unique_ptr<BrowserSignIn> start ()
    {
        auto sign_in = std::make_unique<BrowserSignIn> (client);
        auto url = sign_in->url ();
        EXPECT_TRUE (url.starts_with (client.auth_url + "?"));
        auto params = params_of (url.substr (url.find ('?') + 1));
        challenge = params["code_challenge"];
        state = params["state"];
        redirect = params["redirect_uri"];
        return sign_in;
    }

    std::shared_ptr<GoogleAuth> make_auth ()
    {
        SavedSignIn saved {[this] { return saved_text; },
                           [this] (const std::string& text) { saved_text = text; },
                           [this] { saved_text.reset (); }};
        return std::make_shared<GoogleAuth> (GoogleAuth::Settings {client, "arn:aws:iam::000000000000:role/test",
                                                                   server.endpoint () + "/sts/"},
                                             saved);
    }

    FakeS3Server server;
    GoogleClient client;
    std::string challenge, state, redirect;
    std::vector<std::map<std::string, std::string>> token_requests;
    std::vector<std::string> revoked, sts_tokens;
    std::string valid_refresh {"refresh-1"};
    long refresh_lifetime {3599};
    std::string sts_error;
    bool sts_error_once {};
    std::string sts_expiration {in_an_hour ()};
    std::optional<std::string> saved_text;
};

} // namespace

TEST_F (CloudGoogle, asks_only_for_the_account_with_pkce)
{
    auto sign_in = start ();
    auto params = params_of (sign_in->url ().substr (sign_in->url ().find ('?') + 1));
    EXPECT_EQ (params["client_id"], client_id);
    EXPECT_EQ (params["response_type"], "code");
    EXPECT_EQ (params["scope"], "openid email");
    EXPECT_EQ (params["code_challenge_method"], "S256");
    EXPECT_EQ (challenge.size (), 43u);
    EXPECT_GE (state.size (), 32u);
    EXPECT_TRUE (redirect.starts_with ("http://127.0.0.1:"));
    /* The client secret never goes to the browser. */
    EXPECT_FALSE (sign_in->url ().contains ("client-secret"));

    auto again = start ();
    EXPECT_NE (params["state"], state);
}

TEST_F (CloudGoogle, signs_in_when_the_browser_comes_back)
{
    auto sign_in = start ();
    auto browser = std::async (std::launch::async, [this]
    {
        return std::vector<long> {browse_to (redirect + "/favicon.ico"),
                                  browse_to (redirect + "/?state=wrong&code=the-code"),
                                  browse_to (redirect + "/?state=" + state + "&code=the-code&scope=openid")};
    });
    auto tokens = sign_in->finish (20s);
    EXPECT_EQ (browser.get (), (std::vector<long> {404, 400, 200}));

    EXPECT_EQ (tokens.account.id, "1234567890");
    EXPECT_EQ (tokens.account.email, "user@example.com");
    EXPECT_EQ (tokens.refresh_token, "refresh-1");
    EXPECT_GT (tokens.expires, std::chrono::system_clock::now () + 50min);
    ASSERT_EQ (token_requests.size (), 1u);
    EXPECT_EQ (token_requests[0]["redirect_uri"], redirect);
    EXPECT_EQ (token_requests[0]["client_id"], client_id);
}

TEST_F (CloudGoogle, stops_when_declined_cancelled_or_too_slow)
{
    auto declined = start ();
    auto browser = std::async (std::launch::async, [this]
    {
        return browse_to (redirect + "/?state=" + state + "&error=access_denied");
    });
    auto [kind, message] = failure ([&] { declined->finish (20s); });
    EXPECT_EQ (kind, Kind::not_signed_in);
    EXPECT_TRUE (message.contains ("declined")) << message;
    EXPECT_EQ (browser.get (), 200);

    auto cancelled = start ();
    auto start_time = std::chrono::steady_clock::now ();
    auto canceller = std::async (std::launch::async, [&] { std::this_thread::sleep_for (300ms); cancelled->cancel (); });
    EXPECT_EQ (failure ([&] { cancelled->finish (20s); }).first, Kind::not_signed_in);
    EXPECT_LT (std::chrono::steady_clock::now () - start_time, 5s);

    auto slow = start ();
    EXPECT_EQ (failure ([&] { slow->finish (1s); }).first, Kind::not_signed_in);
    EXPECT_TRUE (token_requests.empty ());
}

TEST_F (CloudGoogle, refuses_another_apps_token_and_a_wrong_client)
{
    EXPECT_EQ (failure ([] { account_of (id_token ("1", "a@example.com", "other-app"), client_id); }).first,
               Kind::failed);
    EXPECT_EQ (failure ([] { account_of ("not-a-token", client_id); }).first, Kind::failed);

    client.secret = "wrong";
    auto [kind, message] = failure ([this] { refresh_google (client, "refresh-1"); });
    EXPECT_EQ (kind, Kind::failed);
    EXPECT_TRUE (message.contains ("client ID")) << message;
}

TEST_F (CloudGoogle, exchanges_the_id_token_for_aws_credentials)
{
    GoogleAccount account {"1234567890", "user@example.com"};
    auto result = assume_role (server.endpoint () + "/sts/", "arn:aws:iam::000000000000:role/test",
                               "the-id-token", account);
    EXPECT_EQ (result.credentials.key_id, "key-1");
    EXPECT_EQ (result.credentials.secret, "secret-of-key-1");
    EXPECT_EQ (result.credentials.session_token, "session-of-key-1");
    EXPECT_GT (result.expires, std::chrono::system_clock::now () + 50min);
    EXPECT_EQ (sts_tokens, std::vector<std::string> {"the-id-token"});
    auto fields = params_of (server.requests.back ().body);
    EXPECT_EQ (fields["Action"], "AssumeRoleWithWebIdentity");
    EXPECT_EQ (fields["RoleArn"], "arn:aws:iam::000000000000:role/test");
    EXPECT_EQ (fields["DurationSeconds"], "3600");

    sts_error = "AccessDenied";
    auto [kind, message] = failure ([&] { assume_role (server.endpoint () + "/sts/",
                                                       "arn:aws:iam::000000000000:role/test",
                                                       "the-id-token", account); });
    EXPECT_EQ (kind, Kind::failed);
    EXPECT_TRUE (message.contains ("1234567890")) << message;

    sts_error = "InvalidIdentityToken";
    EXPECT_EQ (failure ([&] { assume_role (server.endpoint () + "/sts/", "arn:aws:iam::0:role/test",
                                           "the-id-token", account); }).first, Kind::not_signed_in);
    EXPECT_EQ (failure ([&] { assume_role (server.endpoint () + "/sts/", "not-an-arn", "t", account); }).first,
               Kind::failed);

    EXPECT_EQ (sts_url ("eu-west-2"), "https://sts.eu-west-2.amazonaws.com/");
    EXPECT_EQ (failure ([] { sts_url ("evil.example.com/"); }).first, Kind::failed);
}

TEST_F (CloudGoogle, keeps_the_sign_in_and_renews_credentials_silently)
{
    auto auth = make_auth ();
    EXPECT_FALSE (auth->has_sign_in ());
    EXPECT_EQ (failure ([&] { auth->credentials (); }).first, Kind::not_signed_in);
    EXPECT_TRUE (sts_tokens.empty ());

    GoogleTokens tokens {id_token ("1234567890", "user@example.com"),
                         std::chrono::system_clock::now () + 1h, "refresh-1",
                         {"1234567890", "user@example.com"}};
    auth->signed_in (tokens);
    ASSERT_TRUE (saved_text);
    EXPECT_TRUE (saved_text->contains ("refresh-1"));
    EXPECT_TRUE (auth->has_sign_in ());
    EXPECT_EQ (auth->account ()->email, "user@example.com");

    /* Credentials are used again while they last. */
    EXPECT_EQ (auth->credentials ().key_id, "key-1");
    EXPECT_EQ (auth->credentials ().key_id, "key-1");
    EXPECT_EQ (sts_tokens.size (), 1u);
    EXPECT_TRUE (token_requests.empty ());

    /* On the next run, only the saved sign-in is there. */
    auto later = make_auth ();
    EXPECT_EQ (later->account ()->id, "1234567890");
    EXPECT_EQ (later->credentials ().session_token, "session-of-key-2");
    ASSERT_EQ (token_requests.size (), 1u);
    EXPECT_EQ (token_requests[0]["refresh_token"], "refresh-1");
}

TEST_F (CloudGoogle, renews_credentials_that_are_about_to_expire)
{
    auto auth = make_auth ();
    saved_text = R"({"refresh_token":"refresh-1","account_id":"1234567890","email":"user@example.com"})";
    /* Too close to the end to be used for an upload. */
    std::unique_ptr<GDateTime, decltype (&g_date_time_unref)>
        now {g_date_time_new_now_utc (), g_date_time_unref},
        soon {g_date_time_add_minutes (now.get (), 2), g_date_time_unref};
    std::unique_ptr<char, decltype (&g_free)>
        text {g_date_time_format (soon.get (), "%Y-%m-%dT%H:%M:%SZ"), g_free};
    sts_expiration = text.get ();
    EXPECT_EQ (auth->credentials ().key_id, "key-1");
    EXPECT_EQ (auth->credentials ().key_id, "key-2");
    /* The ID token still lasts, so Google isn't asked again. */
    EXPECT_EQ (token_requests.size (), 1u);

    /* An ID token that AWS finds too old is renewed once. */
    sts_expiration = in_an_hour ();
    sts_error = "ExpiredTokenException";
    sts_error_once = true;
    EXPECT_EQ (auth->credentials ().key_id, "key-4");
    EXPECT_EQ (token_requests.size (), 2u);
}

TEST_F (CloudGoogle, forgets_a_sign_in_that_google_has_ended)
{
    auto auth = make_auth ();
    saved_text = R"({"refresh_token":"revoked","account_id":"1234567890","email":"user@example.com"})";
    auto [kind, message] = failure ([&] { auth->credentials (); });
    EXPECT_EQ (kind, Kind::not_signed_in);
    EXPECT_FALSE (saved_text);
    EXPECT_FALSE (auth->has_sign_in ());

    /* Being refused by AWS isn't a reason to sign in again. */
    saved_text = R"({"refresh_token":"refresh-1","account_id":"1234567890","email":"user@example.com"})";
    sts_error = "AccessDenied";
    EXPECT_EQ (failure ([&] { auth->credentials (); }).first, Kind::failed);
    EXPECT_TRUE (saved_text);
}

TEST_F (CloudGoogle, signs_out)
{
    auto auth = make_auth ();
    auth->signed_in ({id_token ("1234567890", "user@example.com"), std::chrono::system_clock::now () + 1h,
                     "refresh-1", {"1234567890", "user@example.com"}});
    auth->sign_out ();
    EXPECT_FALSE (saved_text);
    EXPECT_FALSE (auth->has_sign_in ());
    EXPECT_FALSE (auth->account ());
    EXPECT_EQ (revoked, std::vector<std::string> {"refresh-1"});
    EXPECT_EQ (failure ([&] { auth->credentials (); }).first, Kind::not_signed_in);
}

TEST_F (CloudGoogle, sends_temporary_credentials_to_the_store)
{
    auto auth = make_auth ();
    auth->signed_in ({id_token ("1234567890", "user@example.com"), std::chrono::system_clock::now () + 1h,
                      "refresh-1", {"1234567890", "user@example.com"}});
    FakeS3Server s3;
    S3Store store {{s3.endpoint (), "us-east-1", "test-bucket", "folder"}, [auth] { return auth->credentials (); }};
    EXPECT_FALSE (store.current ("book.gnucash"));
    ASSERT_FALSE (s3.requests.empty ());
    EXPECT_EQ (s3.requests[0].header ("x-amz-security-token"), "session-of-key-1");
    EXPECT_TRUE (s3.requests[0].header ("authorization").contains ("Credential=key-1/"));
    /* The Google sign-in goes only to AWS's sign-in service. */
    for (const auto& request : s3.requests)
        for (const auto& [name, value] : request.headers)
            EXPECT_FALSE (value.contains ("refresh-1") || value.contains (sts_tokens[0])) << name;
}

TEST (CloudGoogleReal, signs_in_with_google_in_the_browser)
{
    auto id = g_getenv ("GNC_GOOGLE_TEST_CLIENT_ID"), secret = g_getenv ("GNC_GOOGLE_TEST_CLIENT_SECRET");
    if (!id || !secret)
        GTEST_SKIP () << "No Google client to sign in with";
    GoogleClient client {id, secret};
    BrowserSignIn sign_in {client};
    ASSERT_TRUE (g_app_info_launch_default_for_uri (sign_in.url ().c_str (), nullptr, nullptr));
    auto tokens = sign_in.finish (180s);
    EXPECT_FALSE (tokens.account.id.empty ());
    EXPECT_FALSE (tokens.account.email.empty ());
    std::cout << "Signed in. A refresh token was " << (tokens.refresh_token.empty () ? "not " : "")
              << "given.\n";
    if (tokens.refresh_token.empty ())
        return;
    auto renewed = refresh_google (client, tokens.refresh_token);
    EXPECT_EQ (renewed.account.id, tokens.account.id);
    EXPECT_GT (renewed.expires, std::chrono::system_clock::now () + 30min);
    revoke_google (client, tokens.refresh_token);
    EXPECT_EQ (failure ([&] { refresh_google (client, tokens.refresh_token); }).first, Kind::not_signed_in);
}

TEST (CloudGoogleReal, uses_a_real_bucket_through_the_role)
{
    auto id = g_getenv ("GNC_GOOGLE_TEST_CLIENT_ID"), secret = g_getenv ("GNC_GOOGLE_TEST_CLIENT_SECRET");
    auto bucket = g_getenv ("GNC_S3_TEST_BUCKET"), role = g_getenv ("GNC_S3_TEST_ROLE"),
        region = g_getenv ("GNC_S3_TEST_REGION");
    if (!id || !secret || !bucket || !role || !region)
        GTEST_SKIP () << "No Google client and bucket to use";

    // The sign-in is kept only in memory, and ended at the end.
    auto saved_text = std::make_shared<std::optional<std::string>> ();
    SavedSignIn saved {[=] { return *saved_text; }, [=] (const std::string& text) { *saved_text = text; },
                       [=] { saved_text->reset (); }};
    auto auth = std::make_shared<GoogleAuth> (GoogleAuth::Settings {{id, secret}, role, sts_url (region)},
                                              saved);
    BrowserSignIn sign_in {auth->settings ().client};
    ASSERT_TRUE (g_app_info_launch_default_for_uri (sign_in.url ().c_str (), nullptr, nullptr));
    auth->signed_in (sign_in.finish (180s));
    struct SignOut
    {
        std::shared_ptr<GoogleAuth> auth;
        ~SignOut () { auth->sign_out (); }
    } sign_out {auth};

    auto credentials = auth->credentials ();
    EXPECT_FALSE (credentials.session_token.empty ());
    std::cout << "AWS accepted the Google sign-in for the role.\n";

    S3Store store {{"https://s3." + std::string {region} + ".amazonaws.com", region, bucket, "gnucash-check"},
                   [auth] { return auth->credentials (); }};
    auto dir = std::filesystem::temp_directory_path () / ("gnc-cloud-real-" + std::to_string (::time (nullptr)));
    std::filesystem::create_directories (dir);
    struct RemoveDir
    {
        std::filesystem::path dir;
        ~RemoveDir () { std::error_code ec; std::filesystem::remove_all (dir, ec); }
    } remove_dir {dir};

    auto now = std::to_string (::time (nullptr));
    auto content = "Made-up content for GnuCash's check of the store, written at " + now + "\n";
    std::ofstream (dir / "out", std::ios::binary) << content;

    const std::string name {"check.gnucash"};
    auto before = store.current (name);
    if (before)
        store.archive (name, "check-" + now + ".gnucash", before->id);
    auto written = store.upload (name, dir / "out",
                                 before ? std::optional<std::string> {before->id} : std::nullopt);
    EXPECT_NE (written.id, before ? before->id : "");

    auto current = store.current (name);
    ASSERT_TRUE (current);
    EXPECT_EQ (current->id, written.id);
    auto read = store.download (name, dir / "in");
    EXPECT_EQ (read.id, written.id);
    std::ifstream in (dir / "in", std::ios::binary);
    std::stringstream back;
    back << in.rdbuf ();
    EXPECT_EQ (back.str (), content);

    /* Someone else's version must not be replaced. The content differs: S3 refuses the same content too,
     * but the store then takes it for its own upload, whose answer was lost. */
    std::ofstream (dir / "other", std::ios::binary) << "Other made-up content\n";
    auto [kind, message] = failure ([&] { store.upload (name, dir / "other", std::string {"\"not-it\""}); });
    EXPECT_EQ (kind, Kind::changed) << message;
    EXPECT_EQ (store.current (name)->id, written.id);

    auto files = store.list ();
    auto found = std::find_if (files.begin (), files.end (), [&] (auto& f) { return f.name == name; });
    ASSERT_NE (found, files.end ());
    EXPECT_EQ (found->size, content.size ());
    for (auto& f : files)
        EXPECT_EQ (f.name.find ("history"), std::string::npos) << f.name;
    std::cout << "Wrote, read, listed and refused a stale write in the bucket's gnucash-check folder ("
              << files.size () << " file(s) there).\n";
}
