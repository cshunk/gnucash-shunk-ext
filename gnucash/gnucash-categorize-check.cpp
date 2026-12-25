/********************************************************************\
 * gnucash-categorize-check.cpp -- gnucash-cli's check of the local *
 *                                 categorizer.                     *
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

#include "gnucash-categorize-check.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <map>
#include <memory>
#include <vector>

#include <glib/gi18n.h>
#include <gnc-prefs-utils.h>
#include <gnc-session.h>
#include <gnc-ui-util.h>
#include <qof.h>

#include "gnc-categorize-book.hpp"
#include "gnc-categorize-settings.hpp"
#include "gnc-local-categorizer.hpp"

namespace cat = gnc::categorize;
namespace fs = std::filesystem;
using Clock = std::chrono::steady_clock;

namespace
{

/** gnucash-cli takes "C:\..." for an address with the scheme "C", so a local file is given as
 *  file:///C:/... instead. */
std::string
address (const std::string& file)
{
    std::error_code error;
    fs::path path {std::u8string {file.begin (), file.end ()}};
    if (file.find ("://") != std::string::npos || !fs::exists (path, error))
        return file;
    auto absolute = fs::absolute (path, error).generic_u8string ();
    std::string text {absolute.begin (), absolute.end ()};
    return text.starts_with ("/") ? "file://" + text : "file:///" + text;
}

struct Counts
{
    std::size_t used_right = 0, used_wrong = 0, hint_right = 0, hint_wrong = 0, none = 0;

    std::size_t total () const { return used_right + used_wrong + hint_right + hint_wrong + none; }
};

struct Case
{
    time64 date;
    Split* bank_split;
    Account* category;
    bool imported;
};

std::string
percent (std::size_t part, std::size_t whole)
{
    char text[32];
    std::snprintf (text, sizeof text, "%5zu %5.1f%%", part, whole ? 100.0 * part / whole : 0.0);
    return text;
}

std::string
date_text (time64 date)
{
    std::unique_ptr<char, decltype (&g_free)> text {qof_print_date (date), g_free};
    return text.get ();
}

} // namespace

namespace
{

/** The latest posted date, not counting transactions dated after now. */
time64
latest_date (QofBook* book, time64 now)
{
    std::pair<time64, time64> data {0, now};
    qof_collection_foreach (qof_book_get_collection (book, GNC_ID_TRANS), [] (QofInstance* instance, gpointer p) {
        auto& [latest, now] = *static_cast<std::pair<time64, time64>*> (p);
        auto date = xaccTransGetDate (GNC_TRANSACTION (instance));
        if (date <= now)
            latest = std::max (latest, date);
    }, &data);
    return data.first;
}

/** Each transaction from cutoff to now, from each bank-like side that could have imported it, oldest
 *  first. */
std::vector<Case>
test_cases (QofBook* book, time64 cutoff, time64 now)
{
    struct Data
    {
        time64 cutoff, now;
        std::vector<Case> cases;
    } data {cutoff, now, {}};
    qof_collection_foreach (qof_book_get_collection (book, GNC_ID_TRANS), [] (QofInstance* instance, gpointer p) {
        auto& data = *static_cast<Data*> (p);
        auto trans = GNC_TRANSACTION (instance);
        auto date = xaccTransGetDate (trans);
        if (date < data.cutoff || date > data.now)
            return;
        auto notes = xaccTransGetNotes (trans);
        bool imported = notes && g_str_has_prefix (notes, "OFX ext. info:");
        for (auto node = xaccTransGetSplitList (trans); node; node = g_list_next (node))
        {
            auto split = static_cast<Split*> (node->data);
            auto view = cat::bank_view (trans, xaccSplitGetAccount (split));
            if (view && view->bank_split == split)
                data.cases.push_back ({date, split, view->category, imported});
        }
    }, &data);
    std::stable_sort (data.cases.begin (), data.cases.end (), [] (auto& a, auto& b) { return a.date < b.date; });
    return data.cases;
}

std::string
full_name (const Account* account)
{
    std::unique_ptr<char, decltype (&g_free)> name {gnc_account_get_full_name (account), g_free};
    return name.get ();
}

} // namespace

