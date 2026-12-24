/********************************************************************\
 * gnc-file-cloud.cpp -- Connects opening, saving and quitting to cloud saving.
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

#include <config.h>

#include <chrono>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <string>

#include <glib/gi18n.h>
#include <gtk/gtk.h>

#include "dialog-preferences.h"
#include "dialog-utils.h"
#include "gnc-cloud-files.hpp"
#include "gnc-cloud-folder-store.hpp"
#include "gnc-cloud-google-auth.hpp"
#include "gnc-cloud-google.hpp"
#include "gnc-cloud-s3-store.hpp"
#include "gnc-cloud-secrets.hpp"
#include "gnc-cloud-sync.hpp"
#include "gnc-cloud-uploader.hpp"
#include "gnc-file-cloud.h"
#include "gnc-file.h"
#include "gnc-filepath-utils.h"
#include "gnc-gui-query.h"
#include "gnc-hooks.h"
#include "gnc-main-window.h"
#include "gnc-prefs.h"
#include "gnc-session.h"
#include "gnc-ui.h"
#include "gnc-ui-util.h"
#include "gnc-uri-utils.h"
#include "gnc-window.h"
#include "qof.h"

namespace fs = std::filesystem;
using namespace gnc::cloud;
using Event = Uploader::Event;

static const QofLogModule log_module = "gnc.gui.cloud";

/* The open file, if it is one that is saved to the cloud. */
static std::unique_ptr<Uploader> s_uploader;
static std::string s_path;

static guint s_timer = 0;
/* Set when the settings change, so that the next save uses the new ones. */
static bool s_settings_changed = false;
static gboolean s_auto_save = FALSE;
/* Set while a dialog waits for the upload, and deals with the result itself. */
static bool s_waiting = false;
/* Tells the user about a failure or a conflict, without stopping other work. */
static GtkWidget *s_notice = nullptr;

/* The answers about a conflict. */
constexpr int keep_cloud = 1;
constexpr int keep_local = 2;

static void uploader_changed ();

static Uploader::TimePoint
now ()
{
    return std::chrono::steady_clock::now ();
}

constexpr const char* prefs_group = "general.cloud";

static std::string
pref_text (const char *name)
{
    std::unique_ptr<char, decltype (&g_free)> value {gnc_prefs_get_string (prefs_group, name), g_free};
    return value ? g_strstrip (value.get ()) : "";
}

/* The name of the secret of an access key in the credential storage. */
static std::string
secret_name (const std::string& key_id)
{
    return "s3-secret:" + key_id;
}

/* The name of a Google client's secret in the credential storage. */
static std::string
google_secret_name (const std::string& client_id)
{
    return "google-client-secret:" + client_id;
}

static bool
uses_google ()
{
    return gnc_prefs_get_enum (prefs_group, "sign-in") == 1;
}

/* The Google sign-in for these settings. It is kept while they stay the same, so that its credentials
 * are used again. Throws StoreError if the settings can't be used. */
static std::shared_ptr<GoogleAuth>
google_auth (const std::string& client_id, const std::string& role_arn, const std::string& region)
{
    static std::shared_ptr<GoogleAuth> s_auth;
    if (client_id.empty ())
        throw StoreError {StoreError::Kind::failed,
                          _("No Google client ID has been set, in Preferences on the Cloud page.")};
    if (role_arn.empty ())
        throw StoreError {StoreError::Kind::failed,
                          _("No AWS role has been set, in Preferences on the Cloud page.")};
    std::optional<std::string> secret;
    try
    {
        secret = secrets::find (google_secret_name (client_id));
    }
    catch (const SecretsError& error)
    {
        throw StoreError {StoreError::Kind::failed, error.what ()};
    }
    if (!secret)
        throw StoreError {StoreError::Kind::failed,
                          _("The Google client secret isn't saved on this computer. Enter it in "
                            "Preferences, on the Cloud page.")};

    GoogleAuth::Settings settings {{client_id, *secret}, role_arn, sts_url (region)};
    if (s_auth)
    {
        const auto& old = s_auth->settings ();
        if (old.client.id == client_id && old.client.secret == *secret && old.role_arn == role_arn &&
            old.sts_url == settings.sts_url)
            return s_auth;
    }
    s_auth = std::make_shared<GoogleAuth> (std::move (settings), SavedSignIn::in_credential_storage (client_id));
    return s_auth;
}

static std::shared_ptr<GoogleAuth>
google_auth_from_prefs ()
{
    return google_auth (pref_text ("google-client-id"), pref_text ("aws-role-arn"), pref_text ("s3-region"));
}

/* Credentials from the Google sign-in. They never open the browser, since they can be wanted at any
 * time, such as for a queued save. */
static S3Store::CredentialSource
google_credentials ()
{
    auto auth = google_auth_from_prefs ();
    return [auth] () -> S3Credentials
    {
        try
        {
            return auth->credentials ();
        }
        catch (const StoreError& error)
        {
            if (error.kind () != StoreError::Kind::not_signed_in)
                throw;
            throw StoreError {StoreError::Kind::not_signed_in,
                              std::string {error.what ()} + ". " +
                              _("Save the file to sign in with Google again.")};
        }
    };
}

/* The S3 store in the settings, whether or not cloud saving is on. Throws StoreError if the settings
 * can't be used. */
static std::shared_ptr<Store>
make_s3_store ()
{
    S3Settings settings {pref_text ("s3-endpoint"), pref_text ("s3-region"), pref_text ("s3-bucket"),
                         pref_text ("s3-folder")};
    if (uses_google ())
        return std::make_shared<S3Store> (std::move (settings), google_credentials ());
    auto key_id = pref_text ("s3-access-key-id");
    /* Read each time, so that a secret saved later is used, and the store can't outlive a removed one. */
    auto credentials = [key_id] () -> S3Credentials
    {
        if (key_id.empty ())
            throw StoreError {StoreError::Kind::not_signed_in,
                              _("No access key ID has been set, in Preferences on the Cloud page.")};
        std::optional<std::string> secret;
        try
        {
            secret = secrets::find (secret_name (key_id));
        }
        catch (const SecretsError& error)
        {
            throw StoreError {StoreError::Kind::not_signed_in, error.what ()};
        }
        if (!secret)
            throw StoreError {StoreError::Kind::not_signed_in,
                              _("The secret access key isn't saved on this computer. Enter it in "
                                "Preferences, on the Cloud page.")};
        return {key_id, *secret, {}};
    };
    return std::make_shared<S3Store> (std::move (settings), std::move (credentials));
}

