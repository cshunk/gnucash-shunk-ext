/********************************************************************\
 * gtest-gnc-file-cloud.cpp -- Opens, saves and leaves files with cloud saving on.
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

/* This runs the same functions as the menus do, on made-up books, and answers their dialogs. It doesn't
 * open the main window, so the Save button and quitting from the menu are not covered here. */

#include <config.h>

#include <gtest/gtest.h>
#include <gtk/gtk.h>

#include <chrono>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "Account.h"
#include "dialog-utils.h"
#include "fake-s3-server.hpp"
#include "gnc-cloud-files.hpp"
#include "gnc-cloud-google-auth.hpp"
#include "gnc-cloud-secrets.hpp"
#include "gnc-commodity.h"
#include "gnc-engine.h"
#include "gnc-file-cloud.h"
#include "gnc-file.h"
#include "gnc-prefs.h"
#include "gnc-prefs-utils.h"
#include "gnc-session.h"
#include "gnc-ui-util.h"
#include "gnc-uri-utils.h"
#include "qof.h"

namespace fs = std::filesystem;
using namespace std::chrono_literals;
using gnc::cloud::from_utf8;
using gnc::cloud::to_utf8;

static bool s_have_display;

namespace
{

/* The answers of the lock dialog in gnc-file.c. */
constexpr int open_anyway = 2;
constexpr int open_read_only = 4;

/* The answers about a conflict in gnc-file-cloud.cpp. */
constexpr int keep_cloud = 1;
constexpr int keep_local = 2;

/* Answers each dialog in turn, and keeps what it said. */
class Answers
{
public:
    Answers () : m_timer {g_timeout_add (20, check, this)} {}
    ~Answers () { g_source_remove (m_timer); }

    std::deque<int> next;
    std::vector<std::string> texts;
    /* If set, a folder chooser chooses this; otherwise file choosers are cancelled. */
    std::string folder;

private:
    static bool is_cloud_files (GtkWidget *widget)
    {
        return GTK_IS_DIALOG (widget) && g_strcmp0 (gtk_widget_get_name (widget), "gnc-id-cloud-file-chooser") == 0;
    }

    static GtkWidget *find_view (GtkWidget *widget)
    {
        if (GTK_IS_TREE_VIEW (widget))
            return widget;
        GtkWidget *found = nullptr;
        if (GTK_IS_CONTAINER (widget))
        {
            auto children = gtk_container_get_children (GTK_CONTAINER (widget));
            for (auto node = children; node && !found; node = node->next)
                found = find_view (GTK_WIDGET (node->data));
            g_list_free (children);
        }
        return found;
    }

    /* The files in the list, each after a space. */
    static std::string file_names (GtkWidget *dialog)
    {
        std::string result;
        auto model = gtk_tree_view_get_model (GTK_TREE_VIEW (find_view (dialog)));
        GtkTreeIter iter;
        for (auto more = gtk_tree_model_get_iter_first (model, &iter); more;
             more = gtk_tree_model_iter_next (model, &iter))
        {
            char *name = nullptr;
            gtk_tree_model_get (model, &iter, 0, &name, -1);
            result += std::string {" "} + name;
            g_free (name);
        }
        return result;
    }

    /* A dialog without any is only waiting for something. */
    static bool has_buttons (GtkDialog *dialog)
    {
        for (auto response : std::initializer_list<int>
                 {GTK_RESPONSE_OK, GTK_RESPONSE_CANCEL, GTK_RESPONSE_CLOSE, GTK_RESPONSE_YES, open_anyway,
                  keep_cloud})
            if (gtk_dialog_get_widget_for_response (dialog, response))
                return true;
        return false;
    }

