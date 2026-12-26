/********************************************************************\
 * gnc-categorize-text.hpp -- Preparing bank text for comparison.   *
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

#ifndef GNC_CATEGORIZE_TEXT_HPP
#define GNC_CATEGORIZE_TEXT_HPP

#include <string>
#include <string_view>
#include <vector>

#include "gnc-categorize.hpp"

namespace gnc::categorize
{

/** The description, then the memo if there is one, separated by a space. */
std::string entry_text (const Entry& entry);

/** The text with all whitespace removed and case ignored (folded), so that "WALMART  STORE" and
 *  "Walmart Store" give the same result. Invalid UTF-8 is replaced, never rejected. */
std::string strip (std::string_view text);

/** The words of the text, case folded, split at anything that isn't a letter or digit. */
std::vector<std::string> tokens (std::string_view text);

/** The words of the text without those containing a digit, such as store numbers, dates and
 *  reference codes, joined by single spaces: "WALMART STORE #1234 ANYTOWN" gives
 *  "walmart store anytown". */
std::string words (std::string_view text);

/** The text's words joined without spaces, as a whole-word rule compares them: "Shell Oil" and
 *  "SHELL-OIL" both give "shelloil". */
std::string joined (std::string_view text);

/** Whether some run of whole consecutive words in tokens, joined, is exactly joined_words: so
 *  "shelloil" is found in the words of "SHELL OIL #12" and of "SHELLOIL 12", but not in "SHELLOILCAFE". */
bool has_words (const std::vector<std::string>& tokens, const std::string& joined_words);

/** The text to search the web for, to find out who a payee is: the text's words as written, without
 *  those that may be account or card numbers (with four digits or more, or masked such as "XX12"),
 *  so that they are never sent to a search engine: "POS PURCHASE 0457 CORNER MARKET ****1234" gives
 *  "POS PURCHASE CORNER MARKET". */
std::string search_words (std::string_view text);

/** A web address that searches for the words: pattern with its "%s" replaced by the words, encoded
 *  for an address. */
std::string search_address (const std::string& pattern, const std::string& words);

/** The number of characters (not bytes) in UTF-8 text. */
std::size_t length (std::string_view text);

/** Converts UTF-8 to one char32_t per character, for matching patterns. */
std::u32string to_u32 (std::string_view text);

/** A filename-wildcard pattern, found anywhere in a text.
 *
 *  `*` matches any text, `?` one character, and `[...]` one of a set of characters, such as `[0-9]`,
 *  or `[!0-9]` for any other. A `\` makes the next character plain. A `[` with no closing `]` is plain.
 *  The pattern is stripped like the text it is matched against, so whitespace and case don't count.
 */
class Pattern
{
public:
    explicit Pattern (std::string_view pattern);

    /** Whether the pattern matches part of a text from to_u32 (strip (...)). */
    bool found_in (const std::u32string& stripped) const;

    /** Whether the pattern matches nothing but empty text, and so can't be used. */
    bool empty () const { return m_parts.empty (); }

private:
    struct Part
    {
        enum class Kind { character, any, many, set } kind;
        char32_t character = 0;
        bool negated = false;
        std::vector<std::pair<char32_t, char32_t>> ranges;

        bool matches (char32_t c) const;
    };

    std::vector<Part> m_parts;
};

} // namespace gnc::categorize

#endif
