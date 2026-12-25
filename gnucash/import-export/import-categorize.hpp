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
\********************************************************************/

#ifndef IMPORT_CATEGORIZE_HPP
#define IMPORT_CATEGORIZE_HPP

#include <filesystem>
#include <map>
#include <memory>
#include <string>

#include <gtk/gtk.h>

#include "Account.h"
#include "gnc-categorize-book.hpp"
#include "gnc-categorize-settings.hpp"
#include "gnc-local-categorizer.hpp"
#include "import-backend.h"

/** The settings file chosen in Preferences; empty if none, when the book's copy is used. */
std::filesystem::path categorizer_settings_file ();

/** The local categorizer, for one import. It suggests a category for each new transaction, and
 *  learns from the categories the user accepts. */
class ImportCategorizer
{
public:
    /** A categorizer for the book, or nothing if it is turned off in Preferences, or can't be
     *  made. */
    static std::unique_ptr<ImportCategorizer> create (QofBook* book);

    /** Suggests a category for a new transaction that needs one and has none chosen by the user.
     *  An answer that reaches the threshold replaces GnuCash's own guess; a lower one is used only
     *  if GnuCash has no guess, or agrees. */
    void suggest (GNCImportTransInfo* info);

    /** The user accepted the import of this transaction, with its category. */
    void accepted (GNCImportTransInfo* info);

    /** Keeps what was learned, for the next import. */
    void save ();

    /** Adds a business-name rule to the settings (the file and the book's copy) and uses the new
     *  settings from now on. */
    gnc::categorize::AddRuleResult add_rule (const std::string& name, Account* account);

    /** Reads the settings again, after they were edited. */
    void reload ();

    /** Whether a business-name rule with this text would apply to the transaction. */
    static bool rule_applies (const std::string& name, GNCImportTransInfo* info);

    /** At or above this certainty a suggestion is used as it is; below it, it is doubtful. */
    double threshold () const { return m_settings.threshold; }

    ImportCategorizer (QofBook* book, gnc::categorize::Settings settings);

private:
    gnc::categorize::LocalCategorizer& for_account (Account* account);

    QofBook* m_book;
    gnc::categorize::AccountNames m_accounts;
    gnc::categorize::Settings m_settings;
    gnc::categorize::RememberedEntries m_remembered;
    std::map<Account*, std::unique_ptr<gnc::categorize::LocalCategorizer>> m_by_account;
};

#endif
