/********************************************************************\
 * gnc-cloud-files.hpp -- Small file helpers for the cloud library.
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

#ifndef GNC_CLOUD_FILES_HPP
#define GNC_CLOUD_FILES_HPP

#include <ctime>
#include <filesystem>
#include <string>

namespace gnc::cloud
{

std::string to_utf8 (const std::filesystem::path& path);
std::filesystem::path from_utf8 (const std::string& text);

/** MD5 checksum of a file's content, in lower-case hexadecimal. MD5 only detects damage and changes
 *  here, not tampering; stores keep it with the file. */
std::string file_md5 (const std::filesystem::path& path);

/** SHA-256 checksum of a file's content, in lower-case hexadecimal. */
std::string file_sha256 (const std::filesystem::path& path);

/** When the file was last changed, in seconds since 1970 UTC. */
std::time_t file_modified (const std::filesystem::path& path);

/** path, or if that exists, the first free variation of it: "book.gnucash", "book-2.gnucash"... */
std::filesystem::path unused_path (const std::filesystem::path& path);

} // namespace gnc::cloud

#endif
