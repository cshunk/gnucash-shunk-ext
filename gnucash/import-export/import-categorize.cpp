/********************************************************************\
 * import-categorize.cpp -- Suggesting categories for imported      *
 *                          transactions with the local categorizer.*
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
 *                                                                  *
 * Modified 2026-12-25: suggestions from imported orders.           *
 * Modified 2026-12-26: the window that shows an order; rules on    *
 * the items of imported orders.                                    *
\********************************************************************/

#include <config.h>

#include "import-categorize.hpp"

#include <algorithm>
#include <exception>
#include <string>

#include <glib.h>

#include "gnc-categorize-book.hpp"
#include "gnc-categorize-text.hpp"
#include "gnc-categorize-prefs.h"
#include "gnc-prefs.h"

namespace cat = gnc::categorize;
namespace ord = gnc::orders;

static QofLogModule log_module = GNC_MOD_IMPORT;

#define GNC_PREF_USE_LOCAL_CATEGORIZER "use-local-categorizer"

namespace
{

std::string
full_name (const Account* account)
{
    auto name = gnc_account_get_full_name (account);
    std::string result {name ? name : ""};
    g_free (name);
    return result;
}

std::filesystem::path
settings_file ()
{
    auto text = gnc_prefs_get_string (GNC_PREFS_GROUP_CATEGORIZE, GNC_PREF_CATEGORIZER_SETTINGS);
    std::string utf8 {text ? text : ""};
    g_free (text);
    return std::filesystem::path {std::u8string {utf8.begin (), utf8.end ()}};
}

ImportOrderViewer order_viewer = nullptr;

} // namespace

void
set_import_order_viewer (ImportOrderViewer viewer)
{
    order_viewer = viewer;
}

ImportOrderViewer
import_order_viewer ()
{
    return order_viewer;
}

std::filesystem::path
categorizer_settings_file ()
{
    return settings_file ();
}

cat::Settings
categorizer_settings (QofBook* book)
{
    cat::Settings settings;
    try
    {
        cat::AccountNames accounts {cat::account_names (book), cat::account_separator ()};
        auto synced = cat::sync_settings (book, settings_file ());
        if (synced.settings)
            settings = cat::read_settings (*synced.settings, accounts).settings;
    }
    catch (const std::exception& error)
    {
        PWARN ("The categorizer's settings couldn't be read: %s", error.what ());
    }
    return settings;
}

std::unique_ptr<ImportCategorizer>
ImportCategorizer::create (QofBook* book)
{
    if (!book || !gnc_prefs_get_bool (GNC_PREFS_GROUP_CATEGORIZE, GNC_PREF_USE_LOCAL_CATEGORIZER))
        return nullptr;
    try
    {
        cat::AccountNames accounts {cat::account_names (book), cat::account_separator ()};
        // The settings file and the book's copy were brought into step when the book was opened;
        // this catches a file changed since.
        auto synced = cat::sync_settings (book, settings_file ());
        if (!synced.message.empty ())
            PINFO ("%s", synced.message.c_str ());
        cat::Settings settings;
        if (synced.settings)
        {
            auto loaded = cat::read_settings (*synced.settings, accounts);
            for (auto& problem : loaded.problems)
                PWARN ("Categorizer settings: %s", problem.c_str ());
            settings = std::move (loaded.settings);
        }
        return std::make_unique<ImportCategorizer> (book, std::move (settings));
    }
    catch (const std::exception& error)
    {
        PWARN ("The local categorizer couldn't be started: %s", error.what ());
        return nullptr;
    }
}

ImportCategorizer::ImportCategorizer (QofBook* book, cat::Settings settings)
    : m_book {book},
      m_accounts {cat::account_names (book), cat::account_separator ()},
      m_settings {std::move (settings)},
      m_remembered {cat::remembered_file (book)}
{
}

cat::LocalCategorizer&
ImportCategorizer::for_account (Account* account)
{
    auto& slot = m_by_account[account];
    if (!slot)
    {
        cat::LocalOptions options;
        options.importing_into = full_name (account);
        slot = std::make_unique<cat::LocalCategorizer> (m_settings, m_accounts,
                                                        cat::past_transactions (m_book, account),
                                                        m_remembered, options);
    }
    return *slot;
}

void
ImportCategorizer::match_orders (GSList* infos)
{
    m_order_matches.clear ();
    m_orders.clear ();
    try
    {
        ord::MatchOptions options;
        options.days = m_settings.order_days;
        for (auto& seller : m_settings.sellers)
        {
            std::vector<GNCImportTransInfo*> rows;
            std::vector<ord::Charge> charges;
            for (auto node = infos; node; node = node->next)
            {
                auto info = static_cast<GNCImportTransInfo*> (node->data);
                // Only new transactions: one matched to a transaction already in the book isn't added.
                if (gnc_import_TransInfo_get_action (info) != GNCImport_ADD)
                    continue;
                auto split = gnc_import_TransInfo_get_fsplit (info);
                if (!ord::is_sellers (split, seller.words))
                    continue;
                if (auto charge = ord::charge_of (split))
                    rows.push_back (info), charges.push_back (*charge);
            }
            if (rows.empty ())
                continue;
            auto index = std::make_unique<ord::OrderIndex> (m_book, seller.name);
            if (index->payments ().empty ())
                continue;
            index->set_item_rules (m_settings.order_items);
            auto matches = ord::match_charges (charges, index->payments (), index->cards (), options);
            for (std::size_t i = 0; i < rows.size (); ++i)
                if (matches[i])
                    m_order_matches[rows[i]] = {index.get (), index->payments ()[matches[i]->payment],
                                                charges[i], *matches[i]};
            m_orders.push_back (std::move (index));
        }
    }
    catch (const std::exception& error)
    {
        PWARN ("Matching charges to orders failed: %s", error.what ());
    }
}

