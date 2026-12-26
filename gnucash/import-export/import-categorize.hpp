/********************************************************************\
 * import-categorize.hpp -- Suggesting categories for imported      *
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
 * Modified 2026-12-25: suggestions from imported orders; the web    *
 * search setting.                                                  *
 * Modified 2026-12-26: the order a transaction was matched to;     *
 * rules on the items of imported orders; asking an outside program;*
 * ignoring GnuCash's own guesses.                                  *
\********************************************************************/

#ifndef IMPORT_CATEGORIZE_HPP
#define IMPORT_CATEGORIZE_HPP

#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <gtk/gtk.h>

#include "Account.h"
#include "gnc-categorize-ask.hpp"
#include "gnc-categorize-book.hpp"
#include "gnc-categorize-settings.hpp"
#include "gnc-local-categorizer.hpp"
#include "gnc-order-match.hpp"
#include "import-backend.h"

/** The settings file chosen in Preferences; empty if none, when the book's copy is used. */
std::filesystem::path categorizer_settings_file ();

/** The categorizer's settings for the book, whether or not the categorizer is turned on. */
gnc::categorize::Settings categorizer_settings (QofBook* book);

/** Opens an order in a window. The order window is in a library that the import window doesn't use,
 *  so the Import Orders command registers it here when GnuCash starts. */
using ImportOrderViewer = void (*) (GtkWindow* parent, GncOrder* order);
void set_import_order_viewer (ImportOrderViewer viewer);
ImportOrderViewer import_order_viewer ();

/** The local categorizer, for one import. It suggests a category for each new transaction, and
 *  learns from the categories the user accepts. */
class ImportCategorizer
{
public:
    /** A categorizer for the book, or nothing if it is turned off in Preferences, or can't be
     *  made. */
    static std::unique_ptr<ImportCategorizer> create (QofBook* book);

    /** Matches the new transactions of an import to imported orders, all together, before any is
     *  suggested a category. */
    void match_orders (GSList* infos);

    /** Suggests a category for a new transaction that needs one and has none chosen by the user.
     *  An answer that reaches the threshold replaces GnuCash's own guess; a lower one is used only
     *  if GnuCash has no guess, or agrees. */
    void suggest (GNCImportTransInfo* info);

    /** The user accepted the import of this transaction, with its category. A transaction matched
     *  to an order is linked to it, and its category recorded on the order's items. */
    void accepted (GNCImportTransInfo* info);

    /** Keeps what was learned, for the next import. */
    void save ();

    /** Adds a business-name rule to the settings (the file and the book's copy) and uses the new
     *  settings from now on. With for_items, the words are for the names of orders' items. */
    gnc::categorize::AddRuleResult add_rule (const std::string& name, Account* account, bool for_items = false);

    /** The names of the items of the order the transaction was matched to; none if it wasn't. */
    std::vector<std::string> order_item_names (GNCImportTransInfo* info) const;

    /** Whether an order item rule with these words would apply to an item of the transaction's
     *  order. */
    bool item_rule_applies (const std::string& words, GNCImportTransInfo* info) const;

    /** Reads the settings again, after they were edited. */
    void reload ();

    /** Whether a business-name rule with this text would apply to the transaction. */
    static bool rule_applies (const std::string& name, GNCImportTransInfo* info);

    const gnc::categorize::Settings& settings () const { return m_settings; }

    /** At or above this certainty a suggestion is used as it is; below it, it is doubtful. */
    double threshold () const { return m_settings.threshold; }

    /** The web address that searches for a payee, with "%s" where its words go. */
    const std::string& search_pattern () const { return m_settings.search; }

    /** The order the transaction was matched to in this import, or null. */
    GncOrder* matched_order (GNCImportTransInfo* info) const
    {
        auto it = m_order_matches.find (info);
        return it == m_order_matches.end () ? nullptr : it->second.payment.order;
    }

    ImportCategorizer (QofBook* book, gnc::categorize::Settings settings);

private:
    gnc::categorize::LocalCategorizer& for_account (Account* account);

    /** Uses new settings from now on, for the categorizers and the orders' item rules. */
    void use_settings (gnc::categorize::Settings settings);

    QofBook* m_book;
    gnc::categorize::AccountNames m_accounts;
    gnc::categorize::Settings m_settings;
    gnc::categorize::RememberedEntries m_remembered;
    std::map<Account*, std::unique_ptr<gnc::categorize::LocalCategorizer>> m_by_account;

    struct OrderMatch
    {
        const gnc::orders::OrderIndex* index;
        gnc::orders::OpenPayment payment;
        gnc::orders::Charge charge;
        gnc::orders::ChargeMatch match;
    };
    std::vector<std::unique_ptr<gnc::orders::OrderIndex>> m_orders;
    std::map<GNCImportTransInfo*, OrderMatch> m_order_matches;

    /** The suggestion of the transaction's order, if it was matched to one. */
    bool suggest_from_order (GNCImportTransInfo* info, Account* account);
};

/** Leaves out the account GnuCash's own matching guessed for a new transaction, if Preferences say
 *  to ignore those guesses: one neither chosen by the user nor suggested by a categorizer, on a
 *  transaction that isn't balanced already. Returns whether it was left out. */
bool drop_gnucash_guess (GNCImportTransInfo* info);

/* Asking an outside program for suggestions (see gnc-categorize-ask.hpp). The categorizer may be
 * null, when the local categorizer is turned off; the request then lacks keywords and orders. */

/** The command line chosen in Preferences; empty if none. */
std::string categorizer_program ();

/** Whether a new transaction is worth asking about when no rows are selected: it is added, not
 *  balanced, its category wasn't chosen by the user, and it has no suggestion this sure (an account
 *  GnuCash's own matching chose counts as none). */
bool worth_asking (GNCImportTransInfo* info, double threshold);

/** Whether the program may be asked about a row at all: added, and not chosen by the user. */
bool may_ask (GNCImportTransInfo* info);

/** The request for these rows, numbered from 1 in the order given. */
gnc::categorize::AskRequest ask_request (QofBook* book, const std::vector<GNCImportTransInfo*>& rows,
                                         const ImportCategorizer* categorizer);

/** Uses the program's answers: one that reaches the threshold replaces the row's category; a lower
 *  one is used if the row has none, one GnuCash's own matching chose, or a less sure suggestion. A
 *  category the user chose is never changed. Returns how many rows were changed. */
int use_answers (QofBook* book, const std::vector<GNCImportTransInfo*>& rows,
                 const gnc::categorize::AskAnswers& answers, double threshold);

#endif
