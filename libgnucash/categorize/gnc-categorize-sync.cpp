/********************************************************************\
 * gnc-categorize-sync.cpp -- Keeping the settings file and the     *
 *                            book's copy of it in step.            *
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

#include "gnc-categorize-sync.hpp"

#include <memory>

#include <glib.h>

namespace gnc::categorize
{

std::string
settings_checksum (const std::string& text)
{
    std::unique_ptr<char, decltype (&g_free)>
        sum {g_compute_checksum_for_string (G_CHECKSUM_SHA256, text.data (), text.size ()), g_free};
    return sum.get ();
}

SyncPlan
plan_sync (const std::optional<std::string>& file, const std::optional<std::string>& book,
           const std::optional<std::string>& last_checksum, bool file_wanted)
{
    SyncPlan plan;
    auto use = [&plan] (const std::string& text) {
        plan.settings = text;
        plan.checksum = settings_checksum (text);
    };

    if (!file && !book)
        return plan;
    if (!file)
    {
        // A new computer, or the file was removed: the book's copy, written out if a path is set.
        use (*book);
        plan.write_file = file_wanted;
        return plan;
    }
    use (*file);
    if (!book)
    {
        plan.write_book = true;
        return plan;
    }
    auto file_sum = plan.checksum, book_sum = settings_checksum (*book);
    if (file_sum == book_sum)
        return plan;

    bool file_changed = !last_checksum || *last_checksum != file_sum;
    bool book_changed = !last_checksum || *last_checksum != book_sum;
    if (book_changed && !file_changed)
    {
        // Changed on another computer: the file follows the book.
        use (*book);
        plan.write_file = true;
        return plan;
    }
    plan.write_book = true;
    if (book_changed)
        plan.keep_book_copy = *book;
    return plan;
}

} // namespace gnc::categorize
