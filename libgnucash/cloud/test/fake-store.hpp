/********************************************************************\
 * fake-store.hpp -- A folder store that can be made to fail, for tests.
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

#ifndef GNC_CLOUD_FAKE_STORE_HPP
#define GNC_CLOUD_FAKE_STORE_HPP

#include <filesystem>
#include <functional>
#include <future>
#include <string>

#include "gnc-cloud-folder-store.hpp"

class FakeStore : public gnc::cloud::FolderStore
{
public:
    using Version = gnc::cloud::Version;
    using StoreError = gnc::cloud::StoreError;

    explicit FakeStore (const std::filesystem::path& folder) : FolderStore {folder}
    {
        std::filesystem::create_directories (folder);
    }

    std::vector<gnc::cloud::StoredFile> list () override
    {
        request ();
        return FolderStore::list ();
    }

    std::optional<Version> current (const std::string& name) override
    {
        request ();
        auto result = FolderStore::current (name);
        return result ? std::optional {adjust (*result)} : result;
    }

    Version download (const std::string& name, const std::filesystem::path& dest) override
    {
        request ();
        auto result = FolderStore::download (name, dest);
        if (damage_download)
            std::filesystem::resize_file (dest, std::filesystem::file_size (dest) - 1);
        return adjust (result);
    }

    void archive (const std::string& name, const std::string& history_name,
                  const std::string& expected) override
    {
        request ();
        FolderStore::archive (name, history_name, expected);
    }

    Version upload (const std::string& name, const std::filesystem::path& source,
                    const std::optional<std::string>& expected) override
    {
        request ();
        if (before_upload)
            before_upload ();
        if (hold.valid ())
            hold.wait ();
        if (fail_upload)
            throw StoreError {StoreError::Kind::failed, "upload failed"};
        ++uploads;
        auto result = adjust (FolderStore::upload (name, source, expected));
        if (lose_answer)
            throw StoreError {StoreError::Kind::unreachable, "no answer"};
        return result;
    }

    bool offline {};                ///< Every request fails.
    bool fail_upload {};            ///< Uploads fail, but everything else works.
    bool lose_answer {};            ///< Uploads work, but the answer never arrives.
    bool damage_download {};        ///< Downloads lose their last byte.
    bool no_checksums {};           ///< Versions have no checksum.
    std::shared_future<void> hold;  ///< If set, uploads wait for it.
    std::function<void()> before_upload;    ///< Called just before each upload.
    int requests {};
    int uploads {};

private:
    void request ()
    {
        ++requests;
        if (offline)
            throw StoreError {StoreError::Kind::unreachable, "offline"};
    }

    Version adjust (Version version) const
    {
        if (no_checksums)
            version.md5.clear ();
        return version;
    }
};

#endif
