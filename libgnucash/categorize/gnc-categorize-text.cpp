/********************************************************************\
 * gnc-categorize-text.cpp -- Preparing bank text for comparison.   *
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

#include "gnc-categorize-text.hpp"

#include <algorithm>
#include <memory>
#include <sstream>

#include <glib.h>

namespace gnc::categorize
{

namespace
{

using GString_ptr = std::unique_ptr<char, decltype (&g_free)>;

/** Valid, case-folded UTF-8. */
std::string
folded (std::string_view text)
{
    GString_ptr valid {g_utf8_make_valid (text.data (), text.size ()), g_free};
    GString_ptr fold {g_utf8_casefold (valid.get (), -1), g_free};
    return fold.get ();
}

/** Calls f (character, start, end) for each character of valid UTF-8. */
template <typename F> void
each_character (const std::string& text, F f)
{
    for (auto p = text.c_str (); *p;)
    {
        auto next = g_utf8_next_char (p);
        f (g_utf8_get_char (p), p, next);
        p = next;
    }
}

} // namespace

std::string
entry_text (const Entry& entry)
{
    if (entry.memo.empty ())
        return entry.description;
    if (entry.description.empty ())
        return entry.memo;
    return entry.description + " " + entry.memo;
}

std::string
strip (std::string_view text)
{
    std::string result;
    each_character (folded (text), [&result] (gunichar c, const char* start, const char* end) {
        if (!g_unichar_isspace (c))
            result.append (start, end);
    });
    return result;
}

std::vector<std::string>
tokens (std::string_view text)
{
    std::vector<std::string> result;
    std::string token;
    each_character (folded (text), [&] (gunichar c, const char* start, const char* end) {
        if (g_unichar_isalnum (c))
            token.append (start, end);
        else if (!token.empty ())
            result.push_back (std::move (token)), token.clear ();
    });
    if (!token.empty ())
        result.push_back (std::move (token));
    return result;
}

std::string
words (std::string_view text)
{
    std::string result;
    for (auto& token : tokens (text))
    {
        if (std::any_of (token.begin (), token.end (), [] (char c) { return c >= '0' && c <= '9'; }))
            continue;
        if (!result.empty ())
            result += ' ';
        result += token;
    }
    return result;
}

std::string
joined (std::string_view text)
{
    std::string result;
    for (auto& token : tokens (text))
        result += token;
    return result;
}

std::string
search_words (std::string_view text)
{
    GString_ptr valid {g_utf8_make_valid (text.data (), text.size ()), g_free};
    std::string result;
    std::istringstream in {valid.get ()};
    for (std::string word; in >> word;)
    {
        auto digits = std::count_if (word.begin (), word.end (), [] (char c) { return c >= '0' && c <= '9'; });
        auto masked = word.find_first_of ("*#") != std::string::npos || word.find ("XX") != std::string::npos
            || word.find ("xx") != std::string::npos;
        if (digits >= 4 || (digits > 0 && masked))
            continue;
        auto first = word.find_first_not_of ("*#");
        auto last = word.find_last_not_of ("*#");
        if (first == std::string::npos)
            continue;
        word = word.substr (first, last - first + 1);
        if (!result.empty ())
            result += ' ';
        result += word;
    }
    return result;
}

std::string
search_address (const std::string& pattern, const std::string& words)
{
    GString_ptr escaped {g_uri_escape_string (words.c_str (), nullptr, FALSE), g_free};
    auto result = pattern;
    if (auto pos = result.find ("%s"); pos != std::string::npos)
        result.replace (pos, 2, escaped.get ());
    return result;
}

bool
has_words (const std::vector<std::string>& tokens, const std::string& joined_words)
{
    if (joined_words.empty ())
        return false;
    for (std::size_t first = 0; first < tokens.size (); ++first)
    {
        std::size_t matched = 0;
        for (auto i = first; i < tokens.size (); ++i)
        {
            auto& token = tokens[i];
            if (joined_words.compare (matched, token.size (), token) != 0)
                break;
            matched += token.size ();
            if (matched == joined_words.size ())
                return true;
        }
    }
    return false;
}

