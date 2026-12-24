/********************************************************************\
 * gtest-gnc-cloud-sync.cpp -- Tests for keeping a file and its cloud copy in step.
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

#include <gtest/gtest.h>

#include <fstream>
#include <iterator>
#include <memory>
#include <set>

#include <glib.h>

#include "fake-store.hpp"
#include "gnc-cloud-files.hpp"
#include "gnc-cloud-sync.hpp"
#include "gnc-cloud-uploader.hpp"

namespace fs = std::filesystem;
using namespace gnc::cloud;
using namespace std::chrono_literals;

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

std::multiset<std::string>
contents (const fs::path& folder)
{
    std::multiset<std::string> result;
    if (fs::exists (folder))
        for (const auto& entry : fs::directory_iterator {folder})
            if (entry.is_regular_file ())
                result.insert (read (entry.path ()));
    return result;
}

void
make_older (const fs::path& path)
{
    fs::last_write_time (path, fs::last_write_time (path) - 1h);
}

using Texts = std::multiset<std::string>;

} // namespace

/* Two computers, each with its own files and records, sharing one store. */
class CloudSync : public ::testing::Test
{
protected:
    ~CloudSync () override
    {
        std::error_code ignored;
        fs::remove_all (root, ignored);
    }

    Sync sync (Store& s, const fs::path& file, const char* computer)
    {
        return {s, file, root / computer / "state", [] { return std::time_t {1800000000}; }};
    }

    static fs::path make_root ()
    {
        std::unique_ptr<char, decltype (&g_free)>
            dir {g_dir_make_tmp ("gnc-cloud-XXXXXX", nullptr), g_free};
        return from_utf8 (dir.get ());
    }

    /* Must come first, because the members below are made from it. */
    fs::path root {make_root ()};
    /* A name that isn't plain ASCII, with more than one dot. */
    fs::path name {u8"B\u00fccher \u20ac.2026.gnucash"};
    fs::path cloud_file {root / "cloud" / name};
    fs::path desktop_file {root / "desktop" / name};
    fs::path laptop_file {root / "laptop" / name};
    FakeStore store {root / "cloud"};
    Sync desktop {sync (store, desktop_file, "desktop")};
    Sync laptop {sync (store, laptop_file, "laptop")};
};

TEST_F (CloudSync, first_upload_needs_no_history)
{
    write (desktop_file, "one");
    EXPECT_FALSE (desktop.cloud_is_newer ());
    EXPECT_TRUE (desktop.has_pending_changes ());

    desktop.push ();

    EXPECT_EQ (read (cloud_file), "one");
    EXPECT_FALSE (fs::exists (root / "cloud" / "history"));
    EXPECT_FALSE (desktop.has_pending_changes ());
    EXPECT_FALSE (desktop.cloud_is_newer ());
}

TEST_F (CloudSync, the_folder_store_lists_its_files_but_not_history)
{
    EXPECT_TRUE (store.list ().empty ());
    write (desktop_file, "one");
    desktop.push ();
    write (desktop_file, "two!");
    desktop.push ();
    write (root / "cloud" / "a.gnucash.incoming", "half");

    auto files = store.list ();
    ASSERT_EQ (files.size (), 1u);
    EXPECT_EQ (files[0].name, to_utf8 (name));
    EXPECT_EQ (files[0].size, 4u);
    EXPECT_TRUE (fs::exists (root / "cloud" / "history"));
}

TEST_F (CloudSync, changes_travel_both_ways)
{
    write (desktop_file, "one");
    desktop.push ();

    ASSERT_TRUE (laptop.cloud_is_newer ());
    EXPECT_FALSE (laptop.fetch ().history_file);
    EXPECT_EQ (read (laptop_file), "one");

    write (laptop_file, "two");
    EXPECT_FALSE (laptop.cloud_is_newer ());
    EXPECT_TRUE (laptop.has_pending_changes ());
    laptop.push ();
    EXPECT_EQ (contents (root / "cloud" / "history"), Texts {"one"});

    ASSERT_TRUE (desktop.cloud_is_newer ());
    auto result = desktop.fetch ();
    EXPECT_EQ (read (desktop_file), "two");
    EXPECT_FALSE (result.had_pending_changes);
    ASSERT_TRUE (result.history_file);
    EXPECT_EQ (result.history_file->parent_path (), root / "desktop" / "history");
    EXPECT_EQ (read (*result.history_file), "one");
    EXPECT_FALSE (desktop.cloud_is_newer ());
    EXPECT_FALSE (desktop.has_pending_changes ());
}

