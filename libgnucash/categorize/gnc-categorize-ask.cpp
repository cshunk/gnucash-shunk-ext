/********************************************************************\
 * gnc-categorize-ask.cpp -- Asking an outside program, such as an  *
 *                           AI assistant's command-line tool, to   *
 *                           suggest categories.                    *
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

#include "gnc-categorize-ask.hpp"
#include "gnc-categorize-messages.hpp"
#include "gnc-categorize-text.hpp"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <optional>
#include <set>
#include <sstream>
#include <utility>

#include <boost/json.hpp>
#include <glib/gi18n.h>

namespace json = boost::json;

namespace gnc::categorize
{

namespace
{

const char* const instructions =
    "You are helping to categorize bank and credit card transactions imported into GnuCash, a personal "
    "accounting program. A transaction's category is the account on its other side, such as an expense "
    "account for a purchase, or another of the user's own accounts for a transfer or a card payment.\n"
    "\n"
    "For each row in the data below, choose the account it most likely belongs to, from the accounts "
    "listed. Go by how the similar past transactions given with each row were categorized, the "
    "business the text names, the items of the order when they are given, the guess of GnuCash's own "
    "categorizer when there is one, and the amount. When there is too little to go on, leave the row "
    "out rather than guess.\n"
    "An amount is as seen from the account the row was imported into: negative is money spent or paid "
    "out, positive is money received, a refund or a payment to a card.\n"
    "\n"
    "Answer with only a JSON object, and no other text, of this form:\n"
    "{\"suggestions\": [{\"row\": 1, \"account\": \"Expenses:Groceries\", \"certainty\": 0.8, "
    "\"reason\": \"Same store as earlier grocery purchases\"}]}\n"
    "- \"row\" is the row's number.\n"
    "- \"account\" is one of the account names exactly as listed, and never the account the row was "
    "imported into.\n"
    "- \"certainty\" is from 0 to 1: how likely the account is to be right. Give 0.9 or more only when "
    "nearly sure.\n"
    "- \"reason\" is a few words for the user saying why.\n"
    "\n"
    "Don't use any tools, and don't ask questions: answer from the data alone.\n"
    "\n"
    "The data:\n";

std::string
cleaned (const std::string& text)
{
    return search_words (text);
}

json::array
strings (const std::vector<std::string>& list)
{
    json::array result;
    for (auto& s : list)
        result.emplace_back (s);
    return result;
}

std::vector<std::string>
word_list (const std::string& text)
{
    std::vector<std::string> list;
    std::istringstream in {words (text)};
    for (std::string w; in >> w;)
        list.push_back (w);
    std::sort (list.begin (), list.end ());
    list.erase (std::unique (list.begin (), list.end ()), list.end ());
    return list;
}

/** The JSON object in the text: all of it, else inside a code block, else from its first "{" to
 *  its last "}". */
std::optional<json::object>
find_object (const std::string& text)
{
    auto parse = [](std::string_view part) -> std::optional<json::object> {
        boost::system::error_code error;
        auto value = json::parse (part, error);
        if (error || !value.is_object ())
            return std::nullopt;
        return std::move (value.get_object ());
    };
    if (auto whole = parse (text))
        return whole;
    auto first = text.find ('{'), last = text.rfind ('}');
    if (first == std::string::npos || last == std::string::npos || last < first)
        return std::nullopt;
    return parse (std::string_view {text}.substr (first, last - first + 1));
}

std::optional<double>
number (const json::value& value)
{
    if (value.is_number ())
        return value.to_number<double> ();
    if (value.is_string ())
    {
        std::string text {value.get_string ()};
        char* end = nullptr;
        auto n = g_ascii_strtod (text.c_str (), &end);
        if (end && end != text.c_str ())
            return *end == '%' ? n / 100 : n;
    }
    return std::nullopt;
}

} // namespace

