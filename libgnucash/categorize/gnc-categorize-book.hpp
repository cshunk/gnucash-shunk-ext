/********************************************************************\
 * gnc-categorize-book.hpp -- What the categorizers need from a     *
 *                            GnuCash book.                         *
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

#ifndef GNC_CATEGORIZE_BOOK_HPP
#define GNC_CATEGORIZE_BOOK_HPP

#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include <Account.h>
#include <Split.h>
#include <Transaction.h>
#include <qof.h>

#include "gnc-categorize.hpp"

namespace gnc::categorize
{

/** The memo that GnuCash's OFX and QFX import keeps in a transaction's notes, after "|Memo:". The
 *  rest of the notes, such as the bank's id for the transaction, differs for every transaction, so
 *  it is never used. Empty if there is none. */
std::string ofx_memo (const char* notes);

/** The bank's text for a transaction, as seen from one of its splits: the description, and as memo
 *  the OFX memo from the notes, or else the split's memo if it isn't just the description again. */
Entry entry_of (const Split* bank_split);

/** The full names of all the book's accounts. */
std::vector<std::string> account_names (QofBook* book);

/** The book's account separator, such as ":". */
std::string account_separator ();

/** A transaction seen from the bank side: its bank split, and the category on the other side. */
struct BankView
{
    Split* bank_split = nullptr;
    Account* category = nullptr;
};

/** How a transaction looks from the bank side, for an import into the account importing_into.
 *
 *  Only transactions with exactly two splits, not voided, count. If one side is a bank, cash, card,
 *  asset or liability account and the other an income or expense account, the bank side is the
 *  first. If both are bank-like (a transfer or card payment), it counts only when one side is
 *  importing_into, which is the bank side. Imbalance and Orphan accounts are never a category. */
std::optional<BankView> bank_view (Transaction* trans, const Account* importing_into);

/** The book's past transactions posted before a time, for importing into an account (nullptr for
 *  none, which leaves out transfers between bank-like accounts). */
std::vector<PastTransaction> past_transactions (QofBook* book, const Account* importing_into,
                                                time64 before = std::numeric_limits<time64>::max ());

/** Where the remembered entries for a book are kept: categorize/<book id>.json in GnuCash's user data
 *  folder, on this computer only. */
std::filesystem::path remembered_file (QofBook* book);

/** The book's copy of the local categorizer's settings, if it has one. It is kept in the book's own
 *  data (the slot gnucash-shunk-ext/categorizer-settings), so that it is saved with the book and goes
 *  to the cloud with it. Other GnuCash versions keep it without using it. */
std::optional<std::string> book_settings (QofBook* book);

/** Puts settings into the book, which then needs saving. */
void set_book_settings (QofBook* book, const std::string& settings);

struct SyncResult
{
    /** The settings to use; nothing if there are none. */
    std::optional<std::string> settings;
    /** What was done, for the user, translated; empty if nothing. */
    std::string message;
    /** Whether something went wrong, or both sides had changed. */
    bool warning = false;
};

/** Brings the settings file and the book's copy into step (see plan_sync), and returns the settings
 *  to use. With an empty path, the book's copy is used, and no file is written. A read-only book is
 *  never changed. */
SyncResult sync_settings (QofBook* book, const std::filesystem::path& file);

struct AddRuleResult
{
    /** The settings now in use, if the rule was added (or was already there). */
    std::optional<std::string> settings;
    /** What was done or went wrong, for the user, translated; empty if there is nothing to say. */
    std::string message;
    /** Whether it went wrong. */
    bool failed = false;
};

/** Adds a business-name rule (see add_business) to the settings, which are first brought into step
 *  with sync_settings. The settings file is written if there is a path, and the book's copy follows
 *  it; with an empty path only the book's copy is changed. With for_items, the words are for the
 *  names of imported orders' items instead (see add_rule_words). */
AddRuleResult add_business_rule (QofBook* book, const std::filesystem::path& file, const std::string& name,
                                 const std::string& account, bool for_items = false);

struct SaveResult
{
    bool saved = false;
    /** What went wrong, for the user, translated. */
    std::string message;
};

/** Saves settings edited from the text loaded, which sync_settings gave when editing began: into
 *  the settings file, which the book's copy then follows, or with an empty path into the book's
 *  copy. Refused if the settings have changed since then, so that no one's changes are lost. */
SaveResult save_settings (QofBook* book, const std::filesystem::path& file, const std::string& loaded,
                          const std::string& json);

} // namespace gnc::categorize

#endif
