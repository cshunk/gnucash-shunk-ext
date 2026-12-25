/********************************************************************\
 * gnc-categorize-rules.cpp -- Adding rules to the local            *
 *                             categorizer's settings.              *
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

#include "gnc-categorize-rules.hpp"
#include "gnc-categorize-messages.hpp"

#include <algorithm>
#include <charconv>
#include <stdexcept>

#include <boost/json.hpp>
#include <glib.h>
#include <glib/gi18n.h>

namespace json = boost::json;

namespace gnc::categorize
{

namespace
{

/** A word as written, and as compared. Words are in the same segment when no word left out comes
 *  between them, so a run of them is also a run of words in the description. */
struct Word
{
    std::string text;
    std::string key;
    std::size_t segment;
};

bool
all_digits (std::string_view text)
{
    return !text.empty () && std::all_of (text.begin (), text.end (), [](unsigned char c) { return g_ascii_isdigit (c); });
}

std::string_view
without_end_punctuation (std::string_view text)
{
    auto is_word = [](unsigned char c) { return g_ascii_isalnum (c) || c >= 0x80; };
    while (!text.empty () && !is_word (text.front ()))
        text.remove_prefix (1);
    while (!text.empty () && !is_word (text.back ()))
        text.remove_suffix (1);
    return text;
}

/** Part of an account number as banks show it: masked, like ****1234, x1234 or ...1234. */
bool
masked_number (std::string_view text)
{
    while (!text.empty () && !g_ascii_isalnum (text.back ()) && static_cast<unsigned char> (text.back ()) < 0x80)
        text.remove_suffix (1);
    auto digits = text.find_first_not_of ("*xX.");
    if (digits == 0 || digits == std::string_view::npos)
        return false;
    auto number = text.substr (digits);
    return all_digits (number) && number.size () >= 3 && number.size () <= 6;
}

/** The words of a description that a rule may use. Words with digits are mostly store numbers,
 *  dates, amounts and references, which change from one transaction to the next, so they are left
 *  out, except masked account numbers and, if keep_numbers, plain numbers. */
std::vector<Word>
plain_words (const std::string& description, bool keep_numbers)
{
    std::vector<Word> result;
    std::size_t segment = 0;
    std::size_t start = 0;
    while (start < description.size ())
    {
        auto first = description.find_first_not_of (" \t\r\n", start);
        if (first == std::string::npos)
            break;
        auto last = description.find_first_of (" \t\r\n", first);
        if (last == std::string::npos)
            last = description.size ();
        auto text = description.substr (first, last - first);
        start = last;
        if (std::any_of (text.begin (), text.end (), [](unsigned char c) { return g_ascii_isdigit (c); })
            && !masked_number (text) && !(keep_numbers && all_digits (without_end_punctuation (text))))
        {
            ++segment;
            continue;
        }
        auto key = joined (text);
        if (!key.empty ())
            result.push_back ({std::move (text), std::move (key), segment});
    }
    return result;
}

/** Whether words has the run of length words of run that starts at from, all in one segment. */
bool
contains_run (const std::vector<Word>& words, const std::vector<Word>& run, std::size_t from, std::size_t length)
{
    if (length > words.size ())
        return false;
    for (std::size_t start = 0; start + length <= words.size (); ++start)
    {
        std::size_t i = 0;
        while (i < length && words[start + i].key == run[from + i].key
               && words[start + i].segment == words[start].segment)
            ++i;
        if (i == length)
            return true;
    }
    return false;
}

std::string
trim_punctuation (std::string text)
{
    auto is_word = [](unsigned char c) { return g_ascii_isalnum (c) || c >= 0x80; };
    // A masked account number keeps its mask: ****1234, ...1234.
    auto first = std::find_if (text.begin (), text.end (), [&](unsigned char c) { return is_word (c) || c == '*' || c == '.'; });
    auto last = std::find_if (text.rbegin (), text.rend (), is_word).base ();
    return first < last ? std::string {first, last} : std::string {};
}

[[noreturn]] void
fail (const std::string& text)
{
    throw std::invalid_argument {text};
}

/** The names in a business list, which may be a list or one text separated by commas. */
std::vector<std::string>
names_of (const json::value& value)
{
    std::vector<std::string> result;
    auto add = [&result](std::string_view text) {
        std::size_t start = 0;
        while (start <= text.size ())
        {
            auto comma = text.find (',', start);
            if (comma == std::string_view::npos)
                comma = text.size ();
            auto part = std::string {text.substr (start, comma - start)};
            auto first = part.find_first_not_of (" \t");
            if (first != std::string::npos)
                result.push_back (part.substr (first, part.find_last_not_of (" \t") - first + 1));
            start = comma + 1;
        }
    };
    if (value.is_string ())
        add (value.get_string ());
    else if (value.is_array ())
        for (auto& item : value.get_array ())
            if (item.is_string ())
                add (item.get_string ());
    return result;
}

void
write_scalar (std::string& out, const json::value& value)
{
    if (value.is_double ())
    {
        char buffer[32];
        auto [end, error] = std::to_chars (buffer, buffer + sizeof buffer, value.get_double ());
        out.append (buffer, error == std::errc {} ? end : buffer);
    }
    else
        out += json::serialize (value);
}

