/********************************************************************\
 * gnc-cloud-s3-store.hpp -- Keeps book files in an S3 bucket.     *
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

#ifndef GNC_CLOUD_S3_STORE_HPP
#define GNC_CLOUD_S3_STORE_HPP

#include <chrono>
#include <functional>
#include <string>

#include "gnc-cloud-store.hpp"

namespace gnc::cloud
{

struct S3Settings
{
    /** Such as "https://s3.us-east-1.amazonaws.com". It must be HTTPS, except on this computer. */
    std::string endpoint;
    std::string region;
    std::string bucket;
    /** The folder in the bucket, or empty to use the top level. */
    std::string folder;
    /** How long to wait before the first retry. Each later one waits twice as long. */
    std::chrono::milliseconds retry_delay {1000};
};

struct S3Credentials
{
    std::string key_id;
    std::string secret;
    /** Only for temporary credentials. */
    std::string session_token;
};

/** Book files in a folder of an S3 bucket, on Amazon S3 or a compatible service.
 *
 *  An object's ETag is its version id. Conditional requests make the store refuse to replace a version
 *  other than the expected one. A checksum is kept in each object's metadata, because the ETag isn't
 *  always one.
 */
class S3Store : public Store
{
public:
    /** Called before each request, perhaps in another thread. It may throw StoreError. */
    using CredentialSource = std::function<S3Credentials()>;

    /** Throws StoreError if the settings can't be used. */
    S3Store (S3Settings settings, CredentialSource credentials);

    std::string identity () const override;
    std::vector<StoredFile> list () override;
    std::optional<Version> current (const std::string& name) override;
    Version download (const std::string& name, const std::filesystem::path& dest) override;
    void archive (const std::string& name, const std::string& history_name,
                  const std::string& expected) override;
    Version upload (const std::string& name, const std::filesystem::path& source,
                    const std::optional<std::string>& expected) override;

private:
    struct Request;
    struct Response;

    std::string object_path (const std::string& name) const;
    Response send_once (const Request& request) const;
    Response send (const Request& request) const;
    [[noreturn]] void fail (const Response& response) const;

    S3Settings m_settings;
    CredentialSource m_credentials;
};

} // namespace gnc::cloud

#endif