int
Gnucash::check_categorizer (const std::string& file, int months, const std::optional<std::string>& settings_file,
                            const std::vector<std::string>& methods, bool details)
{
    cat::LocalOptions options;
    for (auto& method : methods)
    {
        if (!cat::LocalCategorizer::known_method (method))
        {
            std::cerr << _("Unknown method: ") << method << std::endl;
            return 1;
        }
    }
    if (!methods.empty ())
        options.methods = methods;

    gnc_prefs_init ();
    // Account names with the separator from the preferences, as the user sees them and writes them in
    // the settings file. Without this, gnucash-cli uses the engine's default, ".".
    gnc_ui_util_init ();
    qof_event_suspend ();

    auto session = gnc_get_current_session ();
    qof_session_begin (session, address (file).c_str (), SESSION_READ_ONLY);
    if (qof_session_get_error (session) == ERR_BACKEND_NO_ERR)
        qof_session_load (session, nullptr);
    if (qof_session_get_error (session) != ERR_BACKEND_NO_ERR)
    {
        std::cerr << _("The file couldn't be opened: ") << qof_session_get_error_message (session) << std::endl;
        qof_session_destroy (session);
        return 1;
    }
    auto book = qof_session_get_book (session);

    cat::AccountNames accounts {cat::account_names (book), cat::account_separator ()};
    cat::Settings settings;
    std::cout << _("Settings file: ");
    if (settings_file)
    {
        auto loaded = cat::load_settings (fs::path {std::u8string {settings_file->begin (), settings_file->end ()}},
                                          accounts);
        std::cout << *settings_file << "\n";
        for (auto& problem : loaded.problems)
            std::cout << "  " << problem << "\n";
        settings = std::move (loaded.settings);
    }
    else if (auto copy = cat::book_settings (book))
    {
        auto loaded = cat::read_settings (*copy, accounts);
        std::cout << _("the copy kept in the book") << "\n";
        for (auto& problem : loaded.problems)
            std::cout << "  " << problem << "\n";
        settings = std::move (loaded.settings);
    }
    else
        std::cout << _("none") << "\n";

    // The test period: the last months up to the latest transaction, not counting future ones.
    auto now = gnc_time (nullptr);
    auto latest = latest_date (book, now);
    auto cutoff = latest - static_cast<time64> (months) * 30 * 24 * 60 * 60;
    auto cases = test_cases (book, cutoff, now);

    // A categorizer for each account imported into, knowing only what was there before the period.
    // Each transaction then counts as accepted, so that later ones learn from it, as in real use.
    struct PerAccount
    {
        cat::RememberedEntries remembered;
        std::unique_ptr<cat::LocalCategorizer> categorizer;
    };
    std::map<const Account*, PerAccount> per_account;
    Clock::duration index_time {}, suggest_time {};
    Counts all, imported;
    std::map<std::string, std::pair<std::size_t, std::size_t>> by_method;
    for (auto& c : cases)
    {
        auto account = xaccSplitGetAccount (c.bank_split);
        auto& slot = per_account[account];
        if (!slot.categorizer)
        {
            auto start = Clock::now ();
            auto account_options = options;
            account_options.importing_into = full_name (account);
            slot.categorizer = std::make_unique<cat::LocalCategorizer> (
                settings, accounts, cat::past_transactions (book, account, cutoff), slot.remembered,
                account_options);
            index_time += Clock::now () - start;
        }

        auto entry = cat::entry_of (c.bank_split);
        auto truth = full_name (c.category);
        auto start = Clock::now ();
        auto answer = slot.categorizer->suggest_one (entry);
        suggest_time += Clock::now () - start;
        slot.categorizer->chosen (entry, truth);

        for (auto counts : {&all, c.imported ? &imported : nullptr})
        {
            if (!counts)
                continue;
            if (!answer)
                ++counts->none;
            else if (answer->certainty >= settings.threshold)
                ++(answer->account == truth ? counts->used_right : counts->used_wrong);
            else
                ++(answer->account == truth ? counts->hint_right : counts->hint_wrong);
        }
        if (answer && answer->certainty >= settings.threshold)
            ++(answer->account == truth ? by_method[answer->method].first : by_method[answer->method].second);
        if (details && !(answer && answer->certainty >= settings.threshold && answer->account == truth))
        {
            std::cout << date_text (c.date) << "  " << full_name (account) << "  \"" << entry.description;
            if (!entry.memo.empty ())
                std::cout << " | " << entry.memo;
            std::cout << "\"  " << _("is") << " " << truth;
            if (answer)
                std::cout << "; " << _("suggested") << " " << answer->account << " (" << answer->method << " "
                          << answer->certainty << ")";
            std::cout << "\n";
        }
    }

    using std::chrono::duration_cast;
    using ms = std::chrono::duration<double, std::milli>;
    std::cout << _("Tested: ") << all.total () << _(" transactions (seen from each bank or card side) from ")
              << date_text (cutoff) << _(" to ") << date_text (latest) << _(", each suggested from older ones only. ")
              << imported.total () << _(" are from OFX or QFX imports.") << "\n\n";

    std::cout << _("Threshold: ") << settings.threshold << _("; methods:");
    for (auto& method : options.methods)
        std::cout << " " << method;
    std::cout << "\n";
    char line[160];
    std::snprintf (line, sizeof line, "%-28s %13s %13s\n", "", _("All"), _("Imported"));
    std::cout << line;
    auto row = [&] (const char* label, std::size_t Counts::*field) {
        std::snprintf (line, sizeof line, "%-28s %13s %13s\n", label, percent (all.*field, all.total ()).c_str (),
                       percent (imported.*field, imported.total ()).c_str ());
        std::cout << line;
    };
    row (_("Used, right"), &Counts::used_right);
    row (_("Used, wrong"), &Counts::used_wrong);
    row (_("Below the threshold, right"), &Counts::hint_right);
    row (_("Below the threshold, wrong"), &Counts::hint_wrong);
    row (_("No answer"), &Counts::none);

    std::cout << "\n" << _("Used, by method (right / wrong):") << "\n";
    for (auto& [method, counts] : by_method)
    {
        std::snprintf (line, sizeof line, "  %-14s %6zu / %zu\n", method.c_str (), counts.first, counts.second);
        std::cout << line;
    }

    std::snprintf (line, sizeof line, _("Time: %.0f ms to index past transactions for %zu accounts; %.3f ms per transaction."),
                   duration_cast<ms> (index_time).count (), per_account.size (),
                   cases.empty () ? 0.0 : duration_cast<ms> (suggest_time).count () / cases.size ());
    std::cout << "\n" << line << "\n"
              << _("The book wasn't changed, and nothing was remembered for later imports.") << std::endl;

    qof_session_destroy (session);
    qof_event_resume ();
    return 0;
}
