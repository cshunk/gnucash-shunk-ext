/********************************************************************\
 * folder-store.hpp -- A pretend cloud store for tests: a folder on this computer.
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

class FolderStore : public gnc::cloud::Store
{
public:
    explicit FolderStore (std::filesystem::path folder) : m_folder {std::move (folder)} {}

    std::string identity () const override;
    std::optional<gnc::cloud::Version> current (const std::string& name) override;
    gnc::cloud::Version download (const std::string& name,
                                  const std::filesystem::path& dest) override;
    void archive (const std::string& name, const std::string& history_name) override;
    gnc::cloud::Version upload (const std::string& name,
                                const std::filesystem::path& source) override;

    bool offline {};            ///< Every request fails.
    bool fail_upload {};        ///< Uploads fail, but everything else works.
    bool damage_download {};    ///< Downloads lose their last byte.
    bool no_checksums {};       ///< Versions have no checksum.
    int requests {};

private:
    void request ();
    gnc::cloud::Version version (const std::filesystem::path& path) const;
    std::filesystem::path m_folder;
};

#endif
