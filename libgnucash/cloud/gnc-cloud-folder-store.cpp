/********************************************************************\
 * gnc-cloud-folder-store.cpp -- A pretend cloud store that uses a local folder.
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

#include "gnc-cloud-folder-store.hpp"

#include <algorithm>

#include "gnc-cloud-files.hpp"

namespace fs = std::filesystem;

namespace gnc::cloud
{

namespace
{

Version
version (const fs::path& path)
{
    auto md5 = file_md5 (path);
    return {"id-" + md5, md5, file_modified (path)};
}

} // namespace

void
FolderStore::check_reachable () const
{
    if (!fs::is_directory (m_folder))
        throw StoreError {StoreError::Kind::unreachable,
                          "The folder " + to_utf8 (m_folder) + " does not exist"};
}

void
FolderStore::check_current (const std::string& name, const std::optional<std::string>& expected) const
{
    auto path = m_folder / from_utf8 (name);
    auto id = fs::exists (path) ? std::optional {version (path).id} : std::nullopt;
    if (id != expected)
        throw StoreError {StoreError::Kind::changed, "The file in the store has changed"};
}

std::string
FolderStore::identity () const
{
    return "folder:" + to_utf8 (m_folder);
}

std::vector<StoredFile>
FolderStore::list ()
{
    check_reachable ();
    std::vector<StoredFile> files;
    for (const auto& entry : fs::directory_iterator {m_folder})
    {
        /* Not a file that upload() is still writing. */
        if (!entry.is_regular_file () || entry.path ().extension () == ".incoming")
            continue;
        files.push_back ({to_utf8 (entry.path ().filename ()), file_modified (entry.path ()),
                          entry.file_size ()});
    }
    std::sort (files.begin (), files.end (), [] (const auto& a, const auto& b) { return a.name < b.name; });
    return files;
}

std::optional<Version>
FolderStore::current (const std::string& name)
{
    check_reachable ();
    auto path = m_folder / from_utf8 (name);
    if (!fs::exists (path))
        return std::nullopt;
    return version (path);
}

Version
FolderStore::download (const std::string& name, const fs::path& dest)
{
    check_reachable ();
    auto path = m_folder / from_utf8 (name);
    if (!fs::exists (path))
        throw StoreError {StoreError::Kind::failed, "There is no such file in the store"};
    fs::copy_file (path, dest, fs::copy_options::overwrite_existing);
    return version (path);
}

void
FolderStore::archive (const std::string& name, const std::string& history_name,
                      const std::string& expected)
{
    check_reachable ();
    check_current (name, expected);
    fs::create_directories (m_folder / "history");
    fs::copy_file (m_folder / from_utf8 (name),
                   unused_path (m_folder / "history" / from_utf8 (history_name)));
}

Version
FolderStore::upload (const std::string& name, const fs::path& source,
                     const std::optional<std::string>& expected)
{
    check_reachable ();
    check_current (name, expected);
    auto path = m_folder / from_utf8 (name);
    auto incoming = path;
    incoming += ".incoming";
    fs::copy_file (source, incoming, fs::copy_options::overwrite_existing);
    fs::rename (incoming, path);
    return version (path);
}

} // namespace gnc::cloud
