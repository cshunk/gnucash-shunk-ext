/********************************************************************\
 * gnc-cloud-files.cpp -- Small file helpers for the cloud library.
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

#include "gnc-cloud-files.hpp"

#include <array>
#include <cerrno>
#include <fstream>
#include <memory>
#include <system_error>

#include <glib.h>
#include <glib/gstdio.h>

namespace fs = std::filesystem;

namespace gnc::cloud
{

std::string
to_utf8 (const fs::path& path)
{
    auto text = path.u8string ();
    return {text.begin (), text.end ()};
}

fs::path
from_utf8 (const std::string& text)
{
    return fs::path {std::u8string {text.begin (), text.end ()}};
}

static std::string
file_checksum (const fs::path& path, GChecksumType type)
{
    std::ifstream in {path, std::ios::binary};
    if (!in)
        throw fs::filesystem_error {"cannot read", path,
                                    std::make_error_code (std::errc::io_error)};

    std::unique_ptr<GChecksum, decltype (&g_checksum_free)>
        sum {g_checksum_new (type), g_checksum_free};
    std::array<char, 65536> buffer;
    while (in.read (buffer.data (), buffer.size ()) || in.gcount ())
        g_checksum_update (sum.get (), reinterpret_cast<const guchar*> (buffer.data ()),
                           in.gcount ());
    if (in.bad ())
        throw fs::filesystem_error {"cannot read", path,
                                    std::make_error_code (std::errc::io_error)};
    return g_checksum_get_string (sum.get ());
}

std::string
file_md5 (const fs::path& path)
{
    return file_checksum (path, G_CHECKSUM_MD5);
}

std::string
file_sha256 (const fs::path& path)
{
    return file_checksum (path, G_CHECKSUM_SHA256);
}

std::time_t
file_modified (const fs::path& path)
{
    GStatBuf info;
    if (g_stat (to_utf8 (path).c_str (), &info) != 0)
        throw fs::filesystem_error {"cannot read", path,
                                    std::error_code {errno, std::generic_category ()}};
    return info.st_mtime;
}

fs::path
unused_path (const fs::path& path)
{
    auto candidate = path;
    for (int i = 2; fs::exists (candidate); ++i)
    {
        candidate = path.parent_path () / path.stem ();
        candidate += "-" + std::to_string (i);
        candidate += path.extension ();
    }
    return candidate;
}

} // namespace gnc::cloud