    static gboolean check (gpointer data)
    {
        auto self = static_cast<Answers*> (data);
        auto windows = gtk_window_list_toplevels ();
        GtkWidget *found = nullptr;
        for (auto node = windows; node && !found; node = node->next)
        {
            auto widget = GTK_WIDGET (node->data);
            if (!gtk_widget_get_visible (widget) || g_object_get_data (G_OBJECT (widget), "answered"))
                continue;
            /* A test that goes wrong mustn't leave a window waiting on the screen. */
            if (GTK_IS_FILE_CHOOSER_DIALOG (widget) || is_cloud_files (widget) ||
                (GTK_IS_MESSAGE_DIALOG (widget) && has_buttons (GTK_DIALOG (widget))))
                found = widget;
        }
        g_list_free (windows);
        if (!found)
            return G_SOURCE_CONTINUE;

        char *text = nullptr, *more = nullptr;
        if (GTK_IS_MESSAGE_DIALOG (found))
            g_object_get (found, "text", &text, "secondary-text", &more, nullptr);
        else if (is_cloud_files (found))
            text = g_strdup (("(cloud files)" + file_names (found)).c_str ());
        else
            text = g_strdup ("(file chooser)");
        self->texts.push_back (std::string {text ? text : ""} + "\n" + (more ? more : ""));
        g_free (text);
        g_free (more);

        int answer = GTK_RESPONSE_DELETE_EVENT;
        if (GTK_IS_FILE_CHOOSER_DIALOG (found) &&
            gtk_file_chooser_get_action (GTK_FILE_CHOOSER (found)) == GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER &&
            !self->folder.empty ())
        {
            gtk_file_chooser_set_current_folder (GTK_FILE_CHOOSER (found), self->folder.c_str ());
            answer = GTK_RESPONSE_ACCEPT;
        }
        else if (GTK_IS_FILE_CHOOSER_DIALOG (found))
            answer = GTK_RESPONSE_CANCEL;
        else if (!self->next.empty ())
        {
            answer = self->next.front ();
            self->next.pop_front ();
        }
        /* Answer from elsewhere, because this can't be called again until it returns, and the answer
         * may lead to another dialog. */
        g_object_set_data (G_OBJECT (found), "answered", GINT_TO_POINTER (TRUE));
        g_object_set_data (G_OBJECT (found), "answer", GINT_TO_POINTER (answer));
        g_idle_add ([] (gpointer dialog) -> gboolean
        {
            auto answer = GPOINTER_TO_INT (g_object_get_data (G_OBJECT (dialog), "answer"));
            gtk_dialog_response (GTK_DIALOG (dialog), answer);
            g_object_unref (dialog);
            return G_SOURCE_REMOVE;
        }, g_object_ref (found));
        return G_SOURCE_CONTINUE;
    }

    guint m_timer;
};

std::string
read (const fs::path& path)
{
    std::ifstream in {path, std::ios::binary};
    return {std::istreambuf_iterator<char> {in}, {}};
}

int
count (const fs::path& folder)
{
    return fs::exists (folder)
        ? std::distance (fs::directory_iterator {folder}, fs::directory_iterator {}) : 0;
}

void
add_account (QofBook *book, const char *name)
{
    auto account = xaccMallocAccount (book);
    xaccAccountBeginEdit (account);
    xaccAccountSetName (account, name);
    xaccAccountSetType (account, ACCT_TYPE_BANK);
    auto currencies = gnc_commodity_table_get_table (book);
    xaccAccountSetCommodity (account, gnc_commodity_table_lookup (currencies, "CURRENCY", "USD"));
    gnc_account_append_child (gnc_book_get_root_account (book), account);
    xaccAccountCommitEdit (account);
}

bool
has_account (const char *name)
{
    return gnc_account_lookup_by_name (gnc_book_get_root_account (gnc_get_current_book ()), name);
}

/* Handle events until done, or for a while. */
bool
run_until (const std::function<bool()>& done,
           std::chrono::milliseconds limit = std::chrono::milliseconds {10000})
{
    auto end = std::chrono::steady_clock::now () + limit;
    while (!done ())
    {
        if (std::chrono::steady_clock::now () > end)
            return false;
        while (gtk_events_pending ())
            gtk_main_iteration ();
        g_usleep (5000);
    }
    return true;
}

} // namespace

class FileCloud : public ::testing::Test
{
protected:
    void SetUp () override
    {
        if (!s_have_display)
            GTEST_SKIP () << "no display";
        fs::create_directories (root / "local");
        fs::create_directories (cloud);
        g_setenv ("GNC_CLOUD_TEST_FOLDER", to_utf8 (cloud).c_str (), TRUE);
    }

    ~FileCloud () override
    {
        if (gnc_current_session_exist ())
        {
            qof_book_mark_session_saved (gnc_get_current_book ());
            gnc_file_quit ();
        }
        g_unsetenv ("GNC_CLOUD_TEST_FOLDER");
        std::error_code ignored;
        fs::remove_all (root, ignored);
    }

    static fs::path make_root ()
    {
        std::unique_ptr<char, decltype (&g_free)>
            dir {g_dir_make_tmp ("gnc-file-cloud-XXXXXX", nullptr), g_free};
        return from_utf8 (dir.get ());
    }

    /* Write a book with one account, as another computer would. */
    void write_book (const fs::path& path, const char *account)
    {
        fs::remove (path);
        auto session = qof_session_new (qof_book_new ());
        std::unique_ptr<char, decltype (&g_free)>
            uri {gnc_uri_create_uri ("xml", nullptr, 0, nullptr, nullptr, to_utf8 (path).c_str ()),
                 g_free};
        qof_session_begin (session, uri.get (), SESSION_NEW_STORE);
        add_account (qof_session_get_book (session), account);
        qof_session_save (session, nullptr);
        EXPECT_EQ (qof_session_get_error (session), ERR_BACKEND_NO_ERR);
        qof_session_end (session);
        qof_session_destroy (session);
    }

    bool open () { return gnc_file_open_file (nullptr, to_utf8 (local).c_str (), FALSE); }

