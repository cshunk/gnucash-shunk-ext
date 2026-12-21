/********************************************************************\
 * gnc-cloud-uploader.cpp -- Sends saved changes to the store in the background.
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

#include "gnc-cloud-uploader.hpp"

#include <chrono>
#include <exception>
#include <utility>

#include <glib.h>

namespace gnc::cloud
{

Uploader::Uploader (std::shared_ptr<Store> store, std::filesystem::path local_file,
                    std::filesystem::path state_dir)
    : m_store {std::move (store)},
      m_sync {*m_store, std::move (local_file), std::move (state_dir)}
{
}

void
Uploader::update_pending ()
{
    try
    {
        m_pending = m_sync.has_pending_changes ();
    }
    catch (const std::exception& error)
    {
        g_warning ("Cannot tell whether changes are pending: %s", error.what ());
        m_pending = true;
    }
}

Uploader::Event
Uploader::fail (const char* message)
{
    m_error = message;
    update_pending ();
    return Event::failed;
}

void
Uploader::prefer_cloud ()
{
    m_sync.prefer_cloud ();
    m_schedule.clear ();
}

void
Uploader::opened (TimePoint now)
{
    /* Just looking at a file that isn't in the store shouldn't put it there. */
    if (!m_sync.is_known ())
        return;
    update_pending ();
    if (m_pending)
        m_schedule.auto_saved (now);
}

void
Uploader::saved (bool auto_save, TimePoint now)
{
    m_pending = true;
    if (auto_save)
        m_schedule.auto_saved (now);
    else
        m_schedule.user_saved (now);

    /* A running transfer uses the record, and there must have been a save before it. */
    if (m_transfer.valid ())
        return;
    try
    {
        m_sync.remember_unsent ();
    }
    catch (const std::exception& error)
    {
        g_warning ("Cannot record the pending changes: %s", error.what ());
    }
}

Uploader::Event
Uploader::poll (TimePoint now)
{
    if (m_transfer.valid ())
    {
        if (m_transfer.wait_for (std::chrono::seconds {0}) != std::future_status::ready)
            return Event::none;
        try
        {
            m_transfer.get ();
        }
        catch (const StoreError& error)
        {
            if (error.kind () != StoreError::Kind::changed)
                return fail (error.what ());
            fail (error.what ());
            m_schedule.clear ();
            m_in_conflict = true;
            return Event::conflict;
        }
        catch (const std::exception& error)
        {
            return fail (error.what ());
        }
        update_pending ();
        if (!m_pending)
            m_schedule.clear ();
        return Event::finished;
    }

    if (!m_schedule.is_due (now))
        return Event::none;

    m_schedule.clear ();
    m_in_conflict = false;
    auto replace = std::exchange (m_replace, false);
    update_pending ();
    if (!m_pending)
        return Event::finished;
    try
    {
        m_transfer = std::async (std::launch::async, m_sync.prepare_push (replace));
    }
    catch (const std::exception& error)
    {
        return fail (error.what ());
    }
    return Event::started;
}

} // namespace gnc::cloud
