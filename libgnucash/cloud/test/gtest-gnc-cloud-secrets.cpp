/********************************************************************\
 * gtest-gnc-cloud-secrets.cpp -- Tests for keeping secrets.       *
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


/* These use the real credential storage, with a made-up name and secret that are removed again. */

#include <gtest/gtest.h>

#include <glib.h>

#include "gnc-cloud-secrets.hpp"

using namespace gnc::cloud;

TEST (CloudSecrets, are_stored_replaced_found_and_removed)
{
    std::string name = "test-" + std::to_string (g_random_int ());
    try
    {
        EXPECT_FALSE (secrets::find (name));
    }
    catch (const SecretsError& error)
    {
        GTEST_SKIP () << error.what ();
    }

    /* Not plain text: any byte must survive. */
    std::string secret {"pa\xc3\xa9ss/+= \x01 word"};
    secrets::store (name, secret);
    EXPECT_EQ (secrets::find (name), secret);
    secrets::store (name, "second");
    EXPECT_EQ (secrets::find (name), "second");
    EXPECT_FALSE (secrets::find (name + "-other"));

    secrets::remove (name);
    EXPECT_FALSE (secrets::find (name));
    EXPECT_NO_THROW (secrets::remove (name));
}