    void auto_save ()
    {
        gnc_file_cloud_set_auto_save (TRUE);
        gnc_file_save (nullptr);
        gnc_file_cloud_set_auto_save (FALSE);
    }

    static bool uploaded () { return run_until ([] { return !gnc_file_cloud_is_pending (); }); }

    /* A book that is the same here and in the cloud, and open. */
    void open_synced ()
    {
        write_book (cloud_file, "First");
        ASSERT_TRUE (open ());
        ASSERT_TRUE (has_account ("First"));
        ASSERT_FALSE (gnc_file_cloud_is_pending ());
    }

    fs::path root {make_root ()};
    fs::path cloud {root / "cloud"};
    fs::path local {root / "local" / "book.gnucash"};
    fs::path cloud_file {cloud / "book.gnucash"};
    Answers answers;
};

TEST_F (FileCloud, a_file_only_in_the_cloud_is_downloaded)
{
    open_synced ();
    EXPECT_EQ (read (local), read (cloud_file));
    EXPECT_TRUE (answers.texts.empty ());
}

TEST_F (FileCloud, a_file_chosen_from_the_cloud_is_kept_in_the_chosen_folder)
{
    write_book (cloud_file, "First");
    write_book (cloud / "another.gnucash", "Another");
    fs::create_directories (cloud / "history");
    auto chosen = root / "chosen";
    fs::create_directories (chosen);
    answers.folder = to_utf8 (chosen);
    answers.next = {GTK_RESPONSE_OK};

    gnc_file_cloud_open_from_cloud (nullptr);
    ASSERT_FALSE (answers.texts.empty ());
    EXPECT_EQ (answers.texts[0], "(cloud files) another.gnucash book.gnucash\n");
    ASSERT_TRUE (fs::exists (chosen / "another.gnucash")) << answers.texts.back ();
    EXPECT_TRUE (has_account ("Another"));
    EXPECT_EQ (read (chosen / "another.gnucash"), read (cloud / "another.gnucash"));
    EXPECT_FALSE (gnc_file_cloud_is_pending ());
    EXPECT_EQ (answers.texts.size (), 2u);
}

TEST_F (FileCloud, choosing_from_the_cloud_can_be_cancelled)
{
    write_book (cloud_file, "First");
    answers.next = {GTK_RESPONSE_CANCEL};
    gnc_file_cloud_open_from_cloud (nullptr);
    /* Without a folder, the folder chooser is cancelled. */
    answers.next = {GTK_RESPONSE_OK};
    gnc_file_cloud_open_from_cloud (nullptr);
    EXPECT_EQ (answers.texts.size (), 3u);
    EXPECT_FALSE (gnc_current_session_exist () && has_account ("First"));
    EXPECT_EQ (count (root / "local"), 0);
}

TEST_F (FileCloud, a_name_from_the_cloud_cannot_lead_out_of_the_folder)
{
    for (auto name : {"../book.gnucash", "..\\book.gnucash", "..", "C:book.gnucash"})
    {
        answers.next = {GTK_RESPONSE_OK};
        EXPECT_FALSE (gnc_file_cloud_open_in_folder (nullptr, name, to_utf8 (root / "local").c_str ())) << name;
    }
    EXPECT_EQ (answers.texts.size (), 4u);
    EXPECT_EQ (count (root), 2);
}

TEST_F (FileCloud, with_cloud_saving_off_there_is_nothing_to_choose_from)
{
    g_unsetenv ("GNC_CLOUD_TEST_FOLDER");
    answers.next = {GTK_RESPONSE_OK};
    gnc_file_cloud_open_from_cloud (nullptr);
    ASSERT_EQ (answers.texts.size (), 1u);
    EXPECT_NE (answers.texts[0].find ("Cloud saving is off"), std::string::npos) << answers.texts[0];

    g_setenv ("GNC_CLOUD_TEST_FOLDER", to_utf8 (cloud).c_str (), TRUE);
    gnc_file_cloud_open_from_cloud (nullptr);
    ASSERT_EQ (answers.texts.size (), 2u);
    EXPECT_NE (answers.texts[1].find ("no files"), std::string::npos) << answers.texts[1];
}

TEST_F (FileCloud, a_newer_cloud_copy_replaces_the_local_file)
{
    open_synced ();
    gnc_file_quit ();
    write_book (cloud_file, "Second");

    ASSERT_TRUE (open ());
    EXPECT_TRUE (has_account ("Second"));
    EXPECT_EQ (count (root / "local" / "history"), 1);
    EXPECT_TRUE (answers.texts.empty ());
}

TEST_F (FileCloud, the_user_is_told_where_unsent_changes_went)
{
    open_synced ();
    add_account (gnc_get_current_book (), "Unsent");
    auto_save ();
    gnc_file_quit ();
    write_book (cloud_file, "Second");

    answers.next = {GTK_RESPONSE_OK};
    ASSERT_TRUE (open ());
    EXPECT_TRUE (has_account ("Second"));
    EXPECT_FALSE (has_account ("Unsent"));
    ASSERT_EQ (answers.texts.size (), 1u);
    EXPECT_NE (answers.texts[0].find ("history"), std::string::npos);
}

