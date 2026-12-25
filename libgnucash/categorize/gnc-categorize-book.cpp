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

#include <glib/gi18n.h>
#include <gnc-filepath-utils.h>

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

std::filesystem::path
remembered_file (QofBook* book)
{
    Text id {guid_to_string (qof_instance_get_guid (QOF_INSTANCE (book))), g_free};
    std::string folder {gnc_userdata_dir ()};
    return std::filesystem::path {std::u8string {folder.begin (), folder.end ()}} / "categorize"
        / (std::string {id.get ()} + ".json");
}

} // namespace gnc::categorize