TEST_F (CloudSync, newer_does_not_depend_on_clocks)
{
    write (desktop_file, "one");
    desktop.push ();
    laptop.fetch ();
    write (laptop_file, "two");
    laptop.push ();
    make_older (cloud_file);

    EXPECT_TRUE (desktop.cloud_is_newer ());
}

TEST_F (CloudSync, cloud_wins_when_both_changed)
{
    write (desktop_file, "one");
    desktop.push ();
    laptop.fetch ();
    write (laptop_file, "from laptop");
    laptop.push ();
    write (desktop_file, "never uploaded");

    ASSERT_TRUE (desktop.cloud_is_newer ());
    auto result = desktop.fetch ();

    EXPECT_EQ (read (desktop_file), "from laptop");
    EXPECT_TRUE (result.had_pending_changes);
    ASSERT_TRUE (result.history_file);
    EXPECT_EQ (read (*result.history_file), "never uploaded");
}

TEST_F (CloudSync, without_a_record_the_later_file_is_newer)
{
    write (cloud_file, "cloud");
    write (desktop_file, "local");
    make_older (cloud_file);
    EXPECT_FALSE (desktop.cloud_is_newer ());

    make_older (desktop_file);
    make_older (desktop_file);
    EXPECT_TRUE (desktop.cloud_is_newer ());
}

TEST_F (CloudSync, without_a_record_the_same_content_is_in_step)
{
    write (desktop_file, "same");
    make_older (desktop_file);
    write (cloud_file, "same");

    EXPECT_FALSE (desktop.cloud_is_newer ());
    EXPECT_FALSE (desktop.has_pending_changes ());
}

TEST_F (CloudSync, a_damaged_record_is_ignored)
{
    write (desktop_file, "one");
    desktop.push ();
    for (const auto& entry : fs::directory_iterator {root / "desktop" / "state"})
        write (entry.path (), "nonsense");

    EXPECT_TRUE (desktop.has_pending_changes ());
    EXPECT_FALSE (desktop.cloud_is_newer ());
    EXPECT_FALSE (desktop.has_pending_changes ());
}

TEST_F (CloudSync, records_are_kept_apart_by_store)
{
    write (desktop_file, "one");
    desktop.push ();

    FakeStore other_store {root / "other"};
    EXPECT_TRUE (sync (other_store, desktop_file, "desktop").has_pending_changes ());
}

TEST_F (CloudSync, a_damaged_download_changes_nothing)
{
    write (desktop_file, "one");
    desktop.push ();
    laptop.fetch ();
    write (laptop_file, "two");
    laptop.push ();

    store.damage_download = true;
    EXPECT_THROW (desktop.fetch (), StoreError);
    EXPECT_EQ (contents (root / "desktop"), Texts {"one"});
    EXPECT_FALSE (fs::exists (root / "desktop" / "history"));
    EXPECT_TRUE (desktop.cloud_is_newer ());
}

TEST_F (CloudSync, offline_leaves_the_local_file_and_stays_pending)
{
    write (desktop_file, "one");
    desktop.push ();
    write (desktop_file, "two");

    store.offline = true;
    try
    {
        desktop.cloud_is_newer ();
        FAIL () << "expected an error";
    }
    catch (const StoreError& error)
    {
        EXPECT_EQ (error.kind (), StoreError::Kind::unreachable);
    }
    EXPECT_THROW (desktop.fetch (), StoreError);
    EXPECT_THROW (desktop.push (), StoreError);
    EXPECT_EQ (contents (root / "desktop"), Texts {"two"});
    EXPECT_TRUE (desktop.has_pending_changes ());

    store.offline = false;
    desktop.push ();
    EXPECT_EQ (read (cloud_file), "two");
    EXPECT_FALSE (desktop.has_pending_changes ());
}