TEST_F (FileCloud, a_stale_lock_does_not_hide_a_newer_version)
{
    open_synced ();
    gnc_file_quit ();
    write_book (cloud_file, "Second");
    std::ofstream {root / "local" / "book.gnucash.LCK"} << "";

    answers.next = {open_anyway};
    ASSERT_TRUE (open ());
    EXPECT_TRUE (has_account ("Second"));
}

TEST_F (FileCloud, a_file_locked_by_another_program_is_not_replaced)
{
    open_synced ();
    gnc_file_quit ();
    write_book (cloud_file, "Second");
    std::ofstream {root / "local" / "book.gnucash.LCK"} << "";

    answers.next = {open_read_only};
    ASSERT_TRUE (open ());
    EXPECT_TRUE (has_account ("First"));
    EXPECT_EQ (count (root / "local" / "history"), 0);
}

TEST_F (FileCloud, offline_the_local_file_can_be_opened)
{
    open_synced ();
    gnc_file_quit ();
    fs::rename (cloud, root / "away");

    answers.next = {GTK_RESPONSE_OK};
    ASSERT_TRUE (open ());
    EXPECT_TRUE (has_account ("First"));
    EXPECT_EQ (answers.texts.size (), 1u);
}

TEST_F (FileCloud, offline_opening_can_be_cancelled)
{
    open_synced ();
    gnc_file_quit ();
    fs::rename (cloud, root / "away");

    answers.next = {GTK_RESPONSE_CANCEL};
    EXPECT_FALSE (open ());
    EXPECT_FALSE (has_account ("First"));
    EXPECT_FALSE (fs::exists (root / "local" / "book.gnucash.LCK"));
    EXPECT_TRUE (fs::exists (local));
}

TEST_F (FileCloud, a_user_save_goes_to_the_cloud_at_once)
{
    open_synced ();
    add_account (gnc_get_current_book (), "Added");
    gnc_file_save (nullptr);
    ASSERT_TRUE (uploaded ());
    EXPECT_EQ (read (local), read (cloud_file));
    EXPECT_EQ (count (cloud / "history"), 1);
    EXPECT_TRUE (answers.texts.empty ());
}

TEST_F (FileCloud, an_auto_save_waits_and_leaving_asks)
{
    open_synced ();
    auto before = read (cloud_file);
    add_account (gnc_get_current_book (), "Added");
    auto_save ();
    EXPECT_TRUE (gnc_file_cloud_is_pending ());
    EXPECT_NE (read (local), before);

    answers.next = {GTK_RESPONSE_CANCEL};
    EXPECT_FALSE (gnc_file_query_save (nullptr, TRUE));
    EXPECT_TRUE (gnc_file_cloud_is_pending ());

    answers.next = {GTK_RESPONSE_CLOSE};
    EXPECT_TRUE (gnc_file_query_save (nullptr, TRUE));
    EXPECT_EQ (read (cloud_file), before);

    answers.next = {GTK_RESPONSE_YES};
    EXPECT_TRUE (gnc_file_query_save (nullptr, TRUE));
    EXPECT_FALSE (gnc_file_cloud_is_pending ());
    EXPECT_EQ (read (cloud_file), read (local));
    EXPECT_EQ (answers.texts.size (), 3u);
}

TEST_F (FileCloud, declined_changes_are_still_pending_next_time)
{
    open_synced ();
    add_account (gnc_get_current_book (), "Added");
    auto_save ();
    gnc_file_quit ();

    ASSERT_TRUE (open ());
    EXPECT_TRUE (has_account ("Added"));
    EXPECT_TRUE (gnc_file_cloud_is_pending ());
    gnc_file_cloud_save_now ();
    EXPECT_TRUE (uploaded ());
    EXPECT_EQ (read (cloud_file), read (local));
}

TEST_F (FileCloud, leaving_right_after_saving_waits_without_asking)
{
    open_synced ();
    add_account (gnc_get_current_book (), "Added");
    gnc_file_save (nullptr);
    EXPECT_TRUE (gnc_file_query_save (nullptr, TRUE));
    EXPECT_EQ (read (cloud_file), read (local));
    EXPECT_TRUE (answers.texts.empty ());
}