/* The store that is set up, or null if cloud saving is off. Throws StoreError if the settings can't be
 * used. The environment variable is for developing and testing: it makes a local folder stand in for
 * a store. */
static std::shared_ptr<Store>
make_store ()
{
    if (auto folder = g_getenv ("GNC_CLOUD_TEST_FOLDER"); folder && *folder)
        return std::make_shared<FolderStore> (from_utf8 (folder));
    if (!gnc_prefs_get_bool (prefs_group, "enabled"))
        return nullptr;
    return make_s3_store ();
}

static fs::path
state_dir ()
{
    return from_utf8 (gnc_userdata_dir ()) / "cloud-sync";
}

/* SQLite files are written as each change is made, so they can't be copied like XML files. */
static bool
is_sqlite (const fs::path& path)
{
    char start[16] {};
    std::ifstream {path, std::ios::binary}.read (start, sizeof start);
    return std::memcmp (start, "SQLite format 3", sizeof start) == 0;
}

/* The path of a session's file, or an empty string if it isn't an XML file. */
static std::string
session_path (QofSession *session)
{
    auto url = session ? qof_session_get_url (session) : nullptr;
    if (!url || !*url || !gnc_uri_targets_local_fs (url))
        return {};
    std::unique_ptr<char, decltype (&g_free)>
        scheme {gnc_uri_get_scheme (url), g_free}, path {gnc_uri_get_path (url), g_free};
    if (!path || g_strcmp0 (scheme.get (), "sqlite3") == 0 || is_sqlite (from_utf8 (path.get ())))
        return {};
    return path.get ();
}

/* Keep the window responsive, but the user waiting, until done() is true. */
static void
wait_until (GtkWindow *parent, const char *message, const std::function<bool()>& done)
{
    /* Don't flash a dialog for something quick. */
    for (int i = 0; i < 10; ++i)
    {
        if (done ())
            return;
        g_usleep (30000);
    }

    struct Wait
    {
        const std::function<bool()>& done;
        GtkDialog *dialog;
        bool finished;
    };
    auto dialog = gtk_message_dialog_new (parent, GTK_DIALOG_MODAL, GTK_MESSAGE_INFO,
                                          GTK_BUTTONS_NONE, "%s", message);
    auto spinner = gtk_spinner_new ();
    gtk_spinner_start (GTK_SPINNER (spinner));
    gtk_box_pack_end (GTK_BOX (gtk_message_dialog_get_message_area (GTK_MESSAGE_DIALOG (dialog))),
                      spinner, FALSE, FALSE, 6);
    gtk_widget_show (spinner);

    Wait wait {done, GTK_DIALOG (dialog), false};
    auto check = [] (gpointer data) -> gboolean
    {
        auto wait = static_cast<Wait*> (data);
        if (!wait->finished && wait->done ())
        {
            wait->finished = true;
            gtk_dialog_response (wait->dialog, GTK_RESPONSE_OK);
        }
        return G_SOURCE_CONTINUE;
    };
    auto timer = g_timeout_add (100, check, &wait);
    /* Closing the dialog can't stop a transfer, so just show it again. */
    while (!wait.finished)
        gtk_dialog_run (GTK_DIALOG (dialog));
    g_source_remove (timer);
    gtk_widget_destroy (dialog);
}

/* Run something slow in another thread, and return its result or throw its exception. */
template <typename Function> static auto
run_waiting (GtkWindow *parent, const char *message, Function function)
{
    auto result = std::async (std::launch::async, std::move (function));
    wait_until (parent, message, [&result]
    {
        return result.wait_for (std::chrono::seconds {0}) == std::future_status::ready;
    });
    return result.get ();
}

/* The answer that opens the browser again. */
constexpr int open_again = 1;

/* Sign in with Google in the browser, while the user waits. Returns false, with the reason, if that
 * didn't happen. */
static bool
browser_sign_in (GtkWindow *parent, GoogleAuth& auth, std::string& reason)
{
    std::unique_ptr<BrowserSignIn> sign_in;
    try
    {
        sign_in = std::make_unique<BrowserSignIn> (auth.settings ().client);
    }
    catch (const StoreError& error)
    {
        reason = error.what ();
        return false;
    }
    auto open = [parent, &sign_in]
    {
        GError *error = nullptr;
        if (!gtk_show_uri_on_window (parent, sign_in->url ().c_str (), GDK_CURRENT_TIME, &error))
        {
            PWARN ("Cannot open the browser: %s", error ? error->message : "");
            g_clear_error (&error);
        }
    };
    open ();
    auto result = std::async (std::launch::async, [&sign_in]
    {
        return sign_in->finish (std::chrono::minutes {5});
    });

    auto dialog = gtk_message_dialog_new (parent, GTK_DIALOG_MODAL, GTK_MESSAGE_INFO, GTK_BUTTONS_NONE,
                                          "%s", _("Sign in with Google in your browser."));
    gtk_message_dialog_format_secondary_text
        (GTK_MESSAGE_DIALOG (dialog), "%s",
         _("GnuCash goes on when you have signed in. If no browser page opened, choose Open Browser "
           "Again."));
    gtk_dialog_add_buttons (GTK_DIALOG (dialog), _("_Cancel"), GTK_RESPONSE_CANCEL,
                            _("_Open Browser Again"), open_again, nullptr);
    auto check = [] (gpointer data) -> gboolean
    {
        auto pair = static_cast<std::pair<GtkDialog*, std::future<GoogleTokens>*>*> (data);
        if (pair->second->wait_for (std::chrono::seconds {0}) == std::future_status::ready)
            gtk_dialog_response (pair->first, GTK_RESPONSE_OK);
        return G_SOURCE_CONTINUE;
    };
    std::pair<GtkDialog*, std::future<GoogleTokens>*> watched {GTK_DIALOG (dialog), &result};
    auto timer = g_timeout_add (200, check, &watched);
    int response;
    while ((response = gtk_dialog_run (GTK_DIALOG (dialog))) == open_again)
        open ();
    g_source_remove (timer);
    gtk_widget_destroy (dialog);
    if (response != GTK_RESPONSE_OK)
        sign_in->cancel ();

    try
    {
        auth.signed_in (result.get ());
        return true;
    }
    catch (const StoreError& error)
    {
        reason = error.what ();
        return false;
    }
}