TEST_F (CloudSync, a_failed_upload_keeps_the_cloud_copy_and_stays_pending)
{
    write (desktop_file, "one");
    desktop.push ();
    write (desktop_file, "two");

    store.fail_upload = true;
    EXPECT_THROW (desktop.push (), StoreError);
    EXPECT_EQ (read (cloud_file), "one");
    EXPECT_TRUE (desktop.has_pending_changes ());
    EXPECT_FALSE (desktop.cloud_is_newer ());
}

TEST_F (CloudSync, history_never_overwrites)
{
    /* The clock stands still, so every history file wants the same name. */
    for (auto text : {"1", "2", "3", "4"})
    {
        write (desktop_file, text);
        desktop.push ();
    }
    EXPECT_EQ (contents (root / "cloud" / "history"), (Texts {"1", "2", "3"}));
    for (const auto& entry : fs::directory_iterator {root / "cloud" / "history"})
        EXPECT_EQ (entry.path ().extension (), ".gnucash");
}

TEST_F (CloudSync, works_with_a_store_without_checksums)
{
    store.no_checksums = true;
    write (desktop_file, "one");
    desktop.push ();
    ASSERT_TRUE (laptop.cloud_is_newer ());
    laptop.fetch ();
    EXPECT_EQ (read (laptop_file), "one");
    EXPECT_FALSE (laptop.cloud_is_newer ());
    EXPECT_FALSE (laptop.has_pending_changes ());
}

TEST_F (CloudSync, checking_for_pending_changes_does_not_contact_the_store)
{
    write (desktop_file, "one");
    desktop.push ();
    auto before = store.requests;
    desktop.has_pending_changes ();
    EXPECT_EQ (store.requests, before);
}

TEST_F (CloudSync, no_temporary_files_are_left)
{
    write (desktop_file, "one");
    desktop.push ();
    laptop.fetch ();
    for (auto folder : {root / "desktop", root / "laptop", root / "desktop" / "state"})
        EXPECT_EQ (contents (folder).size (), 1u) << folder;
}

/* Both computers have changed the file since they were last in step. */
class CloudConflict : public CloudSync
{
protected:
    void SetUp () override
    {
        write (desktop_file, "one");
        desktop.push ();
        laptop.fetch ();
        write (laptop_file, "from laptop");
        laptop.push ();
        write (desktop_file, "from desktop");
    }

    static StoreError::Kind failure (const std::function<void()>& action)
    {
        try
        {
            action ();
        }
        catch (const StoreError& error)
        {
            return error.kind ();
        }
        ADD_FAILURE () << "expected an error";
        return StoreError::Kind::failed;
    }

    fs::path cloud_history {root / "cloud" / "history"};
};

TEST_F (CloudConflict, the_other_computers_changes_are_not_replaced)
{
    EXPECT_EQ (failure ([this] { desktop.push (); }), StoreError::Kind::changed);
    EXPECT_EQ (read (cloud_file), "from laptop");
    EXPECT_EQ (contents (cloud_history), Texts {"one"});
    EXPECT_TRUE (desktop.has_pending_changes ());
    ASSERT_TRUE (desktop.conflict ());
    EXPECT_EQ (desktop.conflict ()->id, store.current (to_utf8 (name))->id);
}

TEST_F (CloudConflict, they_are_replaced_and_archived_if_the_user_says_so)
{
    desktop.push (true);
    EXPECT_FALSE (desktop.conflict ());
    EXPECT_EQ (read (cloud_file), "from desktop");
    EXPECT_EQ (contents (cloud_history), (Texts {"one", "from laptop"}));
    EXPECT_FALSE (desktop.has_pending_changes ());
    EXPECT_TRUE (laptop.cloud_is_newer ());
}