TEST_F (FileCloud, a_failed_cloud_save_keeps_the_local_one_and_can_be_retried)
{
    open_synced ();
    auto before = read (local);
    fs::rename (cloud, root / "away");
    add_account (gnc_get_current_book (), "Added");
    gnc_file_save (nullptr);
    EXPECT_TRUE (run_until ([this] { return !answers.texts.empty (); }));
    EXPECT_FALSE (qof_book_session_not_saved (gnc_get_current_book ()));
    EXPECT_NE (read (local), before);
    EXPECT_TRUE (gnc_file_cloud_is_pending ());

    /* Asked, then told that it failed again. */
    answers.next = {GTK_RESPONSE_YES, GTK_RESPONSE_CANCEL};
    EXPECT_FALSE (gnc_file_query_save (nullptr, TRUE));

    fs::rename (root / "away", cloud);
    answers.next = {GTK_RESPONSE_YES};
    EXPECT_TRUE (gnc_file_query_save (nullptr, TRUE));
    EXPECT_EQ (read (cloud_file), read (local));
}

/* The other computer changes the cloud copy while the file is open and changed here. */
class FileCloudConflict : public FileCloud
{
protected:
    void SetUp () override
    {
        FileCloud::SetUp ();
        if (IsSkipped ())
            return;
        open_synced ();
        write_book (cloud_file, "Other");
        add_account (gnc_get_current_book (), "Mine");
    }

    bool asked (size_t dialogs) { return run_until ([&] { return answers.texts.size () >= dialogs; }); }
};

TEST_F (FileCloudConflict, this_computers_version_can_be_kept)
{
    auto others = read (cloud_file);
    answers.next = {keep_local};
    gnc_file_save (nullptr);
    ASSERT_TRUE (uploaded ());
    EXPECT_EQ (read (cloud_file), read (local));
    EXPECT_EQ (read (fs::directory_iterator {cloud / "history"}->path ()), others);
    EXPECT_EQ (answers.texts.size (), 1u);
}

TEST_F (FileCloudConflict, the_cloud_version_can_be_kept)
{
    auto others = read (cloud_file);
    answers.next = {keep_cloud, GTK_RESPONSE_OK};
    gnc_file_save (nullptr);
    /* Asked, then told where the other version is. */
    ASSERT_TRUE (asked (2));
    ASSERT_TRUE (run_until ([] { return has_account ("Other"); }));
    EXPECT_FALSE (has_account ("Mine"));
    EXPECT_FALSE (gnc_file_cloud_is_pending ());
    EXPECT_EQ (read (cloud_file), others);
    EXPECT_EQ (count (cloud / "history"), 0);
    EXPECT_EQ (count (root / "local" / "history"), 1);
}

TEST_F (FileCloudConflict, unsaved_changes_go_into_history_with_the_rest)
{
    answers.next = {GTK_RESPONSE_CLOSE};
    gnc_file_save (nullptr);
    ASSERT_TRUE (asked (1));
    add_account (gnc_get_current_book (), "Later");

    /* Saving again asks again. By then there is something newer still. */
    answers.next = {keep_cloud, GTK_RESPONSE_OK};
    gnc_file_cloud_save_now ();
    ASSERT_TRUE (asked (3));
    ASSERT_TRUE (run_until ([] { return has_account ("Other"); }));
    gnc_file_quit ();

    auto old = fs::directory_iterator {root / "local" / "history"}->path ();
    g_unsetenv ("GNC_CLOUD_TEST_FOLDER");
    ASSERT_TRUE (gnc_file_open_file (nullptr, to_utf8 (old).c_str (), FALSE));
    EXPECT_TRUE (has_account ("Mine"));
    EXPECT_TRUE (has_account ("Later"));
}

TEST_F (FileCloudConflict, nothing_is_uploaded_until_the_user_decides)
{
    auto others = read (cloud_file);
    answers.next = {GTK_RESPONSE_CLOSE};
    gnc_file_save (nullptr);
    ASSERT_TRUE (asked (1));
    EXPECT_TRUE (gnc_file_cloud_is_pending ());
    EXPECT_EQ (read (cloud_file), others);

    /* Leaving asks which one to keep, not just whether to save. */
    answers.next = {GTK_RESPONSE_CANCEL};
    EXPECT_FALSE (gnc_file_query_save (nullptr, TRUE));
    EXPECT_EQ (answers.texts.size (), 2u);
    EXPECT_NE (answers.texts[1].find ("Which version"), std::string::npos);

    answers.next = {keep_local};
    EXPECT_TRUE (gnc_file_query_save (nullptr, TRUE));
    EXPECT_FALSE (gnc_file_cloud_is_pending ());
    EXPECT_EQ (read (cloud_file), read (local));
}

TEST_F (FileCloudConflict, leaving_with_the_cloud_version_gets_it_next_time)
{
    answers.next = {keep_cloud};
    gnc_file_save (nullptr);
    EXPECT_TRUE (gnc_file_query_save (nullptr, TRUE));
    EXPECT_EQ (answers.texts.size (), 1u);
    gnc_file_quit ();

    answers.next = {GTK_RESPONSE_OK};
    ASSERT_TRUE (open ());
    EXPECT_TRUE (has_account ("Other"));
    EXPECT_EQ (count (root / "local" / "history"), 1);
}