std::size_t
length (std::string_view text)
{
    GString_ptr valid {g_utf8_make_valid (text.data (), text.size ()), g_free};
    return g_utf8_strlen (valid.get (), -1);
}

std::u32string
to_u32 (std::string_view text)
{
    GString_ptr valid {g_utf8_make_valid (text.data (), text.size ()), g_free};
    std::u32string result;
    each_character (valid.get (), [&result] (gunichar c, const char*, const char*) {
        result.push_back (c);
    });
    return result;
}

bool
Pattern::Part::matches (char32_t c) const
{
    switch (kind)
    {
    case Kind::character:
        return c == character;
    case Kind::any:
        return true;
    case Kind::set:
    {
        auto in = std::any_of (ranges.begin (), ranges.end (),
                               [c] (auto& r) { return r.first <= c && c <= r.second; });
        return in != negated;
    }
    case Kind::many:
        break;
    }
    return false;
}

Pattern::Pattern (std::string_view pattern)
{
    auto p = to_u32 (strip (pattern));
    for (std::size_t i = 0; i < p.size (); ++i)
    {
        Part part {Part::Kind::character};
        if (p[i] == U'*')
            part.kind = Part::Kind::many;
        else if (p[i] == U'?')
            part.kind = Part::Kind::any;
        else if (p[i] == U'\\' && i + 1 < p.size ())
            part.character = p[++i];
        else if (p[i] == U'[')
        {
            // A ']' straight after '[' or '[!' belongs to the set.
            auto first = i + 1;
            auto negated = first < p.size () && (p[first] == U'!' || p[first] == U'^');
            if (negated)
                ++first;
            auto close = p.find (U']', first < p.size () ? first + 1 : first);
            if (close == std::u32string::npos)
                part.character = p[i];
            else
            {
                part.kind = Part::Kind::set;
                part.negated = negated;
                for (auto j = first; j < close; ++j)
                {
                    if (j + 2 < close && p[j + 1] == U'-')
                    {
                        part.ranges.emplace_back (std::min (p[j], p[j + 2]), std::max (p[j], p[j + 2]));
                        j += 2;
                    }
                    else
                        part.ranges.emplace_back (p[j], p[j]);
                }
                i = close;
            }
        }
        else
            part.character = p[i];

        // Several '*' together are the same as one.
        if (part.kind == Part::Kind::many && !m_parts.empty () && m_parts.back ().kind == Part::Kind::many)
            continue;
        m_parts.push_back (std::move (part));
    }

    // Found anywhere: as if the pattern started and ended with '*'. A pattern of nothing but '*'
    // would match every entry, so it is treated as empty.
    if (std::all_of (m_parts.begin (), m_parts.end (),
                     [] (auto& part) { return part.kind == Part::Kind::many; }))
    {
        m_parts.clear ();
        return;
    }
    if (m_parts.front ().kind != Part::Kind::many)
        m_parts.insert (m_parts.begin (), Part {Part::Kind::many});
    if (m_parts.back ().kind != Part::Kind::many)
        m_parts.push_back (Part {Part::Kind::many});
}

bool
Pattern::found_in (const std::u32string& text) const
{
    if (m_parts.empty ())
        return false;

    // The usual wildcard match: on a mismatch, go back to the last '*' and let it take one more
    // character. This needs no more than (pattern length × text length) steps.
    constexpr auto none = std::size_t (-1);
    std::size_t p = 0, t = 0, star = none, star_text = 0;
    while (t < text.size ())
    {
        if (p < m_parts.size () && m_parts[p].kind == Part::Kind::many)
        {
            star = p++;
            star_text = t;
        }
        else if (p < m_parts.size () && m_parts[p].matches (text[t]))
            ++p, ++t;
        else if (star != none)
        {
            p = star + 1;
            t = ++star_text;
        }
        else
            return false;
    }
    while (p < m_parts.size () && m_parts[p].kind == Part::Kind::many)
        ++p;
    return p == m_parts.size ();
}

} // namespace gnc::categorize
