/********************************************************************\
 * gnc-cloud-secrets.hpp -- Keeps secrets in the system's credential *
 * storage.                                                         *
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


#ifndef GNC_CLOUD_SECRETS_HPP
#define GNC_CLOUD_SECRETS_HPP

#include <optional>
#include <stdexcept>
#include <string>

namespace gnc::cloud
{

/** The credential storage can't be used, or doesn't exist on this system. */
class SecretsError : public std::runtime_error
{
public:
    using std::runtime_error::runtime_error;
};

/** Secrets for cloud saving, kept in the operating system's credential storage and nowhere else:
 *  Credential Manager on Windows, Keychain on macOS, and the Secret Service (libsecret) on Linux.
 *  Each has a name, such as "s3-secret:<key id>". These throw SecretsError on failure. */
namespace secrets
{

void store (const std::string& name, const std::string& secret);
/** The secret, or nullopt if there is none of that name. */
std::optional<std::string> find (const std::string& name);
/** Remove the secret, if there is one. */
void remove (const std::string& name);

} // namespace secrets

} // namespace gnc::cloud

#endif
