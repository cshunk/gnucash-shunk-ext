/********************************************************************\
 * gtest-gnc-cloud-s3-store.cpp -- Tests for keeping book files in S3.  *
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

/* The S3 tests use an imitation of S3, unless these name a real server: GNC_S3_TEST_ENDPOINT,
 * GNC_S3_TEST_KEY and GNC_S3_TEST_SECRET. It must have a bucket named test-bucket. The tests leave
 * files there, each in a new folder, so use a server that is only for testing. */

#include <gtest/gtest.h>

#include <fstream>
#include <iterator>
#include <memory>

#include <glib.h>

#include "fake-s3-server.hpp"
#include "gnc-cloud-files.hpp"
#include "gnc-cloud-s3-store.hpp"
#include "gnc-cloud-sync.hpp"

namespace fs = std::filesystem;
using namespace gnc::cloud;
using Kind = StoreError::Kind;

namespace
{

void
write (const fs::path& path, const std::string& text)
{
    fs::create_directories (path.parent_path ());
    std::ofstream {path, std::ios::binary} << text;
}

std::string
read (const fs::path& path)
{
    std::ifstream in {path, std::ios::binary};
    return {std::istreambuf_iterator<char> {in}, {}};
}

std::string
environment (const char* name, const char* otherwise)
{
    auto value = g_getenv (name);
    return value ? value : otherwise;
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

} // namespace

class S3Test : public ::testing::Test
{
protected:
    S3Test ()
    {
        std::unique_ptr<char, decltype (&g_free)>
            dir {g_dir_make_tmp ("gnc-s3-XXXXXX", nullptr), g_free};
        root = from_utf8 (dir.get ());
        settings.region = "us-east-1";
        settings.bucket = "test-bucket";
        /* Characters that are easily signed wrongly. */
        settings.folder = "/Caf\u00e9 & co+1/" + to_utf8 (root.filename ()) + "/";
        settings.retry_delay = std::chrono::milliseconds {5};
    }
    ~S3Test () override
    {
        std::error_code ignored;
        fs::remove_all (root, ignored);
    }

    std::unique_ptr<S3Store> make_store () const
    {
        return std::make_unique<S3Store> (settings, [this] { return credentials; });
    }

    fs::path file (const std::string& text)
    {
        auto path = root / "source";
        write (path, text);
        return path;
    }

    std::string stored (S3Store& store, const std::string& name)
    {
        store.download (name, root / "stored");
        return read (root / "stored");
    }

    fs::path root;
    S3Settings settings;
    S3Credentials credentials {environment ("GNC_S3_TEST_KEY", "test-key"),
                               environment ("GNC_S3_TEST_SECRET", "test/secret+1"), {}};
    std::string name {"B\u00fccher (\u20ac) 100% ~a=b'c.2026.gnucash"};
};

/* What any S3 service should do. */
class S3 : public S3Test
{
protected:
    S3 ()
    {
        settings.endpoint = environment ("GNC_S3_TEST_ENDPOINT", "");
        if (settings.endpoint.empty ())
        {
            fake = std::make_unique<FakeS3Server> ();
            settings.endpoint = fake->endpoint () + "/";
        }
        store = make_store ();
    }