TEST_F (CloudConflict, the_same_changes_on_both_are_no_conflict)
{
    write (desktop_file, "from laptop");
    desktop.push ();
    EXPECT_FALSE (desktop.has_pending_changes ());
    EXPECT_EQ (contents (cloud_history), Texts {"one"});
}

TEST_F (CloudConflict, a_change_during_the_upload_is_noticed)
{
    desktop.push (true);
    write (desktop_file, "again");
    store.before_upload = [this] { write (cloud_file, "slipped in"); };
    EXPECT_EQ (failure ([this] { desktop.push (); }), StoreError::Kind::changed);
    EXPECT_EQ (read (cloud_file), "slipped in");
    EXPECT_TRUE (desktop.conflict ());
    EXPECT_TRUE (desktop.cloud_is_newer ());
}

TEST_F (CloudSync, a_new_file_does_not_replace_another_of_the_same_name)
{
    write (cloud_file, "cloud");
    make_older (cloud_file);
    write (desktop_file, "local");
    ASSERT_FALSE (desktop.cloud_is_newer ());
    EXPECT_THROW (desktop.push (), StoreError);
    EXPECT_EQ (read (cloud_file), "cloud");

    /* The user's choice counts even though the local file is later. */
    desktop.prefer_cloud ();
    EXPECT_TRUE (desktop.cloud_is_newer ());
    EXPECT_TRUE (desktop.fetch ().had_pending_changes);
    EXPECT_EQ (read (desktop_file), "cloud");
}

TEST_F (CloudSync, a_file_deleted_from_the_cloud_is_uploaded_again)
{
    write (desktop_file, "one");
    desktop.push ();
    fs::remove (cloud_file);
    write (desktop_file, "two");
    desktop.push ();
    EXPECT_EQ (read (cloud_file), "two");
}

TEST_F (CloudSync, an_upload_whose_answer_was_lost_is_not_a_conflict)
{
    write (desktop_file, "one");
    desktop.push ();
    write (desktop_file, "two");
    store.lose_answer = true;
    EXPECT_THROW (desktop.push (), StoreError);
    EXPECT_EQ (read (cloud_file), "two");
    EXPECT_TRUE (desktop.has_pending_changes ());

    /* Edited again before the next attempt. */
    store.lose_answer = false;
    write (desktop_file, "three");
    desktop.push ();
    EXPECT_EQ (read (cloud_file), "three");
    EXPECT_FALSE (desktop.has_pending_changes ());
}

TEST_F (CloudSync, an_upload_whose_answer_was_lost_does_not_replace_later_changes)
{
    write (desktop_file, "one");
    store.lose_answer = true;
    EXPECT_THROW (desktop.push (), StoreError);
    write (desktop_file, "two");
    EXPECT_FALSE (desktop.cloud_is_newer ());
    EXPECT_TRUE (desktop.has_pending_changes ());
}

TEST (UploadSchedule, auto_saves_wait_thirty_minutes_from_the_first)
{
    UploadSchedule schedule;
    UploadSchedule::TimePoint start {};
    EXPECT_FALSE (schedule.waiting ());
    EXPECT_FALSE (schedule.is_due (start));

    schedule.auto_saved (start);
    schedule.auto_saved (start + 20min);
    EXPECT_TRUE (schedule.waiting ());
    EXPECT_FALSE (schedule.is_due (start + 29min));
    EXPECT_TRUE (schedule.is_due (start + 30min));

    schedule.clear ();
    EXPECT_FALSE (schedule.waiting ());
    schedule.auto_saved (start + 35min);
    EXPECT_FALSE (schedule.is_due (start + 64min));
    EXPECT_TRUE (schedule.is_due (start + 65min));
}

