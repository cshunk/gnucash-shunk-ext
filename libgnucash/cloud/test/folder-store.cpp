/********************************************************************\
 * folder-store.cpp -- A pretend cloud store for tests: a folder on this computer.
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

#include "folder-store.hpp"

#include "gnc-cloud-files.hpp"

namespace fs = std::filesystem;
using namespace gnc::cloud;

void
FolderStore::request ()
{
    ++requests;
    if (offline)
        throw StoreError {StoreError::Kind::unreachable, "offline"};
}

Version
FolderStore::version (const fs::path& path) const
{
    auto md5 = file_md5 (path);
    return {"id-" + md5, no_checksums ? "" : md5, file_modified (path)};
}

std::string
FolderStore::identity () const
{
    return "folder:" + to_utf8 (m_folder);
}

std::optional<Version>
FolderStore::current (const std::string& name)
{
    request ();
    auto path = m_folder / from_utf8 (name);
    if (!fs::exists (path))
        return std::nullopt;
    return version (path);
}

Version
FolderStore::download (const std::string& name, const fs::path& dest)
{
    request ();
    auto path = m_folder / from_utf8 (name);
    if (!fs::exists (path))
        throw StoreError {StoreError::Kind::failed, "no such file"};
    fs::copy_file (path, dest, fs::copy_options::overwrite_existing);
    if (damage_download)
        fs::resize_file (dest, fs::file_size (dest) - 1);
    return version (path);
}

void
FolderStore::archive (const std::string& name, const std::string& history_name)
{
    request ();
    fs::create_directories (m_folder / "history");
    fs::copy_file (m_folder / from_utf8 (name),
                   unused_path (m_folder / "history" / from_utf8 (history_name)));
}

Version
FolderStore::upload (const std::string& name, const fs::path& source)
{
    request ();
    if (fail_upload)
        throw StoreError {StoreError::Kind::failed, "upload failed"};
    fs::create_directories (m_folder);
    auto path = m_folder / from_utf8 (name);
    fs::copy_file (source, path, fs::copy_options::overwrite_existing);
    return version (path);
}