    std::unique_ptr<FakeS3Server> fake;
    std::unique_ptr<S3Store> store;
};

TEST_F (S3, a_file_goes_up_and_comes_back)
{
    EXPECT_FALSE (store->current (name));

    std::string text;
    for (int i = 0; i < 400000; ++i)
        text += static_cast<char> (i * 7 % 251);
    auto source = file (text);
    auto sent = store->upload (name, source, std::nullopt);
    EXPECT_EQ (sent.md5, file_md5 (source));

    auto current = store->current (name);
    ASSERT_TRUE (current);
    EXPECT_EQ (current->id, sent.id);
    EXPECT_EQ (current->md5, sent.md5);
    EXPECT_GT (current->modified, 1700000000);

    auto got = store->download (name, root / "copy");
    EXPECT_EQ (got.id, sent.id);
    EXPECT_EQ (got.md5, sent.md5);
    EXPECT_EQ (read (root / "copy"), text);
}

TEST_F (S3, an_empty_file_is_fine)
{
    auto sent = store->upload (name, file (""), std::nullopt);
    EXPECT_EQ (store->current (name)->id, sent.id);
    EXPECT_EQ (stored (*store, name), "");
}

TEST_F (S3, only_the_expected_version_is_replaced)
{
    auto one = store->upload (name, file ("one"), std::nullopt);
    EXPECT_EQ (failure ([&] { store->upload (name, file ("new"), std::nullopt); }).first, Kind::changed);
    auto two = store->upload (name, file ("two"), one.id);
    EXPECT_NE (two.id, one.id);
    EXPECT_EQ (failure ([&] { store->upload (name, file ("three"), one.id); }).first, Kind::changed);
    EXPECT_EQ (stored (*store, name), "two");

    EXPECT_EQ (failure ([&] { store->upload ("gone.gnucash", file ("x"), one.id); }).first,
               Kind::changed);
    EXPECT_FALSE (store->current ("gone.gnucash"));
}

TEST_F (S3, sending_the_same_again_is_not_a_change)
{
    auto one = store->upload (name, file ("one"), std::nullopt);
    auto two = store->upload (name, file ("two"), one.id);
    /* As when the answer to the first attempt was lost. */
    EXPECT_EQ (store->upload (name, file ("two"), one.id).id, two.id);
}

TEST_F (S3, lists_the_files_in_the_folder_but_not_history)
{
    EXPECT_TRUE (store->list ().empty ());
    auto one = store->upload (name, file ("one"), std::nullopt);
    store->upload ("a.gnucash", file ("four"), std::nullopt);
    store->archive (name, "old.gnucash", one.id);
    /* Another folder, which shares the start of this one's name. */
    auto settings_other = settings;
    settings_other.folder += "x";
    S3Store {settings_other, [this] { return credentials; }}.upload ("other.gnucash", file ("x"), std::nullopt);

    auto files = store->list ();
    /* Sorted byte by byte, so capitals come first. */
    ASSERT_EQ (files.size (), 2u);
    EXPECT_EQ (files[0].name, name);
    EXPECT_EQ (files[0].size, 3u);
    EXPECT_GT (files[0].modified, 1700000000);
    EXPECT_EQ (files[1].name, "a.gnucash");
    EXPECT_EQ (files[1].size, 4u);
}

TEST_F (S3, lists_more_files_than_fit_in_one_answer)
{
    auto source = file ("x");
    for (int i = 0; i < 105; ++i)
        store->upload ("file-" + std::to_string (1000 + i) + ".gnucash", source, std::nullopt);
    auto files = store->list ();
    ASSERT_EQ (files.size (), 105u);
    EXPECT_EQ (files.front ().name, "file-1000.gnucash");
    EXPECT_EQ (files.back ().name, "file-1104.gnucash");
}

TEST_F (S3, history_keeps_every_version)
{
    auto one = store->upload (name, file ("one"), std::nullopt);
    store->archive (name, "B\u00fccher 2026.gnucash", one.id);
    auto two = store->upload (name, file ("two"), one.id);
    store->archive (name, "B\u00fccher 2026.gnucash", two.id);

    EXPECT_EQ (stored (*store, "history/B\u00fccher 2026.gnucash"), "one");
    EXPECT_EQ (stored (*store, "history/B\u00fccher 2026-2.gnucash"), "two");
    EXPECT_EQ (failure ([&] { store->archive (name, "other.gnucash", one.id); }).first, Kind::changed);
    EXPECT_FALSE (store->current ("history/other.gnucash"));
}

TEST_F (S3, a_missing_file_and_a_missing_bucket_are_told_apart)
{
    EXPECT_FALSE (store->current ("none.gnucash"));
    EXPECT_NE (failure ([&] { store->download ("none.gnucash", root / "copy"); }).second.find ("no such"),
               std::string::npos);

    settings.bucket = "other-bucket";
    auto [kind, text] = failure ([this] { make_store ()->current (name); });
    EXPECT_EQ (kind, Kind::failed);
    EXPECT_NE (text.find ("other-bucket"), std::string::npos) << text;
}

TEST_F (S3, two_computers_stay_in_step)
{
    auto other = make_store ();
    auto here = root / "here" / "book.gnucash", there = root / "there" / "book.gnucash";
    Sync first {*store, here, root / "here" / "state"}, second {*other, there, root / "there" / "state"};

    write (here, "one");
    first.push ();
    ASSERT_TRUE (second.cloud_is_newer ());
    second.fetch ();
    write (there, "two");
    second.push ();
    write (here, "three");
    EXPECT_EQ (failure ([&] { first.push (); }).first, Kind::changed);
    EXPECT_EQ (stored (*store, "book.gnucash"), "two");
    first.push (true);
    EXPECT_EQ (stored (*store, "book.gnucash"), "three");
    EXPECT_TRUE (second.cloud_is_newer ());
}

TEST_F (S3, a_wrong_key_is_reported)
{
    if (fake)
        GTEST_SKIP () << "the imitation doesn't check keys";
    credentials.secret += "x";
    EXPECT_EQ (failure ([this] { store->current (name); }).first, Kind::not_signed_in);
    credentials.key_id = "nobody";
    EXPECT_EQ (failure ([this] { store->current (name); }).first, Kind::not_signed_in);
}

/* Things that go wrong, which only the imitation can do on purpose. */
class S3Trouble : public S3Test
{
protected:
    S3Trouble ()
    {
        settings.endpoint = server.endpoint ();
        store = make_store ();
    }

