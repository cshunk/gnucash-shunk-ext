/********************************************************************\
 * gnc-cloud-uploader.hpp -- Sends saved changes to the store in the background.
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

#ifndef GNC_CLOUD_UPLOADER_HPP
#define GNC_CLOUD_UPLOADER_HPP

#include <filesystem>
#include <future>
#include <memory>
#include <optional>
#include <string>

#include "gnc-cloud-sync.hpp"

namespace gnc::cloud
{

/** Looks after the cloud copy of the book file that is open.
 *
 *  Only the transfer itself runs in another thread. Everything else, including copying the file to be
 *  uploaded, happens in the caller's thread, so an upload never touches the local file while GnuCash
 *  is saving it. Call every function from the same thread. None of them throws for a failed upload:
 *  poll() reports it. Destroying this waits for a running transfer.
 */
class Uploader
{
public:
    using TimePoint = UploadSchedule::TimePoint;
    enum class Event
    {
        none,
        started,    ///< A transfer has begun.
        finished,   ///< The upload was completed, or turned out not to be needed.
        failed,     ///< It failed, for the reason in error(). The changes are still pending.
        conflict,   ///< The store has changes made elsewhere, so nothing was uploaded.
    };

    Uploader (std::shared_ptr<Store> store, std::filesystem::path local_file,
              std::filesystem::path state_dir);

    /** The file was opened. Changes left over from last time are queued as after an auto-save. */
    void opened (TimePoint now);
    /** The file was saved, by auto-save or by the user. */
    void saved (bool auto_save, TimePoint now);
    /** The user asked for the pending changes to be uploaded.
     *  @param replace Whether to replace the store's version even if it has changes made elsewhere. */
    void upload_now (TimePoint now, bool replace = false)
    {
        m_schedule.user_saved (now);
        m_replace = replace;
    }

    /** Whether the last upload ended in a conflict, and nothing has been done about it since. */
    bool in_conflict () const { return m_in_conflict; }
    /** The store's version that caused it, if known. */
    const std::optional<Version>& conflict () const { return m_sync.conflict (); }
    /** The user chose the store's version, so use that the next time the file is opened. Don't call it
     *  while a transfer is running. This may throw std::filesystem::filesystem_error. */
    void prefer_cloud ();

    /** Whether any saved changes haven't reached the store. */
    bool pending () const { return m_pending; }
    /** Whether an upload is running, or due without further waiting. */
    bool in_progress (TimePoint now) const { return m_transfer.valid () || m_schedule.is_due (now); }
    /** Whether poll() has anything to do now or later. */
    bool active () const { return m_transfer.valid () || m_schedule.waiting (); }

    /** Start an upload that is due, or take note of one that has ended. Call it regularly. */
    Event poll (TimePoint now);
    const std::string& error () const { return m_error; }

private:
    void update_pending ();
    Event fail (const char* message);

    std::shared_ptr<Store> m_store;
    Sync m_sync;
    UploadSchedule m_schedule;
    bool m_pending {};
    bool m_replace {};
    bool m_in_conflict {};
    std::string m_error;
    /* Must come last: destroying it waits for the transfer, which uses the members above. */
    std::future<void> m_transfer;
};

} // namespace gnc::cloud

#endif
