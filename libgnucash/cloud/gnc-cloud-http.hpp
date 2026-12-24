/********************************************************************\
 * gnc-cloud-http.hpp -- What the cloud services' clients share.    *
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

#ifndef GNC_CLOUD_HTTP_HPP
#define GNC_CLOUD_HTTP_HPP

#include <string>
#include <utility>
#include <vector>

#include <curl/curl.h>

namespace gnc::cloud::http
{

using Fields = std::vector<std::pair<std::string, std::string>>;

struct Response
{
    long status {};
    std::string body;
};

/** Call once before using libcurl. It may be called again. */
void init ();

/** Check that a web address uses HTTPS, or is on this computer, and has no user name. Throws StoreError.
 *
 *  @param base_only If true, it must have no path, and the result is only its scheme, host and port.
 *  Otherwise the result is the whole address. */
std::string checked_url (const std::string& url, bool base_only);

/** The options that every request uses: its address, the protocol allowed, the time limits, and the
 *  certificates to trust.
 *
 *  @param error A buffer of CURL_ERROR_SIZE for the reason for a failure.
 *  @param slow_seconds Give up after this long with nothing sent or received. */
void set_common_options (CURL* curl, const std::string& url, char* error, long slow_seconds);

/** Send fields as a form, and return the answer. Throws StoreError (unreachable) if there is none. The
 *  fields and answer are never logged, since they can hold sign-ins. */
Response post_form (const std::string& url, const Fields& fields);

/** The content of the first such element in an XML answer, which is simple enough for the services'
 *  answers. */
std::string xml_element (const std::string& xml, const std::string& name);

} // namespace gnc::cloud::http

#endif