std::string
ask_prompt (const AskRequest& request)
{
    json::array accounts;
    for (auto& account : request.accounts)
    {
        json::object a {{"name", account.name}, {"type", account.type}};
        if (!account.keywords.empty ())
            a["keywords"] = strings (account.keywords);
        accounts.push_back (std::move (a));
    }
    json::array rows;
    for (auto& row : request.rows)
    {
        json::object r {{"row", row.row}, {"date", row.date}, {"amount", row.amount},
                        {"description", cleaned (row.description)}};
        if (auto memo = cleaned (row.memo); !memo.empty ())
            r["memo"] = memo;
        r["imported into"] = row.imported_into;
        if (!row.guess.empty ())
        {
            json::object guess {{"account", row.guess}};
            if (row.guess_certainty >= 0)
            {
                // As text: Boost writes 0.5 as 5e-01.
                char text[16];
                g_ascii_formatd (text, sizeof text, "%.2f", row.guess_certainty);
                guess["certainty"] = text;
            }
            r["GnuCash's guess"] = std::move (guess);
        }
        if (!row.order_items.empty ())
            r["order items"] = strings (row.order_items);
        if (!row.examples.empty ())
        {
            json::array examples;
            for (auto& example : row.examples)
                examples.push_back (json::object {{"text", cleaned (example.text)}, {"account", example.account}});
            r["similar past transactions"] = std::move (examples);
        }
        rows.push_back (std::move (r));
    }
    json::object data {{"accounts", std::move (accounts)}, {"rows", std::move (rows)}};
    return instructions + json::serialize (data) + "\n";
}

std::vector<AskExample>
similar_past (const std::vector<PastTransaction>& past, const Entry& entry, std::size_t most)
{
    auto wanted = word_list (entry_text (entry));
    if (wanted.empty () || most == 0)
        return {};
    struct Scored { std::size_t shared; std::size_t index; };
    std::vector<Scored> scored;
    for (std::size_t i = 0; i < past.size (); ++i)
    {
        auto have = word_list (entry_text (past[i].entry));
        std::vector<std::string> both;
        std::set_intersection (wanted.begin (), wanted.end (), have.begin (), have.end (), std::back_inserter (both));
        if (!both.empty ())
            scored.push_back ({both.size (), i});
    }
    // The most words shared first; the latest of equals first, as the past is oldest first.
    std::stable_sort (scored.begin (), scored.end (), [](auto& a, auto& b) {
        return a.shared != b.shared ? a.shared > b.shared : a.index > b.index;
    });
    std::vector<AskExample> result;
    std::set<std::pair<std::string, std::string>> seen;
    for (auto& s : scored)
    {
        auto text = entry_text (past[s.index].entry);
        if (!seen.emplace (text, past[s.index].account).second)
            continue;
        result.push_back ({text, past[s.index].account});
        if (result.size () == most)
            break;
    }
    return result;
}

AskAnswers
read_answers (const std::string& output, const AccountNames& accounts)
{
    AskAnswers result;
    auto object = find_object (output);
    // Claude Code's --output-format json puts the model's answer, as text, in "result".
    if (object && !object->contains ("suggestions"))
        if (auto inner = object->if_contains ("result"); inner && inner->is_string ())
            object = find_object (std::string {inner->get_string ()});
    if (!object)
    {
        result.problem = _("The program's answer has no JSON object in it.");
        return result;
    }
    auto list = object->if_contains ("suggestions");
    if (!list || !list->is_array ())
    {
        result.problem = _("The program's answer has no list of “suggestions”.");
        return result;
    }
    for (auto& item : list->get_array ())
    {
        if (!item.is_object ())
        {
            ++result.ignored;
            continue;
        }
        auto& s = item.get_object ();
        AskAnswer answer;
        auto row = s.if_contains ("row");
        auto n = row ? number (*row) : std::nullopt;
        auto account = s.if_contains ("account");
        std::optional<std::string> full;
        if (account && account->is_string ())
            full = accounts.find (std::string {account->get_string ()});
        if (!n || !full)
        {
            ++result.ignored;
            continue;
        }
        answer.row = static_cast<int> (*n);
        answer.account = *full;
        if (auto certainty = s.if_contains ("certainty"))
        {
            auto c = number (*certainty).value_or (0.0);
            // A percentage, such as 85, is read as one.
            if (c > 1 && c <= 100)
                c /= 100;
            answer.certainty = std::clamp (c, 0.0, 1.0);
        }
        if (auto reason = s.if_contains ("reason"); reason && reason->is_string ())
            answer.reason = reason->get_string ();
        result.answers.push_back (std::move (answer));
    }
    return result;
}

} // namespace gnc::categorize