TEST_F (FileCloud, save_as_asks_about_the_old_file_and_uploads_the_new_one)
{
    open_synced ();
    add_account (gnc_get_current_book (), "Added");
    auto_save ();
    auto other = root / "local" / "other.gnucash";

    answers.next = {GTK_RESPONSE_CANCEL};
    gnc_file_do_save_as (nullptr, to_utf8 (other).c_str ());
    EXPECT_FALSE (fs::exists (other));

    answers.next = {GTK_RESPONSE_YES};
    gnc_file_do_save_as (nullptr, to_utf8 (other).c_str ());
    ASSERT_TRUE (uploaded ());
    EXPECT_EQ (read (cloud_file), read (local));
    EXPECT_EQ (read (cloud / "other.gnucash"), read (other));
}

TEST_F (FileCloud, reverting_asks_nothing_about_the_cloud)
{
    open_synced ();
    add_account (gnc_get_current_book (), "Saved");
    auto_save ();
    add_account (gnc_get_current_book (), "Unsaved");

    answers.next = {GTK_RESPONSE_YES};
    gnc_file_revert (nullptr);
    EXPECT_TRUE (has_account ("Saved"));
    EXPECT_FALSE (has_account ("Unsaved"));
    EXPECT_TRUE (gnc_file_cloud_is_pending ());
    EXPECT_EQ (answers.texts.size (), 1u);
}

TEST_F (FileCloud, turned_off_it_does_nothing)
{
    g_unsetenv ("GNC_CLOUD_TEST_FOLDER");
    write_book (local, "First");
    write_book (cloud_file, "Second");
    auto before = read (cloud_file);

    ASSERT_TRUE (open ());
    EXPECT_TRUE (has_account ("First"));
    add_account (gnc_get_current_book (), "Added");
    gnc_file_save (nullptr);
    EXPECT_FALSE (gnc_file_cloud_is_pending ());
    EXPECT_TRUE (gnc_file_query_save (nullptr, TRUE));
    EXPECT_EQ (read (cloud_file), before);
    EXPECT_TRUE (answers.texts.empty ());
}

/* Cloud saving set up in the settings, with an imitation of S3. */
class FileCloudS3 : public FileCloud
{
protected:
    void SetUp () override
    {
        FileCloud::SetUp ();
        if (IsSkipped ())
            return;
        g_unsetenv ("GNC_CLOUD_TEST_FOLDER");
        gnc_prefs_set_bool (group, "enabled", TRUE);
        gnc_prefs_set_string (group, "s3-endpoint", server.endpoint ().c_str ());
        gnc_prefs_set_string (group, "s3-bucket", "test-bucket");
        gnc_prefs_set_string (group, "s3-folder", "books");
        gnc_prefs_set_string (group, "s3-access-key-id", key_id.c_str ());
    }

    ~FileCloudS3 () override
    {
        try
        {
            gnc::cloud::secrets::remove ("s3-secret:" + key_id);
        }
        catch (const gnc::cloud::SecretsError&)
        {
        }
        for (auto name : {"google-client-secret:", "google-sign-in:"})
            try
            {
                gnc::cloud::secrets::remove (name + client_id);
            }
            catch (const gnc::cloud::SecretsError&)
            {
            }
        for (auto key : {"enabled", "s3-endpoint", "s3-bucket", "s3-folder", "s3-access-key-id", "sign-in",
                         "google-client-id", "aws-role-arn"})
            gnc_prefs_reset (group, key);
    }

    /* The files uploaded to the store. */
    std::vector<std::string> uploads () const
    {
        std::vector<std::string> result;
        for (const auto& request : server.requests)
            if (request.method == "PUT")
                result.push_back (request.path);
        return result;
    }

    static constexpr const char *group = "general.cloud";
    std::string key_id {"TESTKEY" + std::to_string (g_random_int ())};
    std::string client_id {"test-" + std::to_string (g_random_int ()) + ".apps.googleusercontent.com"};
    FakeS3Server server;
};

TEST_F (FileCloudS3, saving_uses_the_bucket_in_the_settings)
{
    try
    {
        gnc::cloud::secrets::store ("s3-secret:" + key_id, "test-secret");
    }
    catch (const gnc::cloud::SecretsError& error)
    {
        GTEST_SKIP () << error.what ();
    }
    write_book (local, "First");
    ASSERT_TRUE (open ());
    add_account (gnc_get_current_book (), "Added");
    gnc_file_save (nullptr);
    ASSERT_TRUE (uploaded ());
    EXPECT_EQ (uploads (), std::vector<std::string> {"/test-bucket/books/book.gnucash"});
    EXPECT_TRUE (answers.texts.empty ());
}

