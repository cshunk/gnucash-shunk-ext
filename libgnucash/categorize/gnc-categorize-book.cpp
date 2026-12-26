/********************************************************************\
 * gnc-categorize-book.cpp -- What the categorizers need from a     *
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

#include "gnc-categorize-book.hpp"

#include <array>
#include <cstring>
#include <memory>
#include <string_view>

#include <fstream>
#include <iterator>

#include <glib/gi18n.h>
#include <gnc-filepath-utils.h>
#include <qofinstance-p.h>

#include "gnc-categorize-messages.hpp"
#include "gnc-categorize-rules.hpp"
#include "gnc-categorize-sync.hpp"

namespace gnc::categorize
{

namespace
{

using Text = std::unique_ptr<char, decltype (&g_free)>;

std::string
trimmed (std::string_view text)
{
    auto first = text.find_first_not_of (" \t\r\n");
    if (first == std::string_view::npos)
        return {};
    auto last = text.find_last_not_of (" \t\r\n");
    return std::string {text.substr (first, last - first + 1)};
}

bool
bank_like (const Account* account)
{
    switch (xaccAccountGetType (account))
    {
    case ACCT_TYPE_BANK:
    case ACCT_TYPE_CASH:
    case ACCT_TYPE_CREDIT:
    case ACCT_TYPE_ASSET:
    case ACCT_TYPE_LIABILITY:
    case ACCT_TYPE_CREDITLINE:
        return true;
    default:
        return false;
    }
}

bool
income_or_expense (const Account* account)
{
    auto type = xaccAccountGetType (account);
    return type == ACCT_TYPE_INCOME || type == ACCT_TYPE_EXPENSE;
}

/** The accounts GnuCash makes for unbalanced or orphaned splits: "Imbalance-USD", "Orphan-USD", at
 *  the top level, with the first word translated. */
bool
placeholder_category (const Account* account)
{
    auto parent = gnc_account_get_parent (account);
    if (!parent || !gnc_account_is_root (parent))
        return false;
    std::string_view name {xaccAccountGetName (account)};
    for (const char* word : std::array<const char*, 4> {"Imbalance", "Orphan", _("Imbalance"), _("Orphan")})
        if (name.starts_with (std::string {word} + "-"))
            return true;
    return false;
}

std::string
full_name (const Account* account)
{
    Text name {gnc_account_get_full_name (account), g_free};
    return name ? name.get () : "";
}

} // namespace

std::string
ofx_memo (const char* notes)
{
    if (!notes)
        return {};
    std::string_view text {notes};
    constexpr std::string_view marker {"|Memo:"};
    auto start = text.find (marker);
    if (start == std::string_view::npos)
        return {};
    start += marker.size ();

    // What GnuCash's OFX import writes after the memo (gnc-ofx-import.cpp).
    constexpr std::array next {"|Date funds available:", "|Server trans ID (conf. number):",
                               "|Standard Industrial Code:", "|Payee ID:", "|This corrects transaction #"};
    auto end = text.size ();
    for (auto field : next)
        end = std::min (end, text.find (field, start));
    return trimmed (text.substr (start, end - start));
}

Entry
entry_of (const Split* bank_split)
{
    auto trans = xaccSplitGetParent (bank_split);
    Entry entry {trimmed (xaccTransGetDescription (trans) ? xaccTransGetDescription (trans) : "")};
    entry.memo = ofx_memo (xaccTransGetNotes (trans));
    if (entry.memo.empty ())
    {
        auto memo = trimmed (xaccSplitGetMemo (bank_split) ? xaccSplitGetMemo (bank_split) : "");
        if (memo != entry.description)
            entry.memo = memo;
    }
    return entry;
}

std::vector<std::string>
account_names (QofBook* book)
{
    std::vector<std::string> names;
    auto descendants = gnc_account_get_descendants (gnc_book_get_root_account (book));
    for (auto node = descendants; node; node = g_list_next (node))
        names.push_back (full_name (static_cast<Account*> (node->data)));
    g_list_free (descendants);
    return names;
}

std::string
account_separator ()
{
    return gnc_get_account_separator_string ();
}

