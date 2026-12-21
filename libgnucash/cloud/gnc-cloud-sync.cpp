/********************************************************************\
 * gnc-cloud-sync.cpp -- Keeps a local book file and its cloud copy in step.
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

#include "gnc-cloud-sync.hpp"

#include <fstream>
#include <memory>
#include <system_error>
#include <utility>

#include <glib.h>

#include "gnc-cloud-files.hpp"

namespace fs = std::filesystem;

namespace gnc::cloud
{

namespace
{

/* The version id in the record of a file that has never been synced. */
constexpr const char* never_synced = "-";
/* The version id in the record when the user prefers the store's version. No store uses this id. */
constexpr const char* superseded = "superseded";

/** A temporary file beside the real one, so that it can be renamed into place. Removed at the end. */
class TempFile
{
public:
    TempFile (const fs::path& beside, const char* suffix) : m_path {beside}
    {
        m_path += suffix;
        m_path = unused_path (m_path);
    }
    ~TempFile ()
    {
        std::error_code ignored;
        fs::remove (m_path, ignored);
    }
    TempFile (const TempFile&) = delete;
    TempFile& operator= (const TempFile&) = delete;
    const fs::path& path () const { return m_path; }

private:
    fs::path m_path;
};

std::string
text_md5 (const std::string& text)
{
    std::unique_ptr<char, decltype (&g_free)>
        sum {g_compute_checksum_for_string (G_CHECKSUM_MD5, text.data (), text.size ()), g_free};
    return sum.get ();
}

/** Throw unless the store's checksum, if it has one, matches the local content. */
void
check_transfer (const Version& version, const std::string& md5, const char* what)
{
    if (!version.md5.empty () && version.md5 != md5)
        throw StoreError {StoreError::Kind::failed,
                          std::string {what} + " was incomplete or damaged"};
}

} // namespace

Sync::Sync (Store& store, fs::path local_file, fs::path state_dir, Clock clock)
    : m_store {store}, m_local {fs::absolute (local_file).lexically_normal ()},
      m_name {to_utf8 (m_local.filename ())}, m_clock {std::move (clock)}
{
    m_record_file = std::move (state_dir) /
        (text_md5 (store.identity () + "\n" + to_utf8 (m_local)) + ".sync");
}

std::optional<Sync::Record>
Sync::load_record () const
{
    std::ifstream in {m_record_file};
    std::string format;
    Record record;
    if (std::getline (in, format) && format == "gnucash-cloud-sync 1" &&
        std::getline (in, record.cloud_id) && std::getline (in, record.local_md5) &&
        !record.cloud_id.empty () && record.local_md5.size () == 32)
    {
        std::getline (in, record.sending);
        return record;
    }
    return std::nullopt;
}

void
Sync::save_record (const Record& record) const
{
    fs::create_directories (m_record_file.parent_path ());
    TempFile temp {m_record_file, ".new"};
    {
        std::ofstream out {temp.path ()};
        out << "gnucash-cloud-sync 1\n" << record.cloud_id << "\n" << record.local_md5 << "\n";
        if (!record.sending.empty ())
            out << record.sending << "\n";
        out.close ();
        if (!out)
            throw fs::filesystem_error {"cannot write", m_record_file,
                                        std::make_error_code (std::errc::io_error)};
    }
    fs::rename (temp.path (), m_record_file);
}

std::string
Sync::history_name () const
{
    std::unique_ptr<GDateTime, decltype (&g_date_time_unref)>
        time {g_date_time_new_from_unix_local (m_clock ()), g_date_time_unref};
    std::unique_ptr<char, decltype (&g_free)>
        stamp {g_date_time_format (time.get (), "%Y-%m-%d_%H%M%S"), g_free};
    return to_utf8 (m_local.stem ()) + "_" + stamp.get () + to_utf8 (m_local.extension ());
}

