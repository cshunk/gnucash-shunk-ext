/********************************************************************\
 * gnc-categorize-messages.hpp -- Formatting translated messages,   *
 *                                inside the categorize library.    *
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

#ifndef GNC_CATEGORIZE_MESSAGES_HPP
#define GNC_CATEGORIZE_MESSAGES_HPP

#include <cstdarg>
#include <memory>
#include <string>

#include <glib.h>

namespace gnc::categorize
{

/** printf-style formatting, for translated texts whose words translators may reorder. */
inline std::string
vmessage (const char* format, va_list args)
{
    std::unique_ptr<char, decltype (&g_free)> text {g_strdup_vprintf (format, args), g_free};
    return text.get ();
}

inline std::string
message (const char* format, ...) G_GNUC_PRINTF (1, 2);

inline std::string
message (const char* format, ...)
{
    va_list args;
    va_start (args, format);
    auto text = vmessage (format, args);
    va_end (args);
    return text;
}

} // namespace gnc::categorize

#endif