std::optional<BankView>
bank_view (Transaction* trans, const Account* importing_into)
{
    if (xaccTransCountSplits (trans) != 2 || xaccTransGetVoidStatus (trans))
        return std::nullopt;
    auto first = xaccTransGetSplit (trans, 0), second = xaccTransGetSplit (trans, 1);
    auto a = xaccSplitGetAccount (first), b = xaccSplitGetAccount (second);
    if (!a || !b || a == b)
        return std::nullopt;

    BankView view;
    if (bank_like (a) && income_or_expense (b))
        view = {first, b};
    else if (bank_like (b) && income_or_expense (a))
        view = {second, a};
    else if (bank_like (a) && bank_like (b) && importing_into && (a == importing_into || b == importing_into))
        view = a == importing_into ? BankView {first, b} : BankView {second, a};
    else
        return std::nullopt;

    if (placeholder_category (view.category))
        return std::nullopt;
    return view;
}

std::vector<PastTransaction>
past_transactions (QofBook* book, const Account* importing_into, time64 before)
{
    struct Data
    {
        const Account* importing_into;
        time64 before;
        std::vector<PastTransaction> result;
    } data {importing_into, before, {}};

    qof_collection_foreach (qof_book_get_collection (book, GNC_ID_TRANS), [] (QofInstance* instance, gpointer p) {
        auto& data = *static_cast<Data*> (p);
        auto trans = GNC_TRANSACTION (instance);
        if (xaccTransGetDate (trans) >= data.before)
            return;
        if (auto view = bank_view (trans, data.importing_into))
            data.result.push_back ({entry_of (view->bank_split), full_name (view->category)});
    }, &data);
    return data.result;
}

namespace
{

std::filesystem::path
book_file (QofBook* book, const char* extension)
{
    Text id {guid_to_string (qof_instance_get_guid (QOF_INSTANCE (book))), g_free};
    std::string folder {gnc_userdata_dir ()};
    return std::filesystem::path {std::u8string {folder.begin (), folder.end ()}} / "categorize"
        / (std::string {id.get ()} + extension);
}

const Path settings_path {"gnucash-shunk-ext", "categorizer-settings"};

std::optional<std::string>
read_text (const std::filesystem::path& file)
{
    std::error_code error;
    if (file.empty () || !std::filesystem::is_regular_file (file, error))
        return std::nullopt;
    std::ifstream in {file, std::ios::binary};
    if (!in)
        return std::nullopt;
    return std::string {std::istreambuf_iterator<char> {in}, {}};
}

/** Writes beside the file, then replaces it, so that a crash never leaves half a file. */
bool
write_text (const std::filesystem::path& file, const std::string& text)
{
    std::error_code error;
    if (file.has_parent_path ())
        std::filesystem::create_directories (file.parent_path (), error);
    auto temporary = file;
    temporary += ".new";
    {
        std::ofstream out {temporary, std::ios::binary | std::ios::trunc};
        out << text;
        if (!out.flush ())
            return false;
    }
    std::filesystem::rename (temporary, file, error);
    return !error;
}

std::string
shown (const std::filesystem::path& file)
{
    auto text = file.u8string ();
    return {text.begin (), text.end ()};
}

} // namespace

std::filesystem::path
remembered_file (QofBook* book)
{
    return book_file (book, ".json");
}

std::optional<std::string>
book_settings (QofBook* book)
{
    auto value = qof_instance_get_path_kvp<const char*> (QOF_INSTANCE (book), settings_path);
    if (!value || !*value)
        return std::nullopt;
    return std::string {*value};
}

void
set_book_settings (QofBook* book, const std::string& settings)
{
    qof_book_begin_edit (book);
    // The slot takes ownership of the string.
    qof_instance_set_path_kvp<const char*> (QOF_INSTANCE (book), g_strdup (settings.c_str ()), settings_path);
    qof_instance_set_dirty (QOF_INSTANCE (book));
    qof_book_commit_edit (book);
}

