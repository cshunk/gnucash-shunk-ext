/********************************************************************\
 * gnc-categorize-sync.hpp -- Keeping the settings file and the     *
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

#ifndef GNC_CATEGORIZE_SYNC_HPP
#define GNC_CATEGORIZE_SYNC_HPP

#include <optional>
#include <string>

namespace gnc::categorize
{

/** A checksum of settings text, to tell versions apart. */
std::string settings_checksum (const std::string& text);

/** What to do to bring the settings file and the book's copy into step.
 *
 *  The book keeps a copy of the settings, so that they travel with it, to the cloud and to other
 *  computers. The file is where the user edits them, on each computer. For each book, each computer
 *  remembers the checksum of the version it last brought into step, which tells which side changed
 *  since: the changed side wins. If both changed, the file wins, and the book's version is kept in a
 *  copy beside the file, so nothing is lost.
 */
struct SyncPlan
{
    /** The settings to use now; nothing if there are none. */
    std::optional<std::string> settings;
    /** Put settings into the book. */
    bool write_book = false;
    /** Write settings to the file. */
    bool write_file = false;
    /** Keep this, the book's version, in a copy beside the file: both had changed. */
    std::optional<std::string> keep_book_copy;
    /** The checksum to remember as last in step; empty if there are no settings. */
    std::string checksum;
};

/** Decides, from the file's text (nothing if there is no file, or no path is set), the book's copy
 *  (nothing if it has none) and the checksum last remembered on this computer (nothing if none).
 *  file_wanted says whether a path is set, so that a missing file is written from the book. */
SyncPlan plan_sync (const std::optional<std::string>& file, const std::optional<std::string>& book,
                    const std::optional<std::string>& last_checksum, bool file_wanted);

} // namespace gnc::categorize

#endif
