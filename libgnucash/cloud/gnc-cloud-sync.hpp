/********************************************************************\
 * gnc-cloud-sync.hpp -- Keeps a local book file and its cloud copy in step.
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

#ifndef GNC_CLOUD_SYNC_HPP
#define GNC_CLOUD_SYNC_HPP

#include <chrono>
#include <ctime>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>

#include "gnc-cloud-store.hpp"

namespace gnc::cloud
{

/** Keeps one local book file and its copy in a store in step.
 *
 *  For each file, a small record in state_dir says which versions were last known to be the same. It
 *  holds checksums and version ids, no financial data. Comparing with it shows which side has changed
 *  since, without relying on different computers' clocks. If the record is lost, the two files'
 *  modification times are compared instead.
 *
 *  Functions that use the store may throw StoreError; all may throw std::filesystem::filesystem_error.
 *  Whatever is thrown, the local file is still there and complete.
 */
class Sync
{
public:
    using Clock = std::function<std::time_t()>;

    /** @param clock Gives the time used in the names of history files; replaceable for testing. */
    Sync (Store& store, std::filesystem::path local_file, std::filesystem::path state_dir,
          Clock clock = [] { return std::time (nullptr); });

    /** Whether the store has a newer version than the local file, so that fetch() is needed. */
    bool cloud_is_newer ();

    /** Whether the local file has changes that haven't reached the store. This doesn't contact the
     *  store. It is true for a file that has never been uploaded. */
    bool has_pending_changes () const;

    /** Whether the file has been synced with the store, or saved while cloud saving was on. */
    bool is_known () const { return load_record ().has_value (); }

    /** Note that a file that isn't in the store yet has been saved and should go there, so that this is
     *  still known the next time it is opened. */
    void remember_unsent () const;

    struct FetchResult
    {
        /** Where the replaced local file is now, if there was one. */
        std::optional<std::filesystem::path> history_file;
        /** Whether the replaced file had changes that never reached the store. */
        bool had_pending_changes {};
    };

    /** Replace the local file with the store's version, moving it to the local history folder. The
     *  local file isn't touched until the download is complete and checked. */
    FetchResult fetch ();

    /** Copy the store's version to its history folder, then upload the local file.
     *
     *  If the store's version isn't the one that this computer last synced with, it has changes made
     *  elsewhere. Then this throws StoreError::Kind::changed and leaves it alone, unless replace is
     *  set because the user has chosen to replace it. */
    void push (bool replace = false) { prepare_push (replace) (); }

    /** Do the part of push() that uses the local file, and return the rest, which can run in another
     *  thread. This object must outlive it, and must not be used while it runs. */
    std::function<void()> prepare_push (bool replace = false);

    /** The store's version that made push() throw StoreError::Kind::changed, if known. */
    const std::optional<Version>& conflict () const { return m_conflict; }

    /** Note that the user has chosen the store's version over the local one, so that cloud_is_newer()
     *  is true until fetch() is called. */
    void prefer_cloud () const;

private:
    struct Record
    {
        std::string cloud_id;
        std::string local_md5;
        /* The checksum of an upload whose result isn't known. If the connection is lost, the upload
         * may still have worked, and the store's version must not be mistaken for someone else's. */
        std::string sending;
    };

    std::optional<Record> load_record () const;
    void save_record (const Record& record) const;
    static bool is_our_upload (const Version& cloud, const std::optional<Record>& record);
    std::string history_name () const;

    Store& m_store;
    std::filesystem::path m_local;
    std::string m_name;
    std::filesystem::path m_record_file;
    Clock m_clock;
    std::optional<Version> m_conflict;
};

/** Decides when to upload after a save. At most one upload is ever waiting.
 *
 *  An upload after an auto-save waits; further auto-saves don't make it wait longer. One after a save
 *  by the user is due at once, and takes the place of a waiting one.
 */
class UploadSchedule
{
public:
    using TimePoint = std::chrono::steady_clock::time_point;
    static constexpr std::chrono::minutes auto_save_delay {30};

    void auto_saved (TimePoint now) { if (!m_due) m_due = now + auto_save_delay; }
    void user_saved (TimePoint now) { m_due = now; }
    /** The upload was done, or is no longer wanted. */
    void clear () { m_due.reset (); }

    bool waiting () const { return m_due.has_value (); }
    bool is_due (TimePoint now) const { return m_due && now >= *m_due; }

private:
    std::optional<TimePoint> m_due;
};

} // namespace gnc::cloud

#endif