    /* Give this answer to the first so many requests with the method. */
    void answer_with (FakeS3Server::Answer answer, const char* method, int times = 1000)
    {
        server.intercept = [=] (const FakeS3Server::Request& request) mutable
            -> std::optional<FakeS3Server::Answer>
        {
            if (request.method != method || times-- <= 0)
                return std::nullopt;
            return answer;
        };
    }

    FakeS3Server server;
    std::unique_ptr<S3Store> store;
};

TEST_F (S3Trouble, a_busy_store_is_tried_again_with_the_whole_file)
{
    answer_with (server.error (503, "SlowDown"), "PUT", 2);
    store->upload (name, file ("one"), std::nullopt);
    EXPECT_EQ (server.requests.size (), 3u);
    EXPECT_EQ (stored (*store, name), "one");
}

TEST_F (S3Trouble, a_store_that_stays_busy_is_a_failure)
{
    answer_with (server.error (503, "SlowDown"), "PUT");
    auto [kind, text] = failure ([this] { store->upload (name, file ("one"), std::nullopt); });
    EXPECT_EQ (kind, Kind::failed);
    EXPECT_NE (text.find ("SlowDown"), std::string::npos);
    EXPECT_EQ (server.requests.size (), 3u);
}

TEST_F (S3Trouble, a_copy_that_fails_after_a_good_start_is_a_failure)
{
    auto one = store->upload (name, file ("one"), std::nullopt);
    answer_with (server.error (200, "InternalError"), "PUT");
    EXPECT_EQ (failure ([&] { store->archive (name, "old.gnucash", one.id); }).first, Kind::failed);

    answer_with (server.error (200, "InternalError"), "PUT", 1);
    store->archive (name, "old.gnucash", one.id);
    EXPECT_EQ (stored (*store, "history/old.gnucash"), "one");
}

TEST_F (S3Trouble, a_service_without_conditional_copies_still_works)
{
    auto one = store->upload (name, file ("one"), std::nullopt);
    answer_with (server.error (501, "NotImplemented"), "PUT", 1);
    store->archive (name, "old.gnucash", one.id);
    EXPECT_EQ (server.requests.back ().header ("if-none-match"), "");
    EXPECT_EQ (stored (*store, "history/old.gnucash"), "one");
}

TEST_F (S3Trouble, errors_are_explained)
{
    struct { int status; const char *code; Kind kind; const char *text; } cases[] {
        {403, "AccessDenied", Kind::failed, "refused access"},
        {403, "InvalidAccessKeyId", Kind::not_signed_in, "access key"},
        {400, "ExpiredToken", Kind::not_signed_in, "has ended"},
        {403, "RequestTimeTooSkewed", Kind::failed, "clock"},
        {418, "Teapot", Kind::failed, "418 (Teapot): About Teapot"},
    };
    for (const auto& test : cases)
    {
        /* The answer to HEAD never says why. */
        server.intercept = [&test] (const auto& request) -> std::optional<FakeS3Server::Answer>
        {
            if (request.method == "HEAD")
                return FakeS3Server::Answer {test.status};
            return FakeS3Server::error (test.status, test.code);
        };
        auto [kind, text] = failure ([this] { store->current (name); });
        EXPECT_EQ (kind, test.kind) << test.code;
        EXPECT_NE (text.find (test.text), std::string::npos) << text;
    }

    auto answer = server.error (301, "PermanentRedirect");
    answer.headers = {{"x-amz-bucket-region", "eu-west-1"}, {"Location", "http://example.invalid/"}};
    server.intercept = [&answer] (const auto&) { return std::optional {answer}; };
    EXPECT_NE (failure ([this] { store->current (name); }).second.find ("eu-west-1"), std::string::npos);
}

TEST_F (S3Trouble, an_incomplete_download_is_noticed)
{
    FakeS3Server::Answer answer {200, {{"ETag", "\"1\""}}, "half"};
    answer.cut_short = true;
    answer_with (answer, "GET");
    EXPECT_EQ (failure ([this] { store->download (name, root / "copy"); }).first, Kind::unreachable);
}

TEST_F (S3Trouble, a_checksum_that_is_not_one_is_ignored)
{
    answer_with ({200, {{"ETag", "\"1\""}, {"x-amz-meta-gnc-md5", "nonsense"}}}, "HEAD");
    EXPECT_EQ (store->current (name)->md5, "");
}

TEST_F (S3Trouble, the_session_token_is_sent_and_signed)
{
    store->current (name);
    EXPECT_EQ (server.requests.back ().header ("x-amz-security-token"), "");

    credentials.session_token = "a-token";
    store->upload (name, file ("one"), std::nullopt);
    const auto& request = server.requests.back ();
    EXPECT_EQ (request.header ("x-amz-security-token"), "a-token");
    auto authorization = request.header ("authorization");
    for (auto part : {"AWS4-HMAC-SHA256", "/us-east-1/s3/aws4_request", "x-amz-security-token",
                      "x-amz-content-sha256", "x-amz-meta-gnc-md5"})
        EXPECT_NE (authorization.find (part), std::string::npos) << authorization;
    EXPECT_EQ (authorization.find (credentials.secret), std::string::npos);
}

TEST_F (S3Trouble, a_store_that_is_not_there_is_unreachable)
{
    {
        FakeS3Server closed;
        settings.endpoint = closed.endpoint ();
    }
    EXPECT_EQ (failure ([this] { make_store ()->current (name); }).first, Kind::unreachable);
}

TEST_F (S3Trouble, a_failure_to_sign_in_is_passed_on)
{
    S3Store locked {settings, [] () -> S3Credentials
    {
        throw StoreError {Kind::not_signed_in, "not signed in"};
    }};
    EXPECT_EQ (failure ([&] { locked.current (name); }).first, Kind::not_signed_in);
    EXPECT_TRUE (server.requests.empty ());
}

TEST_F (S3Test, unsafe_or_wrong_settings_are_refused)
{
    auto accepts = [this] (const char* endpoint)
    {
        settings.endpoint = endpoint;
        try
        {
            make_store ();
            return true;
        }
        catch (const StoreError&)
        {
            return false;
        }
    };
    for (auto good : {"https://s3.us-east-1.amazonaws.com", "https://s3.example.com:9000/",
                      "http://localhost:9000", "http://127.0.0.1:9000", "http://[::1]:9000"})
        EXPECT_TRUE (accepts (good)) << good;
    for (auto bad : {"", "s3.example.com", "http://s3.example.com", "http://localhost.example.com",
                     "ftp://localhost", "https://user:secret@s3.example.com",
                     "https://s3.example.com/bucket", "https://s3.example.com/?x=1"})
        EXPECT_FALSE (accepts (bad)) << bad;

    for (auto bad : {"", "ab", "Upper", "a/b", "a..b", "a b"})
    {
        settings.bucket = bad;
        EXPECT_FALSE (accepts ("https://s3.example.com")) << bad;
    }
    settings.bucket = "test-bucket";
    for (auto bad : {"..", "a/../b", "./a"})
    {
        settings.folder = bad;
        EXPECT_FALSE (accepts ("https://s3.example.com")) << bad;
    }
    settings.folder = "a..b/.c";
    EXPECT_TRUE (accepts ("https://s3.example.com"));
    settings.region = "us east";
    EXPECT_FALSE (accepts ("https://s3.example.com"));
}

TEST_F (S3Test, the_folder_and_bucket_identify_the_store)
{
    settings.endpoint = "https://s3.example.com/";
    settings.folder = "/books/";
    auto one = make_store ()->identity ();
    settings.folder = "books";
    settings.endpoint = "https://s3.example.com";
    EXPECT_EQ (make_store ()->identity (), one);
    settings.bucket = "test-bucket-2";
    EXPECT_NE (make_store ()->identity (), one);
}
