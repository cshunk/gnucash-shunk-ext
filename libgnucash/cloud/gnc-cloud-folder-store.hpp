/********************************************************************\
 * gnc-cloud-folder-store.hpp -- A pretend cloud store that uses a local folder.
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

#ifndef GNC_CLOUD_FOLDER_STORE_HPP
#define GNC_CLOUD_FOLDER_STORE_HPP

#include <filesystem>
#include <string>

#include "gnc-cloud-store.hpp"

namespace gnc::cloud
{

/** Stands in for a real store in development and testing. While the folder doesn't exist, the store is
 *  "unreachable", so removing it imitates being offline. */
class FolderStore : public Store
{
public:
    explicit FolderStore (std::filesystem::path folder) : m_folder {std::move (folder)} {}

    std::string identity () const override;
    std::vector<StoredFile> list () override;
    std::optional<Version> current (const std::string& name) override;
    Version download (const std::string& name, const std::filesystem::path& dest) override;
    void archive (const std::string& name, const std::string& history_name,
                  const std::string& expected) override;
    Version upload (const std::string& name, const std::filesystem::path& source,
                    const std::optional<std::string>& expected) override;

private:
    void check_reachable () const;
    void check_current (const std::string& name, const std::optional<std::string>& expected) const;
    std::filesystem::path m_folder;
};

} // namespace gnc::cloud

#endif