SyncResult
sync_settings (QofBook* book, const std::filesystem::path& file)
{
    SyncResult result;
    auto state_file = book_file (book, ".sync");
    auto last = read_text (state_file);
    auto plan = plan_sync (read_text (file), book_settings (book), last, !file.empty ());
    result.settings = plan.settings;
    if (!plan.settings)
        return result;

    auto writable = !qof_book_is_readonly (book);
    if (plan.write_book && !writable)
        plan.write_book = false, plan.keep_book_copy.reset ();
    if (plan.keep_book_copy)
    {
        auto copy = file;
        copy += ".from-book.json";
        if (!write_text (copy, *plan.keep_book_copy))
        {
            result.message = message (_("The categorizer settings changed both in “%s” and in the book, and "
                                        "the book's version couldn't be saved beside the file, so nothing was changed."),
                                      shown (file).c_str ());
            result.warning = true;
            result.settings = book_settings (book);
            return result;
        }
        result.message = message (_("The categorizer settings changed both in “%s” and in the book. The file's "
                                    "version is now used and kept in the book; the book's version was saved in “%s”."),
                                  shown (file).c_str (), shown (copy).c_str ());
        result.warning = true;
    }
    if (plan.write_book)
    {
        set_book_settings (book, *plan.settings);
        if (result.message.empty ())
            result.message = message (_("The categorizer settings from “%s” were put into the book, "
                                        "to be saved with it."), shown (file).c_str ());
    }
    if (plan.write_file)
    {
        if (write_text (file, *plan.settings))
            result.message = message (_("The categorizer settings file “%s” was updated from the book."),
                                      shown (file).c_str ());
        else
        {
            result.message = message (_("The categorizer settings file “%s” couldn't be written."),
                                      shown (file).c_str ());
            result.warning = true;
        }
    }
    if (plan.write_book || plan.write_file || !last || *last != plan.checksum)
        write_text (state_file, plan.checksum);
    return result;
}

AddRuleResult
add_business_rule (QofBook* book, const std::filesystem::path& file, const std::string& name,
                   const std::string& account, bool for_items)
{
    AddRuleResult result;
    auto synced = sync_settings (book, file);
    RuleChange change;
    try
    {
        AccountNames accounts {account_names (book), account_separator ()};
        change = add_rule_words (synced.settings.value_or (std::string {}),
                                 for_items ? RuleKind::item : RuleKind::business, name, account, accounts);
    }
    catch (const std::invalid_argument& error)
    {
        result.message = error.what ();
        result.failed = true;
        return result;
    }

    std::string changes;
    for (auto& other : change.moved_from)
        changes += message (_("“%s” no longer means “%s”. "), name.c_str (), other.c_str ());
    if (change.already && change.moved_from.empty ())
    {
        result.settings = change.json;
        result.message = message (_("“%s” already means “%s”."), name.c_str (), account.c_str ());
        return result;
    }
    if (!file.empty ())
    {
        if (!write_text (file, change.json))
        {
            result.message = message (_("The categorizer settings file “%s” couldn't be written, so the rule "
                                        "wasn't added."), shown (file).c_str ());
            result.failed = true;
            return result;
        }
        // The file changed and the book didn't, so the book's copy follows the file.
        sync_settings (book, file);
    }
    else if (qof_book_is_readonly (book))
    {
        result.message = _("The book is read-only and there is no categorizer settings file, so the rule "
                           "wasn't added.");
        result.failed = true;
        return result;
    }
    else
        set_book_settings (book, change.json);
    result.settings = change.json;
    result.message = changes;
    return result;
}

SaveResult
save_settings (QofBook* book, const std::filesystem::path& file, const std::string& loaded, const std::string& json)
{
    SaveResult result;
    auto synced = sync_settings (book, file);
    if (synced.settings.value_or (std::string {}) != loaded)
    {
        result.message = _("The categorizer settings were changed somewhere else after this window was opened, so "
                           "your changes weren't saved. Close the window and open it again to see the new settings.");
        return result;
    }
    if (!file.empty ())
    {
        if (!write_text (file, json))
        {
            result.message = message (_("The categorizer settings file “%s” couldn't be written."), shown (file).c_str ());
            return result;
        }
        sync_settings (book, file);
    }
    else if (qof_book_is_readonly (book))
    {
        result.message = _("The book is read-only and there is no categorizer settings file, so the settings "
                           "couldn't be saved.");
        return result;
    }
    else
        set_book_settings (book, json);
    result.saved = true;
    return result;
}

} // namespace gnc::categorize