TEST (UploadSchedule, a_user_save_is_due_at_once)
{
    UploadSchedule schedule;
    UploadSchedule::TimePoint start {};
    schedule.auto_saved (start);
    schedule.user_saved (start + 5min);
    EXPECT_TRUE (schedule.is_due (start + 5min));
    schedule.clear ();
    EXPECT_FALSE (schedule.waiting ());
}

TEST_F (CloudSync, a_file_is_known_once_saved_or_synced)
{
    write (desktop_file, "one");
    EXPECT_FALSE (desktop.is_known ());
    desktop.remember_unsent ();
    EXPECT_TRUE (desktop.is_known ());
    EXPECT_TRUE (desktop.has_pending_changes ());

    desktop.push ();
    desktop.remember_unsent ();
    EXPECT_FALSE (desktop.has_pending_changes ());
}

TEST_F (CloudSync, a_file_never_synced_is_compared_by_time_even_if_known)
{
    write (cloud_file, "cloud");
    write (desktop_file, "local");
    make_older (cloud_file);
    desktop.remember_unsent ();
    EXPECT_FALSE (desktop.cloud_is_newer ());
}

/* The open file on one computer. Times are given, so nothing waits for the clock. */
class CloudUploader : public CloudSync
{
protected:
    using Event = Uploader::Event;

    std::unique_ptr<Uploader> open_file ()
    {
        auto result = std::make_unique<Uploader> (fake, desktop_file, root / "desktop" / "state");
        result->opened (start);
        return result;
    }

    /* Wait for the transfer that is running to end. */
    static Event wait (Uploader& uploader, Uploader::TimePoint now)
    {
        for (int i = 0; i < 1000; ++i)
        {
            if (auto event = uploader.poll (now); event != Event::none)
                return event;
            g_usleep (5000);
        }
        return Event::none;
    }

    Uploader::TimePoint start {};
    std::shared_ptr<FakeStore> fake {std::make_shared<FakeStore> (root / "cloud")};
};

TEST_F (CloudUploader, only_looking_at_a_new_file_does_not_upload_it)
{
    write (desktop_file, "one");
    auto uploader = open_file ();
    EXPECT_FALSE (uploader->pending ());
    EXPECT_FALSE (uploader->active ());
    EXPECT_EQ (uploader->poll (start + 24h), Event::none);
    EXPECT_EQ (fake->requests, 0);
}

TEST_F (CloudUploader, a_user_save_uploads_at_once)
{
    write (desktop_file, "one");
    auto uploader = open_file ();
    uploader->saved (false, start);
    EXPECT_TRUE (uploader->pending ());
    EXPECT_EQ (uploader->poll (start), Event::started);
    EXPECT_EQ (wait (*uploader, start), Event::finished);
    EXPECT_EQ (read (cloud_file), "one");
    EXPECT_FALSE (uploader->pending ());
    EXPECT_FALSE (uploader->active ());
}

TEST_F (CloudUploader, auto_saves_make_one_upload_of_the_last_version)
{
    write (desktop_file, "one");
    auto uploader = open_file ();
    for (auto minutes : {0min, 10min, 20min})
    {
        write (desktop_file, "after " + std::to_string (minutes.count ()));
        uploader->saved (true, start + minutes);
    }
    EXPECT_EQ (uploader->poll (start + 29min), Event::none);
    EXPECT_TRUE (uploader->pending ());
    EXPECT_FALSE (uploader->in_progress (start + 29min));

    EXPECT_EQ (uploader->poll (start + 30min), Event::started);
    EXPECT_EQ (wait (*uploader, start + 30min), Event::finished);
    EXPECT_EQ (read (cloud_file), "after 20");
    EXPECT_EQ (fake->uploads, 1);
    EXPECT_FALSE (uploader->active ());
}