bool
ImportCategorizer::suggest_from_order (GNCImportTransInfo* info, Account* account)
{
    auto it = m_order_matches.find (info);
    if (it == m_order_matches.end ())
        return false;
    auto& found = it->second;
    auto suggestion = found.index->suggest (found.payment);
    if (!suggestion || !suggestion->account || suggestion->account == account)
        return false;
    auto certainty = suggestion->certainty;
    // Less sure when the charge is part of a payment, or another payment fitted as well; and a
    // mixed order is doubtful whatever its share.
    if (found.match.shared || found.match.tied)
        certainty *= 0.9;
    if (suggestion->mixed || found.match.tied)
        certainty = std::min (certainty, threshold () - 0.01);
    if (certainty <= 0)
        return false;
    gnc_import_TransInfo_set_suggested_destacc (info, suggestion->account, certainty,
                                                suggestion->reason.c_str ());
    return true;
}

void
ImportCategorizer::suggest (GNCImportTransInfo* info)
{
    if (gnc_import_TransInfo_get_destacc_selected_manually (info) ||
        gnc_import_TransInfo_is_balanced (info))
        return;
    try
    {
        auto split = gnc_import_TransInfo_get_fsplit (info);
        auto account = xaccSplitGetAccount (split);
        // What was bought says more than who sold it.
        if (suggest_from_order (info, account))
            return;
        auto answer = for_account (account).suggest_one (cat::entry_of (split));
        if (!answer)
            return;
        auto dest = gnc_account_lookup_by_full_name (gnc_book_get_root_account (m_book),
                                                     answer->account.c_str ());
        if (!dest || dest == account)
            return;
        auto current = gnc_import_TransInfo_get_destacc (info);
        if (answer->certainty >= threshold () || !current || current == dest)
            gnc_import_TransInfo_set_suggested_destacc (info, dest, answer->certainty,
                                                        answer->reason.c_str ());
    }
    catch (const std::exception& error)
    {
        PWARN ("The local categorizer failed: %s", error.what ());
    }
}

void
ImportCategorizer::accepted (GNCImportTransInfo* info)
{
    if (gnc_import_TransInfo_get_action (info) != GNCImport_ADD)
        return;
    auto dest = gnc_import_TransInfo_get_destacc (info);
    try
    {
        auto split = gnc_import_TransInfo_get_fsplit (info);
        if (auto it = m_order_matches.find (info); it != m_order_matches.end ())
        {
            auto& found = it->second;
            ord::link_charge (xaccSplitGetParent (split), found.charge, found.payment);
            if (dest && found.payment.index >= 0)
                ord::record_account (found.payment.order, dest);
            m_order_matches.erase (it);
        }
        if (dest)
            for_account (xaccSplitGetAccount (split)).chosen (cat::entry_of (split), full_name (dest));
    }
    catch (const std::exception& error)
    {
        PWARN ("The local categorizer couldn't learn from an import: %s", error.what ());
    }
}

void
ImportCategorizer::save ()
{
    try
    {
        m_remembered.save ();
    }
    catch (const std::exception& error)
    {
        PWARN ("The local categorizer's remembered entries couldn't be saved: %s", error.what ());
    }
}

cat::AddRuleResult
ImportCategorizer::add_rule (const std::string& name, Account* account, bool for_items)
{
    auto result = cat::add_business_rule (m_book, settings_file (), name, full_name (account), for_items);
    if (!result.settings)
        return result;
    auto loaded = cat::read_settings (*result.settings, m_accounts);
    for (auto& problem : loaded.problems)
        PWARN ("Categorizer settings: %s", problem.c_str ());
    use_settings (std::move (loaded.settings));
    return result;
}

void
ImportCategorizer::use_settings (cat::Settings settings)
{
    m_settings = std::move (settings);
    // Each account's categorizer holds a copy of the settings, so they are made again when needed.
    m_by_account.clear ();
    for (auto& index : m_orders)
        index->set_item_rules (m_settings.order_items);
}

std::vector<std::string>
ImportCategorizer::order_item_names (GNCImportTransInfo* info) const
{
    auto order = matched_order (info);
    return order ? ord::item_names (order) : std::vector<std::string> {};
}

bool
ImportCategorizer::item_rule_applies (const std::string& words, GNCImportTransInfo* info) const
{
    auto wanted = cat::joined (words);
    if (wanted.empty ())
        return false;
    for (auto& name : order_item_names (info))
        if (cat::has_words (cat::tokens (name), wanted))
            return true;
    return false;
}

void
ImportCategorizer::reload ()
{
    auto synced = cat::sync_settings (m_book, settings_file ());
    cat::Settings settings;
    if (synced.settings)
    {
        auto loaded = cat::read_settings (*synced.settings, m_accounts);
        for (auto& problem : loaded.problems)
            PWARN ("Categorizer settings: %s", problem.c_str ());
        settings = std::move (loaded.settings);
    }
    use_settings (std::move (settings));
}

bool
ImportCategorizer::rule_applies (const std::string& name, GNCImportTransInfo* info)
{
    auto wanted = cat::joined (name);
    if (wanted.empty ())
        return false;
    auto entry = cat::entry_of (gnc_import_TransInfo_get_fsplit (info));
    return cat::has_words (cat::tokens (cat::entry_text (entry)), wanted);
}
