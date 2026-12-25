/********************************************************************\
 * gnucash-categorize-check.hpp -- gnucash-cli's check of the local *
 *                                 categorizer.                     *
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

#ifndef GNUCASH_CATEGORIZE_CHECK_HPP
#define GNUCASH_CATEGORIZE_CHECK_HPP

#include <optional>
#include <string>
#include <vector>

namespace Gnucash
{

/** Measures the local categorizer on a book: hides the categories of the last months' transactions,
 *  suggests each from older ones only, and prints how many were right, wrong or blank. The book is
 *  opened read-only, and no remembered entries are written. Only counts are printed, no bank text.
 *  methods, if not empty, are the local categorizer's methods to try, in order. With details, each
 *  transaction that was missed or got a wrong answer is also listed, with its text: for the user's
 *  own console only.
 */
int check_categorizer (const std::string& file, int months, const std::optional<std::string>& settings_file,
                       const std::vector<std::string>& methods = {}, bool details = false);

} // namespace Gnucash

#endif