TEST_F (FileCloudS3, a_missing_secret_is_explained_and_nothing_is_sent)
{
    write_book (local, "First");
    /* Opening can't check the cloud either, so it asks whether to open the local file. */
    answers.next = {GTK_RESPONSE_OK};
    ASSERT_TRUE (open ());
    ASSERT_EQ (answers.texts.size (), 1u);
    EXPECT_NE (answers.texts[0].find ("secret"), std::string::npos) << answers.texts[0];

    add_account (gnc_get_current_book (), "Added");
    gnc_file_save (nullptr);
    ASSERT_TRUE (run_until ([this] { return answers.texts.size () > 1; }));
    EXPECT_NE (answers.texts[1].find ("secret"), std::string::npos) << answers.texts[1];
    EXPECT_TRUE (gnc_file_cloud_is_pending ());
    EXPECT_TRUE (uploads ().empty ());
}

TEST_F (FileCloudS3, google_without_its_client_secret_is_explained_and_opens_no_browser)
{
    gnc_prefs_set_enum (group, "sign-in", 1);
    gnc_prefs_set_string (group, "google-client-id", client_id.c_str ());
    gnc_prefs_set_string (group, "aws-role-arn", "arn:aws:iam::000000000000:role/test");
    write_book (local, "First");
    answers.next = {GTK_RESPONSE_OK};
    ASSERT_TRUE (open ());
    ASSERT_FALSE (answers.texts.empty ());
    for (const auto& text : answers.texts)
        EXPECT_NE (text.find ("client secret"), std::string::npos) << text;

    add_account (gnc_get_current_book (), "Added");
    gnc_file_save (nullptr);
    run_until ([] { return false; }, std::chrono::milliseconds {300});
    EXPECT_FALSE (gnc_file_cloud_is_pending ());
    EXPECT_TRUE (server.requests.empty ());
    /* Only the sign-in in the browser would ask that. */
    for (const auto& text : answers.texts)
        EXPECT_EQ (text.find ("browser"), std::string::npos) << text;
}

TEST_F (FileCloudS3, turning_it_off_takes_effect_at_the_next_save)
{
    gnc_prefs_set_bool (group, "enabled", FALSE);
    write_book (local, "First");
    ASSERT_TRUE (open ());
    add_account (gnc_get_current_book (), "Added");
    gnc_file_save (nullptr);
    EXPECT_FALSE (gnc_file_cloud_is_pending ());
    EXPECT_TRUE (server.requests.empty ());

    gnc_prefs_set_bool (group, "enabled", TRUE);
    /* GnuCash names its backup copies by the second, and can't save twice in one. */
    g_usleep (1100000);
    add_account (gnc_get_current_book (), "More");
    gnc_file_save (nullptr);
    EXPECT_TRUE (gnc_file_cloud_is_pending ());
}

/* The Cloud page of Preferences, on its own. */
class CloudPrefsPage : public FileCloudS3
{
protected:
    void SetUp () override
    {
        FileCloudS3::SetUp ();
        if (IsSkipped ())
            return;
        builder = gtk_builder_new ();
        gnc_builder_add_from_file (builder, "dialog-cloud-prefs.glade", "cloud_prefs");
        page = GTK_WIDGET (gtk_builder_get_object (builder, "cloud_prefs"));
        ASSERT_TRUE (page);
        gtk_builder_connect_signals_full (builder, gnc_builder_connect_full_func, nullptr);
        /* As Preferences would show it. */
        gtk_entry_set_text (get<GtkEntry> ("pref/general.cloud/s3-access-key-id"), key_id.c_str ());
        window = gtk_window_new (GTK_WINDOW_TOPLEVEL);
        gtk_container_add (GTK_CONTAINER (window), page);
        gtk_widget_show_all (window);
        run_until ([] { return false; }, std::chrono::milliseconds {200});
    }

    ~CloudPrefsPage () override
    {
        if (window)
            gtk_widget_destroy (window);
        if (builder)
            g_object_unref (builder);
    }

    template <typename Type> Type *get (const char *name)
    {
        return reinterpret_cast<Type*> (gtk_builder_get_object (builder, name));
    }
    std::string text (const char *label) { return gtk_label_get_text (get<GtkLabel> (label)); }

    GtkBuilder *builder {};
    GtkWidget *page {}, *window {};
};

TEST_F (CloudPrefsPage, shows_the_settings_and_saves_the_secret)
{
    EXPECT_EQ (std::string {gtk_entry_get_text (get<GtkEntry> ("pref/general.cloud/s3-bucket"))}, "");
    EXPECT_NE (text ("cloud_secret_status").find ("No secret"), std::string::npos)
        << text ("cloud_secret_status");

    gtk_entry_set_text (get<GtkEntry> ("cloud_secret"), "test-secret");
    gtk_button_clicked (get<GtkButton> ("cloud_save_secret"));
    EXPECT_EQ (std::string {gtk_entry_get_text (get<GtkEntry> ("cloud_secret"))}, "");
    EXPECT_NE (text ("cloud_secret_status").find ("is saved"), std::string::npos)
        << text ("cloud_secret_status");
    EXPECT_EQ (gnc::cloud::secrets::find ("s3-secret:" + key_id), "test-secret");

    /* Another key has no secret yet. */
    gtk_entry_set_text (get<GtkEntry> ("pref/general.cloud/s3-access-key-id"), "OTHERKEY");
    EXPECT_NE (text ("cloud_secret_status").find ("No secret"), std::string::npos);
}