/* Before something that the user asked for, sign in with Google, in the browser if that is needed.
 * A failure is left for the request itself to report. Never call it for a queued save. */
static void
sign_in_if_needed (GtkWindow *parent, bool even_if_off = false)
{
    if (g_getenv ("GNC_CLOUD_TEST_FOLDER") || !uses_google () ||
        !(even_if_off || gnc_prefs_get_bool (prefs_group, "enabled")))
        return;
    std::shared_ptr<GoogleAuth> auth;
    try
    {
        auth = google_auth_from_prefs ();
        if (auth->has_sign_in ())
        {
            run_waiting (parent, _("Signing in…"), [auth] { auth->credentials (); });
            return;
        }
    }
    catch (const StoreError& error)
    {
        if (!auth || error.kind () != StoreError::Kind::not_signed_in)
            return;
    }
    std::string reason;
    if (!browser_sign_in (parent, *auth, reason))
        PWARN ("Not signed in with Google: %s", reason.c_str ());
}

static void
show_status (const char *message)
{
    auto window = gnc_ui_get_main_window (nullptr);
    if (!window || !GNC_IS_MAIN_WINDOW (window))
        return;
    auto statusbar = GTK_STATUSBAR (gnc_window_get_statusbar (GNC_WINDOW (window)));
    auto context = gtk_statusbar_get_context_id (statusbar, "cloud");
    gtk_statusbar_remove_all (statusbar, context);
    if (message)
        gtk_statusbar_push (statusbar, context, message);
}

static void
close_notice ()
{
    if (s_notice)
        gtk_widget_destroy (s_notice);
}

/* Show a dialog without waiting for the answer, because this can happen at any time. */
static void
show_notice (GtkWidget *dialog, GCallback response)
{
    close_notice ();
    s_notice = dialog;
    g_signal_connect (dialog, "response", response, nullptr);
    g_signal_connect (dialog, "destroy", G_CALLBACK (gtk_widget_destroyed), &s_notice);
    gtk_widget_show (dialog);
}

static void
show_failure (const std::string& reason)
{
    auto dialog =
        gtk_message_dialog_new (gnc_ui_get_main_window (nullptr), GTK_DIALOG_DESTROY_WITH_PARENT,
                                GTK_MESSAGE_WARNING, GTK_BUTTONS_CLOSE,
                                "%s", _("The file couldn't be saved to the cloud."));
    gtk_message_dialog_format_secondary_text
        (GTK_MESSAGE_DIALOG (dialog),
         _("Your changes are safe on this computer. Save again to try again.\n\n%s"),
         reason.c_str ());
    show_notice (dialog, G_CALLBACK (gtk_widget_destroy));
}

static std::string
time_text (std::time_t time)
{
    std::unique_ptr<GDateTime, decltype (&g_date_time_unref)>
        date {g_date_time_new_from_unix_local (time), g_date_time_unref};
    std::unique_ptr<char, decltype (&g_free)>
        text {date ? g_date_time_format (date.get (), "%x %X") : nullptr, g_free};
    return text ? text.get () : "?";
}

/* Ask which version to keep, after an upload found that the store's version has other changes. */
static GtkWidget *
conflict_dialog (GtkWindow *parent, GtkDialogFlags flags, const char *more)
{
    auto dialog = gtk_message_dialog_new (parent, flags, GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE, "%s",
                                          _("Which version of this file do you want to keep?"));
    std::string text = _("The version in the cloud was changed by another computer, and this one "
                         "doesn't have those changes. So yours is saved on this computer, but not in "
                         "the cloud.");
    if (const auto& cloud = s_uploader->conflict ())
    {
        std::error_code error;
        auto path = from_utf8 (s_path);
        std::unique_ptr<char, decltype (&g_free)>
            times {g_strdup_printf (_("In the cloud: saved %s\nOn this computer: saved %s"),
                                    time_text (cloud->modified).c_str (),
                                    fs::exists (path, error)
                                        ? time_text (file_modified (path)).c_str () : "?"), g_free};
        text += std::string {"\n\n"} + times.get ();
    }
    text += std::string {"\n\n"} + _("The one that you don't keep goes into a \"history\" folder.");
    if (more)
        text += std::string {" "} + more;
    gtk_message_dialog_format_secondary_text (GTK_MESSAGE_DIALOG (dialog), "%s", text.c_str ());
    return dialog;
}

static void
add_conflict_choices (GtkWidget *dialog)
{
    gtk_dialog_add_buttons (GTK_DIALOG (dialog), _("Keep the _Cloud Version"), keep_cloud,
                            _("Keep _This Computer's Version"), keep_local, nullptr);
}