/** Lays the settings out for people to read: objects one member to a line, short lists on one. */
void
write (std::string& out, const json::value& value, int indent)
{
    auto pad = [&out](int n) { out.append (n, ' '); };
    if (value.is_object ())
    {
        auto& object = value.get_object ();
        if (object.empty ())
        {
            out += "{}";
            return;
        }
        out += "{\n";
        bool first = true;
        for (auto& member : object)
        {
            if (!first)
                out += ",\n";
            first = false;
            pad (indent + 2);
            out += json::serialize (json::value {member.key ()});
            out += ": ";
            write (out, member.value (), indent + 2);
        }
        out += "\n";
        pad (indent);
        out += "}";
    }
    else if (value.is_array ())
    {
        auto& array = value.get_array ();
        bool flat = std::all_of (array.begin (), array.end (),
                                 [](const json::value& item) { return !item.is_object () && !item.is_array (); });
        if (flat)
        {
            out += "[";
            for (std::size_t i = 0; i < array.size (); ++i)
            {
                if (i)
                    out += ", ";
                write_scalar (out, array[i]);
            }
            out += "]";
            return;
        }
        out += "[\n";
        for (std::size_t i = 0; i < array.size (); ++i)
        {
            if (i)
                out += ",\n";
            pad (indent + 2);
            write (out, array[i], indent + 2);
        }
        out += "\n";
        pad (indent);
        out += "]";
    }
    else
        write_scalar (out, value);
}

} // namespace

std::string
rule_text_for (const std::vector<std::string>& descriptions)
{
    if (descriptions.empty ())
        return {};
    // With several descriptions, a number they all have is part of the name, not a reference.
    auto several = descriptions.size () > 1;
    auto first = plain_words (descriptions.front (), several);
    std::vector<std::vector<Word>> others;
    for (std::size_t i = 1; i < descriptions.size (); ++i)
        others.push_back (plain_words (descriptions[i], several));

    // The longest run of the first description's words that every other one has, measured by its
    // letters and digits; the earliest of equally long runs.
    std::size_t best_from = 0, best_length = 0, best_size = 0;
    for (std::size_t from = 0; from < first.size (); ++from)
    {
        std::size_t size = 0;
        for (auto length = 1u; from + length <= first.size (); ++length)
        {
            auto& last = first[from + length - 1];
            if (last.segment != first[from].segment)
                break;
            size += last.key.size ();
            if (size > best_size
                && std::all_of (others.begin (), others.end (),
                                [&](const auto& words) { return contains_run (words, first, from, length); }))
                best_from = from, best_length = length, best_size = size;
        }
    }
    std::string text;
    for (auto i = best_from; i < best_from + best_length; ++i)
        text += (text.empty () ? "" : " ") + first[i].text;
    return trim_punctuation (text);
}

RuleChange
add_business (const std::string& text, const std::string& name, const std::string& account,
              const AccountNames& accounts)
{
    auto wanted = joined (name);
    if (wanted.empty ())
        fail (_("A rule needs at least one letter or digit."));

    json::value root;
    if (text.find_first_not_of (" \t\r\n") == std::string::npos)
        root = json::object {{"version", 1}};
    else
    {
        boost::system::error_code error;
        root = json::parse (text, error);
        if (error)
            fail (message (_("The categorizer settings aren't valid JSON (%s), so the rule wasn't added. "
                             "Correct the settings file first."),
                           error.message ().c_str ()));
        if (!root.is_object ())
            fail (_("The categorizer settings should be a JSON object, so the rule wasn't added."));
    }
    auto& settings = root.get_object ();
    if (!settings.contains ("businesses"))
        settings["businesses"] = json::object {};
    auto& value = settings["businesses"];
    if (!value.is_object ())
        fail (_("“businesses” in the categorizer settings should list accounts, each with its names, "
                "so the rule wasn't added."));
    auto& businesses = value.get_object ();

    RuleChange change;
    std::string key;
    std::vector<std::string> emptied;
    for (auto& member : businesses)
    {
        std::string member_key {member.key ()};
        auto names = names_of (member.value ());
        auto same = [&wanted](const std::string& n) { return joined (n) == wanted; };
        bool here = accounts.find (member_key) == account;
        if (here && key.empty ())
            key = member_key;
        if (std::none_of (names.begin (), names.end (), same))
            continue;
        if (here)
        {
            change.already = true;
            continue;
        }
        // A name means only one account: take it away from the other one.
        std::erase_if (names, same);
        if (member.value ().is_string ())
        {
            std::string rest;
            for (auto& n : names)
                rest += (rest.empty () ? "" : ", ") + n;
            member.value () = json::string {rest};
        }
        else
        {
            json::array list;
            for (auto& n : names)
                list.emplace_back (n);
            member.value () = std::move (list);
        }
        if (names.empty ())
            emptied.push_back (member_key);
        change.moved_from.push_back (std::move (member_key));
    }
    for (auto& gone : emptied)
        businesses.erase (gone);

    if (change.already && change.moved_from.empty ())
    {
        change.json = text;
        return change;
    }
    if (!change.already)
    {
        if (key.empty ())
            key = account;
        auto& list = businesses[key];
        if (list.is_string ())
        {
            std::string current {list.get_string ()};
            list = json::string {current.find_first_not_of (" \t") == std::string::npos ? name : current + ", " + name};
        }
        else
        {
            if (!list.is_array ())
                list = json::array {};
            list.get_array ().emplace_back (name);
        }
    }
    write (change.json, root, 0);
    change.json += "\n";
    return change;
}

} // namespace gnc::categorize