TEST_F (CloudPrefsPage, the_connection_can_be_tested)
{
    gnc::cloud::secrets::store ("s3-secret:" + key_id, "test-secret");
    gtk_button_clicked (get<GtkButton> ("cloud_test"));
    EXPECT_NE (text ("cloud_test_result").find ("can reach"), std::string::npos) << text ("cloud_test_result");
    EXPECT_EQ (server.requests.at (0).method, "HEAD");

    gnc_prefs_set_string (group, "s3-endpoint", "http://s3.example.com");
    gtk_button_clicked (get<GtkButton> ("cloud_test"));
    EXPECT_NE (text ("cloud_test_result").find ("can't use"), std::string::npos) << text ("cloud_test_result");
    EXPECT_NE (text ("cloud_test_result").find ("https"), std::string::npos);
}

TEST_F (CloudPrefsPage, keeps_the_google_client_secret_and_shows_the_sign_in)
{
    auto google = get<GtkToggleButton> ("pref/general.cloud/sign-in=google");
    gtk_toggle_button_set_active (google, TRUE);
    EXPECT_FALSE (gtk_widget_get_sensitive (get<GtkWidget> ("cloud_secret")));
    EXPECT_TRUE (gtk_widget_get_sensitive (get<GtkWidget> ("cloud_google_sign_in")));
    gtk_toggle_button_set_active (get<GtkToggleButton> ("pref/general.cloud/sign-in=access-key"), TRUE);
    EXPECT_TRUE (gtk_widget_get_sensitive (get<GtkWidget> ("cloud_secret")));
    EXPECT_FALSE (gtk_widget_get_sensitive (get<GtkWidget> ("cloud_google_sign_in")));

    gtk_entry_set_text (get<GtkEntry> ("pref/general.cloud/google-client-id"), client_id.c_str ());
    EXPECT_NE (text ("cloud_google_secret_status").find ("No client secret"), std::string::npos)
        << text ("cloud_google_secret_status");
    EXPECT_NE (text ("cloud_google_status").find ("Not signed in"), std::string::npos);

    gtk_entry_set_text (get<GtkEntry> ("cloud_google_secret"), "test-client-secret");
    gtk_button_clicked (get<GtkButton> ("cloud_save_google_secret"));
    EXPECT_EQ (std::string {gtk_entry_get_text (get<GtkEntry> ("cloud_google_secret"))}, "");
    EXPECT_NE (text ("cloud_google_secret_status").find ("is saved"), std::string::npos);
    EXPECT_EQ (gnc::cloud::secrets::find ("google-client-secret:" + client_id), "test-client-secret");

    /* A sign-in saved earlier, which signing out forgets. */
    gnc::cloud::SavedSignIn::in_credential_storage (client_id).save
        (R"({"refresh_token":"refresh-1","account_id":"1234567890","email":"user@example.com"})");
    gtk_entry_set_text (get<GtkEntry> ("pref/general.cloud/google-client-id"), "");
    gtk_entry_set_text (get<GtkEntry> ("pref/general.cloud/google-client-id"), client_id.c_str ());
    EXPECT_NE (text ("cloud_google_status").find ("user@example.com (Google account ID 1234567890)"),
               std::string::npos) << text ("cloud_google_status");
    gtk_button_clicked (get<GtkButton> ("cloud_google_sign_out"));
    EXPECT_NE (text ("cloud_google_status").find ("Not signed in"), std::string::npos)
        << text ("cloud_google_status");
    EXPECT_FALSE (gnc::cloud::secrets::find ("google-sign-in:" + client_id));
}

int
main (int argc, char **argv)
{
    ::testing::InitGoogleTest (&argc, argv);

    /* Keep away from the real settings and data. */
    std::unique_ptr<char, decltype (&g_free)>
        home {g_dir_make_tmp ("gnc-file-cloud-home-XXXXXX", nullptr), g_free};
    g_setenv ("GNC_DATA_HOME", home.get (), TRUE);
    g_setenv ("GNC_CONFIG_HOME", home.get (), TRUE);
    g_setenv ("GSETTINGS_BACKEND", "memory", TRUE);

    s_have_display = gtk_init_check (&argc, &argv);
    gnc_engine_init (argc, argv);
    gnc_prefs_init ();
    gnc_file_cloud_init ();
    auto result = RUN_ALL_TESTS ();

    std::error_code ignored;
    fs::remove_all (from_utf8 (home.get ()), ignored);
    return result;
}