/* Open the store's version in place of the one that is open. */
static void
switch_to_cloud_version ()
{
    auto parent = gnc_ui_get_main_window (nullptr);
    if (!gnc_main_window_all_finish_pending ())
        return;

    /* Save anything new, so that it goes into the history folder with the rest. It isn't for the
     * store, so treat it like an auto-save. */
    auto session = gnc_get_current_session ();
    if (qof_book_session_not_saved (qof_session_get_book (session)))
    {
        s_auto_save = TRUE;
        gnc_file_save (parent);
        s_auto_save = FALSE;
        if (!s_uploader || session != gnc_get_current_session () ||
            qof_book_session_not_saved (qof_session_get_book (session)))
            return;
    }
    try
    {
        s_uploader->prefer_cloud ();
    }
    catch (const std::exception& error)
    {
        show_failure (error.what ());
        return;
    }
    std::string url = qof_session_get_url (session);
    gnc_file_cloud_forget ();
    /* This gets the newer version, and tells the user where the other one is. */
    gnc_file_open_file (parent, url.c_str (), FALSE);
}

static void
conflict_response (GtkWidget *dialog, int response, gpointer)
{
    gtk_widget_destroy (dialog);
    if (!s_uploader || s_waiting)
        return;
    if (response == keep_cloud)
        switch_to_cloud_version ();
    else if (response == keep_local)
    {
        sign_in_if_needed (gnc_ui_get_main_window (nullptr));
        if (!s_uploader)
            return;
        s_uploader->upload_now (now (), true);
        uploader_changed ();
    }
}

static void
show_conflict ()
{
    auto dialog = conflict_dialog (gnc_ui_get_main_window (nullptr),
                                   GTK_DIALOG_DESTROY_WITH_PARENT, nullptr);
    gtk_dialog_add_button (GTK_DIALOG (dialog), _("Decide _Later"), GTK_RESPONSE_CLOSE);
    add_conflict_choices (dialog);
    show_notice (dialog, G_CALLBACK (conflict_response));
}

/* Do whatever is due, and show what happened. */
static void
poll_uploader ()
{
    if (!s_uploader || s_waiting)
        return;
    switch (s_uploader->poll (now ()))
    {
    case Event::none:
        return;
    case Event::started:
        /* Whatever it was about is being tried again. */
        close_notice ();
        show_status (_("Saving to the cloud…"));
        break;
    case Event::finished:
        show_status (_("Saved to the cloud."));
        break;
    case Event::failed:
        PWARN ("Cloud save failed: %s", s_uploader->error ().c_str ());
        show_status (_("Not saved to the cloud."));
        show_failure (s_uploader->error ());
        break;
    case Event::conflict:
        show_status (_("Not saved to the cloud."));
        show_conflict ();
        break;
    }
    gnc_main_window_update_all_titles ();
}

static gboolean
timer_cb (gpointer)
{
    poll_uploader ();
    if (s_uploader && s_uploader->active ())
        return G_SOURCE_CONTINUE;
    s_timer = 0;
    return G_SOURCE_REMOVE;
}

/* Call this after anything that can give the uploader something to do. */
static void
uploader_changed ()
{
    poll_uploader ();
    if (!s_timer && s_uploader && s_uploader->active ())
        s_timer = g_timeout_add_seconds (1, timer_cb, nullptr);
    gnc_main_window_update_all_titles ();
}

static void
follow (const std::string& path)
{
    gnc_file_cloud_forget ();
    s_settings_changed = false;
    if (path.empty ())
        return;
    try
    {
        if (auto store = make_store ())
        {
            s_uploader = std::make_unique<Uploader> (store, from_utf8 (path), state_dir ());
            s_path = path;
        }
    }
    catch (const StoreError& error)
    {
        PWARN ("Cannot use the cloud settings: %s", error.what ());
        show_failure (error.what ());
    }
}

static void
book_opened (QofSession *session, gpointer)
{
    follow (qof_book_is_readonly (qof_session_get_book (session)) ? "" : session_path (session));
    if (!s_uploader)
        return;
    s_uploader->opened (now ());
    uploader_changed ();
}

static void
book_saved (QofSession *session, gpointer)
{
    auto path = session_path (session);
    if (!s_uploader || path != s_path || s_settings_changed)
        follow (path);
    if (!s_uploader)
        return;
    if (!s_auto_save)
        sign_in_if_needed (gnc_ui_get_main_window (nullptr));
    s_uploader->saved (s_auto_save, now ());
    uploader_changed ();
}

static void
book_closed (QofSession*, gpointer)
{
    gnc_file_cloud_forget ();
}

static void
settings_changed (gpointer, gchar*, gpointer)
{
    s_settings_changed = true;
}

void
gnc_file_cloud_init (void)
{
    gnc_hook_add_dangler (HOOK_BOOK_OPENED, (GFunc)book_opened, nullptr, nullptr);
    gnc_hook_add_dangler (HOOK_BOOK_SAVED, (GFunc)book_saved, nullptr, nullptr);
    gnc_hook_add_dangler (HOOK_BOOK_CLOSED, (GFunc)book_closed, nullptr, nullptr);
    gnc_prefs_register_group_cb (prefs_group, (gpointer)settings_changed, nullptr);
    gnc_preferences_add_page ("dialog-cloud-prefs.glade", "cloud_prefs", _("Cloud"));
}

void
gnc_file_cloud_forget (void)
{
    if (s_timer)
        g_source_remove (s_timer);
    s_timer = 0;
    close_notice ();
    s_uploader.reset ();
    s_path.clear ();
}

void
gnc_file_cloud_set_auto_save (gboolean auto_save)
{
    s_auto_save = auto_save;
}

gboolean
gnc_file_cloud_is_pending (void)
{
    return s_uploader && s_uploader->pending ();
}

void
gnc_file_cloud_save_now (void)
{
    if (!s_uploader)
        return;
    sign_in_if_needed (gnc_ui_get_main_window (nullptr));
    s_uploader->upload_now (now ());
    uploader_changed ();
}