TEST_F (CloudUploader, saving_during_an_upload_sends_the_new_version_too)
{
    std::promise<void> release;
    fake->hold = release.get_future ().share ();
    write (desktop_file, "one");
    auto uploader = open_file ();
    uploader->saved (false, start);
    ASSERT_EQ (uploader->poll (start), Event::started);

    write (desktop_file, "two");
    uploader->saved (false, start);
    EXPECT_EQ (uploader->poll (start), Event::none);
    release.set_value ();

    EXPECT_EQ (wait (*uploader, start), Event::finished);
    EXPECT_EQ (read (cloud_file), "one");
    EXPECT_TRUE (uploader->pending ());
    EXPECT_EQ (uploader->poll (start), Event::started);
    EXPECT_EQ (wait (*uploader, start), Event::finished);
    EXPECT_EQ (read (cloud_file), "two");
    EXPECT_FALSE (uploader->pending ());
}

TEST_F (CloudUploader, a_failure_is_reported_once_and_can_be_tried_again)
{
    write (desktop_file, "one");
    auto uploader = open_file ();
    fake->offline = true;
    uploader->saved (false, start);
    ASSERT_EQ (uploader->poll (start), Event::started);
    EXPECT_EQ (wait (*uploader, start), Event::failed);
    EXPECT_EQ (uploader->error (), "offline");
    EXPECT_TRUE (uploader->pending ());
    EXPECT_FALSE (uploader->active ());
    EXPECT_EQ (contents (root / "desktop"), Texts {"one"});

    fake->offline = false;
    uploader->upload_now (start);
    ASSERT_EQ (uploader->poll (start), Event::started);
    EXPECT_EQ (wait (*uploader, start), Event::finished);
    EXPECT_FALSE (uploader->pending ());
}

TEST_F (CloudUploader, changes_left_unsent_are_queued_when_reopened)
{
    write (desktop_file, "one");
    open_file ()->saved (true, start);

    auto uploader = open_file ();
    EXPECT_TRUE (uploader->pending ());
    EXPECT_FALSE (uploader->in_progress (start));
    EXPECT_EQ (uploader->poll (start + 30min), Event::started);
    EXPECT_EQ (wait (*uploader, start + 30min), Event::finished);
    EXPECT_FALSE (open_file ()->pending ());
}

TEST_F (CloudUploader, saving_the_same_content_uploads_nothing)
{
    write (desktop_file, "one");
    desktop.push ();
    auto uploader = open_file ();
    uploader->saved (false, start);
    EXPECT_EQ (uploader->poll (start), Event::finished);
    EXPECT_FALSE (uploader->pending ());
    EXPECT_EQ (fake->uploads, 0);
}

TEST_F (CloudUploader, a_conflict_waits_for_the_users_choice)
{
    write (desktop_file, "one");
    desktop.push ();
    write (cloud_file, "from elsewhere");
    write (desktop_file, "two");
    auto uploader = open_file ();
    uploader->upload_now (start);
    ASSERT_EQ (uploader->poll (start), Event::started);
    EXPECT_EQ (wait (*uploader, start), Event::conflict);
    EXPECT_TRUE (uploader->in_conflict ());
    EXPECT_TRUE (uploader->conflict ());
    EXPECT_TRUE (uploader->pending ());
    EXPECT_FALSE (uploader->active ());
    EXPECT_EQ (fake->uploads, 0);

    /* Choosing to replace it counts only once. */
    uploader->upload_now (start, true);
    ASSERT_EQ (uploader->poll (start), Event::started);
    EXPECT_EQ (wait (*uploader, start), Event::finished);
    EXPECT_FALSE (uploader->in_conflict ());
    EXPECT_EQ (read (cloud_file), "two");

    write (cloud_file, "from elsewhere again");
    write (desktop_file, "three");
    uploader->saved (false, start);
    ASSERT_EQ (uploader->poll (start), Event::started);
    EXPECT_EQ (wait (*uploader, start), Event::conflict);
}

TEST (FolderStore, is_unreachable_while_the_folder_is_missing)
{
    FolderStore store {fs::temp_directory_path () / "gnc-cloud-no-such-folder"};
    try
    {
        store.current ("book.gnucash");
        FAIL () << "expected an error";
    }
    catch (const StoreError& error)
    {
        EXPECT_EQ (error.kind (), StoreError::Kind::unreachable);
    }
}
