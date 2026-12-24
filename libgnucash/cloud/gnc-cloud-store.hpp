/********************************************************************\
 * gnc-cloud-store.hpp -- Interface to a place in the cloud that holds a book file.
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

#ifndef GNC_CLOUD_STORE_HPP
#define GNC_CLOUD_STORE_HPP

#include <ctime>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace gnc::cloud
{

/** One version of a file in a store. */
struct Version
{
    /** Identifies the version. The store chooses the form; it must change whenever the file does. */
    std::string id;
    /** MD5 checksum of the content, in lower-case hexadecimal, or empty if the store has none. */
    std::string md5;
    /** When the file was last changed, in seconds since 1970 UTC. */
    std::time_t modified {};
};

/** A file in a store, as a list of them gives it. */
struct StoredFile
{
    std::string name;
    std::time_t modified {};
    std::uintmax_t size {};
};

class StoreError : public std::runtime_error
{
public:
    enum class Kind
    {
        unreachable,    ///< No network, or the service is not answering.
        not_signed_in,  ///< The user has to sign in (again).
        failed,         ///< The store refused the request, or gave a wrong answer.
        changed,        ///< The store's version isn't the one that was to be replaced.
    };

    StoreError (Kind kind, const std::string& message)
        : std::runtime_error {message}, m_kind {kind} {}
    Kind kind () const noexcept { return m_kind; }

private:
    Kind m_kind;
};

/** A folder in the cloud that holds book files, and a history of their earlier versions.
 *
 *  Every function except identity() may throw StoreError. File names are UTF-8.
 */
class Store
{
public:
    virtual ~Store () = default;

    /** Identifies the store, including the account and folder, so that what is known about a file in
     *  one store is not applied to another. */
    virtual std::string identity () const = 0;

    /** The files in the store's folder, sorted by name. The history folder isn't included. */
    virtual std::vector<StoredFile> list () = 0;

    /** The file's current version, or nullopt if the store doesn't have the file. */
    virtual std::optional<Version> current (const std::string& name) = 0;

    /** Write the file's current content to dest, replacing it, and return the version written. */
    virtual Version download (const std::string& name, const std::filesystem::path& dest) = 0;

    /** Copy the file's current version into the history folder as history_name. It must never replace
     *  another file there: if the name is taken, the store changes it.
     *
     *  @param expected The id of the version to copy. If it isn't current, throw Kind::changed. */
    virtual void archive (const std::string& name, const std::string& history_name,
                          const std::string& expected) = 0;

    /** Make source's content the file's current version, and return that version. If this fails, the
     *  previous version must still be current.
     *
     *  @param expected The id of the version to replace, or nullopt if there must be none. If that
     *  isn't so, throw Kind::changed. */
    virtual Version upload (const std::string& name, const std::filesystem::path& source,
                            const std::optional<std::string>& expected) = 0;
};

} // namespace gnc::cloud

#endif