gboolean
gnc_file_cloud_fetch_newer (GtkWindow *parent, const char *path_text, gboolean is_readonly)
{
    if (!path_text || !*path_text)
        return TRUE;

    bool have_local = false;
    std::string reason;
    try
    {
        auto store = make_store ();
        if (!store)
            return TRUE;
        auto path = from_utf8 (path_text);
        have_local = fs::exists (path);
        if (have_local && is_sqlite (path))
            return TRUE;
        auto lock = path;
        lock += ".LCK";
        if (is_readonly && fs::exists (lock))
            return TRUE;

        sign_in_if_needed (parent);
        Sync sync {*store, path, state_dir ()};
        auto fetched = run_waiting (parent, _("Getting the latest version from the cloud…"),
                                    [&sync] () -> std::optional<Sync::FetchResult>
        {
            if (!sync.cloud_is_newer ())
                return std::nullopt;
            return sync.fetch ();
        });
        if (fetched && fetched->had_pending_changes && fetched->history_file)
            gnc_info_dialog (parent,
                             _("The version in the cloud is newer, so it replaced the one on this "
                               "computer, which had changes that weren't in the cloud. That version "
                               "is now here:\n\n%s"),
                             to_utf8 (*fetched->history_file).c_str ());
        return TRUE;
    }
    catch (const std::exception& error)
    {
        reason = error.what ();
        PWARN ("Cannot get the cloud version: %s", reason.c_str ());
    }

    const char *title = _("GnuCash couldn't check the cloud for a newer version of this file.");
    if (!have_local)
    {
        gnc_warning_dialog (parent, "%s\n\n%s", title, reason.c_str ());
        return TRUE;
    }
    auto dialog = gtk_message_dialog_new (parent, GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING,
                                          GTK_BUTTONS_NONE, "%s", title);
    gtk_message_dialog_format_secondary_text
        (GTK_MESSAGE_DIALOG (dialog),
         _("You can open the version on this computer, but it may not be the latest.\n\n%s"),
         reason.c_str ());
    gtk_dialog_add_buttons (GTK_DIALOG (dialog), _("_Cancel"), GTK_RESPONSE_CANCEL,
                            _("_Open This Version"), GTK_RESPONSE_OK, nullptr);
    gtk_dialog_set_default_response (GTK_DIALOG (dialog), GTK_RESPONSE_OK);
    auto response = gtk_dialog_run (GTK_DIALOG (dialog));
    gtk_widget_destroy (dialog);
    return response == GTK_RESPONSE_OK;
}

/* Finish what is due, and return whether everything is now in the store. */
static bool
finish_upload (GtkWindow *parent, std::string& reason)
{
    s_waiting = true;
    bool failed = false;
    wait_until (parent, _("Saving to the cloud…"), [&failed]
    {
        auto event = s_uploader->poll (now ());
        if (event == Event::failed || event == Event::conflict)
            failed = true;
        return failed || !s_uploader->in_progress (now ());
    });
    s_waiting = false;
    reason = failed ? s_uploader->error () : "";
    return !s_uploader->pending ();
}

/* Ask about a conflict when leaving the file. Returns the answer, or GTK_RESPONSE_CANCEL. */
static int
query_conflict (GtkWindow *parent, bool can_cancel)
{
    auto dialog = conflict_dialog (parent, GTK_DIALOG_MODAL,
                                   _("If you keep the cloud version, you get it the next time you "
                                     "open this file here."));
    if (can_cancel)
        gtk_dialog_add_button (GTK_DIALOG (dialog), _("_Cancel"), GTK_RESPONSE_CANCEL);
    add_conflict_choices (dialog);
    auto response = gtk_dialog_run (GTK_DIALOG (dialog));
    gtk_widget_destroy (dialog);
    if (response == keep_cloud || response == keep_local)
        return response;
    /* Opening the file again would choose the cloud version anyway. */
    return can_cancel ? GTK_RESPONSE_CANCEL : keep_cloud;
}

gboolean
gnc_file_cloud_query_upload (GtkWindow *parent, gboolean can_cancel)
{
    std::string reason;
    close_notice ();
    while (gnc_file_cloud_is_pending ())
    {
        if (s_uploader->in_progress (now ()) && finish_upload (parent, reason))
            break;

        if (s_uploader->in_conflict ())
        {
            auto choice = query_conflict (parent, can_cancel);
            if (choice == keep_local)
            {
                sign_in_if_needed (parent);
                s_uploader->upload_now (now (), true);
                continue;
            }
            if (choice != keep_cloud)
                return FALSE;
            try
            {
                s_uploader->prefer_cloud ();
            }
            catch (const std::exception& error)
            {
                /* Without this note, the file's times decide which version is used. */
                PWARN ("Cannot record the choice: %s", error.what ());
            }
            return TRUE;
        }

        auto dialog = gtk_message_dialog_new (parent, GTK_DIALOG_MODAL,
                                              reason.empty () ? GTK_MESSAGE_QUESTION
                                                              : GTK_MESSAGE_WARNING,
                                              GTK_BUTTONS_NONE, "%s",
                                              reason.empty () ? _("Save to the cloud?")
                                              : _("The file couldn't be saved to the cloud."));
        gtk_message_dialog_format_secondary_text
            (GTK_MESSAGE_DIALOG (dialog), "%s%s%s",
             _("Your changes are saved on this computer, but not in the cloud, so your other "
               "computers can't get them yet."),
             reason.empty () ? "" : "\n\n", reason.c_str ());
        gtk_dialog_add_button (GTK_DIALOG (dialog), _("Continue _Without Saving to the Cloud"),
                               GTK_RESPONSE_CLOSE);
        if (can_cancel)
            gtk_dialog_add_button (GTK_DIALOG (dialog), _("_Cancel"), GTK_RESPONSE_CANCEL);
        gtk_dialog_add_button (GTK_DIALOG (dialog),
                               reason.empty () ? _("_Save to the Cloud") : _("_Try Again"),
                               GTK_RESPONSE_YES);
        gtk_dialog_set_default_response (GTK_DIALOG (dialog), GTK_RESPONSE_YES);
        auto response = gtk_dialog_run (GTK_DIALOG (dialog));
        gtk_widget_destroy (dialog);

        if (response == GTK_RESPONSE_CLOSE || (response != GTK_RESPONSE_YES && !can_cancel))
            return TRUE;
        if (response != GTK_RESPONSE_YES)
        {
            uploader_changed ();
            return FALSE;
        }
        sign_in_if_needed (parent);
        if (s_uploader)
            s_uploader->upload_now (now ());
    }
    if (s_uploader)
        uploader_changed ();
    return TRUE;
}