bool
Sync::is_our_upload (const Version& cloud, const std::optional<Record>& record)
{
    return record && !record->sending.empty () && record->sending == cloud.md5;
}

bool
Sync::cloud_is_newer ()
{
    auto cloud = m_store.current (m_name);
    if (!cloud)
        return false;
    if (!fs::exists (m_local))
        return true;

    auto record = load_record ();
    if (is_our_upload (*cloud, record))
    {
        save_record ({cloud->id, cloud->md5, {}});
        return false;
    }
    if (record && record->cloud_id == never_synced)
        record.reset ();
    if (record && record->cloud_id == cloud->id)
        return false;

    /* The same content on both sides needs no transfer. This happens when the record was lost, or when
     * GnuCash was interrupted between a transfer and recording it. */
    if (auto md5 = file_md5 (m_local); md5 == cloud->md5)
    {
        save_record ({cloud->id, md5, {}});
        return false;
    }

    return record || cloud->modified > file_modified (m_local);
}

bool
Sync::has_pending_changes () const
{
    if (!fs::exists (m_local))
        return false;
    auto record = load_record ();
    return !record || record->local_md5 != file_md5 (m_local);
}

void
Sync::remember_unsent () const
{
    if (!is_known ())
        save_record ({never_synced, std::string (32, '0'), {}});
}

Sync::FetchResult
Sync::fetch ()
{
    if (m_local.has_parent_path ())
        fs::create_directories (m_local.parent_path ());

    TempFile temp {m_local, ".cloud-download"};
    auto version = m_store.download (m_name, temp.path ());
    auto md5 = file_md5 (temp.path ());
    check_transfer (version, md5, "The download");

    FetchResult result;
    if (fs::exists (m_local))
    {
        result.had_pending_changes = has_pending_changes ();
        auto history = m_local.parent_path () / "history";
        fs::create_directories (history);
        history = unused_path (history / from_utf8 (history_name ()));
        fs::rename (m_local, history);
        result.history_file = history;
    }

    std::error_code error;
    fs::rename (temp.path (), m_local, error);
    if (error)
    {
        if (result.history_file)
            fs::rename (*result.history_file, m_local);
        throw fs::filesystem_error {"cannot replace", m_local, error};
    }
    save_record ({version.id, md5, {}});
    return result;
}

std::function<void()>
Sync::prepare_push (bool replace)
{
    m_conflict.reset ();

    /* Upload a copy, because the user may save again while the upload is running. */
    auto temp = std::make_shared<TempFile> (m_local, ".cloud-upload");
    fs::copy_file (m_local, temp->path ());

    return [this, temp, replace]
    {
        auto md5 = file_md5 (temp->path ());
        auto cloud = m_store.current (m_name);
        if (cloud && cloud->md5 == md5)
        {
            save_record ({cloud->id, md5, {}});
            return;
        }

        auto record = load_record ().value_or (Record {never_synced, std::string (32, '0'), {}});
        if (cloud && is_our_upload (*cloud, record))
            record = {cloud->id, cloud->md5, {}};
        if (cloud && cloud->id != record.cloud_id && !replace)
        {
            m_conflict = cloud;
            throw StoreError {StoreError::Kind::changed, "The file in the store has changed"};
        }

        try
        {
            if (cloud)
                m_store.archive (m_name, history_name (), cloud->id);
            record.sending = md5;
            save_record (record);
            auto version = m_store.upload (m_name, temp->path (),
                                           cloud ? std::optional {cloud->id} : std::nullopt);
            check_transfer (version, md5, "The upload");
            save_record ({version.id, md5, {}});
        }
        catch (const StoreError& error)
        {
            if (error.kind () == StoreError::Kind::changed)
                m_conflict = m_store.current (m_name);
            throw;
        }
    };
}

void
Sync::prefer_cloud () const
{
    auto record = load_record ();
    save_record ({superseded, record ? record->local_md5 : std::string (32, '0'), {}});
}

} // namespace gnc::cloud