/* Opening a file from the cloud. */

/* Columns of the list of files. */
enum { COL_NAME, COL_SAVED, COL_SIZE, N_COLS };

/* Ask which of the store's files to open. */
static std::optional<std::string>
choose_cloud_file (GtkWindow *parent, const std::vector<StoredFile>& files)
{
    auto dialog = gtk_dialog_new_with_buttons (_("Open from Cloud"), parent,
                                               static_cast<GtkDialogFlags> (GTK_DIALOG_MODAL |
                                                                            GTK_DIALOG_DESTROY_WITH_PARENT),
                                               _("_Cancel"), GTK_RESPONSE_CANCEL,
                                               _("_Open"), GTK_RESPONSE_OK, nullptr);
    gtk_widget_set_name (dialog, "gnc-id-cloud-file-chooser");
    gtk_dialog_set_default_response (GTK_DIALOG (dialog), GTK_RESPONSE_OK);
    gtk_window_set_default_size (GTK_WINDOW (dialog), 560, 360);

    auto box = gtk_dialog_get_content_area (GTK_DIALOG (dialog));
    gtk_box_set_spacing (GTK_BOX (box), 6);
    gtk_container_set_border_width (GTK_CONTAINER (box), 6);
    auto label = gtk_label_new (_("Choose a file to open. Next you choose a folder on this computer to "
                                  "keep it in, and from then on GnuCash keeps it in step with the cloud."));
    gtk_label_set_line_wrap (GTK_LABEL (label), TRUE);
    gtk_label_set_xalign (GTK_LABEL (label), 0);
    gtk_box_pack_start (GTK_BOX (box), label, FALSE, FALSE, 0);

    auto list = gtk_list_store_new (N_COLS, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    for (const auto& file : files)
    {
        std::unique_ptr<char, decltype (&g_free)> size {g_format_size (file.size), g_free};
        GtkTreeIter iter;
        gtk_list_store_append (list, &iter);
        gtk_list_store_set (list, &iter, COL_NAME, file.name.c_str (),
                            COL_SAVED, file.modified ? time_text (file.modified).c_str () : "",
                            COL_SIZE, size.get (), -1);
    }
    auto view = gtk_tree_view_new_with_model (GTK_TREE_MODEL (list));
    g_object_unref (list);
    gtk_widget_set_name (view, "cloud_files");
    for (auto [title, column] : {std::pair {_("File"), COL_NAME}, std::pair {_("Saved"), COL_SAVED},
                                 std::pair {_("Size"), COL_SIZE}})
    {
        auto renderer = gtk_cell_renderer_text_new ();
        auto col = gtk_tree_view_column_new_with_attributes (title, renderer, "text", column, nullptr);
        gtk_tree_view_column_set_expand (col, column == COL_NAME);
        gtk_tree_view_append_column (GTK_TREE_VIEW (view), col);
    }
    g_signal_connect (view, "row-activated",
                      G_CALLBACK (+[] (GtkTreeView*, GtkTreePath*, GtkTreeViewColumn*, GtkDialog *dialog)
                      {
                          gtk_dialog_response (dialog, GTK_RESPONSE_OK);
                      }), dialog);
    GtkTreeIter first;
    auto selection = gtk_tree_view_get_selection (GTK_TREE_VIEW (view));
    if (gtk_tree_model_get_iter_first (GTK_TREE_MODEL (list), &first))
        gtk_tree_selection_select_iter (selection, &first);

    auto scrolled = gtk_scrolled_window_new (nullptr, nullptr);
    gtk_scrolled_window_set_shadow_type (GTK_SCROLLED_WINDOW (scrolled), GTK_SHADOW_IN);
    gtk_container_add (GTK_CONTAINER (scrolled), view);
    gtk_box_pack_start (GTK_BOX (box), scrolled, TRUE, TRUE, 0);
    gtk_widget_show_all (box);

    std::optional<std::string> result;
    GtkTreeModel *model;
    GtkTreeIter iter;
    if (gtk_dialog_run (GTK_DIALOG (dialog)) == GTK_RESPONSE_OK &&
        gtk_tree_selection_get_selected (selection, &model, &iter))
    {
        char *name = nullptr;
        gtk_tree_model_get (model, &iter, COL_NAME, &name, -1);
        result = name;
        g_free (name);
    }
    gtk_widget_destroy (dialog);
    return result;
}

/* Ask which folder on this computer to keep the file in. */
static std::optional<std::string>
choose_folder (GtkWindow *parent, const std::string& name)
{
    std::unique_ptr<char, decltype (&g_free)>
        title {g_strdup_printf (_("Choose a Folder to Keep %s In"), name.c_str ()), g_free};
    auto dialog = gtk_file_chooser_dialog_new (title.get (), parent, GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER,
                                               _("_Cancel"), GTK_RESPONSE_CANCEL,
                                               _("_Select"), GTK_RESPONSE_ACCEPT, nullptr);
    std::unique_ptr<char, decltype (&g_free)>
        folder {gnc_get_default_directory (GNC_PREFS_GROUP_OPEN_SAVE), g_free};
    if (folder && *folder)
        gtk_file_chooser_set_current_folder (GTK_FILE_CHOOSER (dialog), folder.get ());
    std::optional<std::string> result;
    if (gtk_dialog_run (GTK_DIALOG (dialog)) == GTK_RESPONSE_ACCEPT)
    {
        std::unique_ptr<char, decltype (&g_free)>
            chosen {gtk_file_chooser_get_filename (GTK_FILE_CHOOSER (dialog)), g_free};
        if (chosen)
            result = chosen.get ();
    }
    gtk_widget_destroy (dialog);
    return result;
}

void
gnc_file_cloud_open_from_cloud (GtkWindow *parent)
{
    std::shared_ptr<Store> store;
    try
    {
        store = make_store ();
    }
    catch (const StoreError& error)
    {
        gnc_error_dialog (parent, "%s", error.what ());
        return;
    }
    if (!store)
    {
        gnc_info_dialog (parent, "%s", _("Cloud saving is off. To open files from the cloud, turn it on "
                                         "in Preferences, on the Cloud page."));
        return;
    }

    sign_in_if_needed (parent);
    std::vector<StoredFile> files;
    try
    {
        files = run_waiting (parent, _("Getting the list of files from the cloud…"),
                             [store] { return store->list (); });
    }
    catch (const std::exception& error)
    {
        gnc_warning_dialog (parent, "%s\n\n%s", _("GnuCash couldn't get the list of files from the cloud."),
                            error.what ());
        return;
    }
    if (files.empty ())
    {
        gnc_info_dialog (parent, "%s", _("There are no files in the cloud yet. A file goes there when you "
                                         "save it with cloud saving on."));
        return;
    }

    auto name = choose_cloud_file (parent, files);
    if (!name)
        return;
    if (auto folder = choose_folder (parent, *name))
        gnc_file_cloud_open_in_folder (parent, name->c_str (), folder->c_str ());
}

gboolean
gnc_file_cloud_open_in_folder (GtkWindow *parent, const char *name, const char *folder)
{
    /* The name comes from the store, so it mustn't lead out of the folder. */
    auto file_name = from_utf8 (name);
    if (!*name || file_name != file_name.filename () || file_name == "." || file_name == ".." ||
        std::string_view {name}.find_first_of ("/\\:") != std::string_view::npos)
    {
        gnc_error_dialog (parent, _("GnuCash can't keep a file named %s on this computer."), name);
        return FALSE;
    }
    auto path = to_utf8 (from_utf8 (folder) / file_name);
    /* Opening it as usual gets the version in the cloud: if this computer doesn't have the file, or has
     * an older one. An older one goes into a history folder. */
    return gnc_file_open_file (parent, path.c_str (), FALSE);
}

/* The Cloud page of Preferences. */

/* The widget with this name in the page, which keeps the names given in the glade file. */
static GtkWidget *
find_named (GtkWidget *widget, const char *name)
{
    if (GTK_IS_BUILDABLE (widget) && g_strcmp0 (gtk_buildable_get_name (GTK_BUILDABLE (widget)), name) == 0)
        return widget;
    if (!GTK_IS_CONTAINER (widget))
        return nullptr;
    std::unique_ptr<GList, decltype (&g_list_free)>
        children {gtk_container_get_children (GTK_CONTAINER (widget)), g_list_free};
    for (auto node = children.get (); node; node = node->next)
        if (auto found = find_named (GTK_WIDGET (node->data), name))
            return found;
    return nullptr;
}

static GtkLabel *
page_label (GtkWidget *page, const char *name)
{
    return GTK_LABEL (find_named (page, name));
}

/* An entry's text on the page. It can be ahead of the setting, which is updated after each change. */
static std::string
page_text (GtkWidget *page, const char *name)
{
    std::unique_ptr<char, decltype (&g_free)> text {
        g_strdup (gtk_entry_get_text (GTK_ENTRY (find_named (page, name)))), g_free};
    return g_strstrip (text.get ());
}

static std::string
page_key_id (GtkWidget *page)
{
    return page_text (page, "pref/general.cloud/s3-access-key-id");
}

static std::string
page_client_id (GtkWidget *page)
{
    return page_text (page, "pref/general.cloud/google-client-id");
}

static std::shared_ptr<GoogleAuth>
page_google_auth (GtkWidget *page)
{
    return google_auth (page_client_id (page), page_text (page, "pref/general.cloud/aws-role-arn"),
                        page_text (page, "pref/general.cloud/s3-region"));
}

/* Say whether there is a secret for the access key on the page. */
static void
show_secret_status (GtkWidget *page)
{
    auto status = page_label (page, "cloud_secret_status");
    auto key_id = page_key_id (page);
    if (key_id.empty ())
    {
        gtk_label_set_text (status, _("Enter the access key ID, then its secret."));
        return;
    }
    try
    {
        gtk_label_set_text (status, secrets::find (secret_name (key_id))
                            ? _("The secret for this access key is saved on this computer.")
                            : _("No secret is saved on this computer for this access key."));
    }
    catch (const SecretsError& error)
    {
        gtk_label_set_text (status, error.what ());
    }
}

static void
save_secret_cb (GtkButton*, GtkWidget *page)
{
    auto entry = GTK_ENTRY (find_named (page, "cloud_secret"));
    std::string secret = gtk_entry_get_text (entry);
    auto key_id = page_key_id (page);
    if (key_id.empty () || secret.empty ())
    {
        gtk_label_set_text (page_label (page, "cloud_secret_status"),
                            _("Enter the access key ID and its secret first."));
        return;
    }
    try
    {
        secrets::store (secret_name (key_id), secret);
        gtk_entry_set_text (entry, "");
        show_secret_status (page);
    }
    catch (const SecretsError& error)
    {
        gtk_label_set_text (page_label (page, "cloud_secret_status"), error.what ());
    }
}

/* Say whether there is a client secret, and who is signed in with Google. */
static void
show_google_status (GtkWidget *page)
{
    auto secret_status = page_label (page, "cloud_google_secret_status");
    auto status = page_label (page, "cloud_google_status");
    auto client_id = page_client_id (page);
    if (client_id.empty ())
    {
        gtk_label_set_text (secret_status, _("Enter the Google client ID, then its secret."));
        gtk_label_set_text (status, "");
        return;
    }
    try
    {
        gtk_label_set_text (secret_status, secrets::find (google_secret_name (client_id))
                            ? _("The client secret is saved on this computer.")
                            : _("No client secret is saved on this computer for this client ID."));
        /* Only to read the saved sign-in, which needs nothing else. */
        GoogleAuth saved {{{client_id, {}}, {}, {}}, SavedSignIn::in_credential_storage (client_id)};
        if (auto account = saved.account ())
        {
            std::unique_ptr<char, decltype (&g_free)>
                text {g_strdup_printf (_("Signed in with Google on this computer as %s (Google account "
                                         "ID %s)."), account->email.c_str (), account->id.c_str ()),
                      g_free};
            gtk_label_set_text (status, text.get ());
        }
        else
            gtk_label_set_text (status, _("Not signed in with Google on this computer."));
    }
    catch (const std::exception& error)
    {
        gtk_label_set_text (status, error.what ());
    }
}

static void
save_google_secret_cb (GtkButton*, GtkWidget *page)
{
    auto entry = GTK_ENTRY (find_named (page, "cloud_google_secret"));
    std::string secret = gtk_entry_get_text (entry);
    auto client_id = page_client_id (page);
    if (client_id.empty () || secret.empty ())
    {
        gtk_label_set_text (page_label (page, "cloud_google_secret_status"),
                            _("Enter the client ID and its secret first."));
        return;
    }
    try
    {
        secrets::store (google_secret_name (client_id), secret);
        gtk_entry_set_text (entry, "");
        show_google_status (page);
    }
    catch (const SecretsError& error)
    {
        gtk_label_set_text (page_label (page, "cloud_google_secret_status"), error.what ());
    }
}

static void
google_sign_in_cb (GtkButton*, GtkWidget *page)
{
    auto window = GTK_WINDOW (gtk_widget_get_toplevel (page));
    std::string reason;
    try
    {
        auto auth = page_google_auth (page);
        if (browser_sign_in (window, *auth, reason))
            /* Find out now whether AWS lets this account in. */
            run_waiting (window, _("Signing in…"), [auth] { auth->credentials (); });
    }
    catch (const StoreError& error)
    {
        reason = error.what ();
    }
    show_google_status (page);
    if (!reason.empty ())
    {
        auto status = page_label (page, "cloud_google_status");
        auto text = std::string {gtk_label_get_text (status)} + "\n" + reason;
        gtk_label_set_text (status, text.c_str ());
    }
}

static void
google_sign_out_cb (GtkButton*, GtkWidget *page)
{
    auto client_id = page_client_id (page);
    try
    {
        page_google_auth (page)->sign_out ();
    }
    catch (const StoreError&)
    {
        /* Without the whole setup, Google can't be told, but the sign-in can still be forgotten. */
        try
        {
            if (!client_id.empty ())
                SavedSignIn::in_credential_storage (client_id).remove ();
        }
        catch (const StoreError& error)
        {
            PWARN ("Cannot forget the sign-in: %s", error.what ());
        }
    }
    show_google_status (page);
}

/* Only the chosen way of signing in can be changed. */
static void
show_sign_in_choice (GtkWidget *page)
{
    auto google = gtk_toggle_button_get_active
        (GTK_TOGGLE_BUTTON (find_named (page, "pref/general.cloud/sign-in=google")));
    for (auto name : {"pref/general.cloud/s3-access-key-id", "cloud_secret", "cloud_save_secret"})
        gtk_widget_set_sensitive (find_named (page, name), !google);
    for (auto name : {"pref/general.cloud/google-client-id", "cloud_google_secret",
                      "cloud_save_google_secret", "pref/general.cloud/aws-role-arn",
                      "cloud_google_sign_in", "cloud_google_sign_out"})
        gtk_widget_set_sensitive (find_named (page, name), google);
}

static void
test_connection_cb (GtkButton*, GtkWidget *page)
{
    auto result = page_label (page, "cloud_test_result");
    std::string text;
    try
    {
        sign_in_if_needed (GTK_WINDOW (gtk_widget_get_toplevel (page)), true);
        auto store = make_s3_store ();
        /* Any name will do: what matters is whether the bucket answers. */
        run_waiting (GTK_WINDOW (gtk_widget_get_toplevel (page)), _("Checking the connection…"),
                     [store] { return store->current ("gnucash-connection-test"); });
        text = _("GnuCash can reach the bucket with these settings.");
    }
    catch (const std::exception& error)
    {
        text = std::string {_("GnuCash can't use the bucket with these settings.")} + "\n" + error.what ();
    }
    gtk_label_set_text (result, text.c_str ());
}

void
gnc_file_cloud_prefs_realize_cb (GtkWidget *page, gpointer)
{
    g_signal_connect (find_named (page, "cloud_save_secret"), "clicked", G_CALLBACK (save_secret_cb), page);
    g_signal_connect (find_named (page, "cloud_secret"), "activate",
                      G_CALLBACK (+[] (GtkEntry*, GtkWidget *page) { save_secret_cb (nullptr, page); }),
                      page);
    g_signal_connect (find_named (page, "cloud_test"), "clicked", G_CALLBACK (test_connection_cb), page);
    g_signal_connect_swapped (find_named (page, "pref/general.cloud/s3-access-key-id"), "changed",
                              G_CALLBACK (show_secret_status), page);
    show_secret_status (page);

    g_signal_connect (find_named (page, "cloud_save_google_secret"), "clicked",
                      G_CALLBACK (save_google_secret_cb), page);
    g_signal_connect (find_named (page, "cloud_google_secret"), "activate",
                      G_CALLBACK (+[] (GtkEntry*, GtkWidget *page) { save_google_secret_cb (nullptr, page); }),
                      page);
    g_signal_connect (find_named (page, "cloud_google_sign_in"), "clicked", G_CALLBACK (google_sign_in_cb), page);
    g_signal_connect (find_named (page, "cloud_google_sign_out"), "clicked", G_CALLBACK (google_sign_out_cb), page);
    g_signal_connect_swapped (find_named (page, "pref/general.cloud/google-client-id"), "changed",
                              G_CALLBACK (show_google_status), page);
    g_signal_connect_swapped (find_named (page, "pref/general.cloud/sign-in=google"), "toggled",
                              G_CALLBACK (show_sign_in_choice), page);
    show_google_status (page);
    show_sign_in_choice (page);
}
