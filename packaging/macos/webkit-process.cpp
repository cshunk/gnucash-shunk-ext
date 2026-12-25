/* Written 2026-12-24 for gnucash-shunk-ext.
 *
 * WebKit, which draws the reports, runs two helper programs. The prebuilt libraries don't include
 * them, but each only calls a function that is in the library. Compile this once for each:
 * WebKitWebProcess with -DPROCESS_MAIN=WebProcessMain, WebKitNetworkProcess with NetworkProcessMain.
 *
 * WebKit's JavaScript compiler crashes here on macOS 27, because it can't write to the memory for
 * its code, so turn it off. Reports use little JavaScript, and it still runs.
 *
 * This program is free software; you can redistribute it and/or modify it under the terms of the
 * GNU General Public License as published by the Free Software Foundation; either version 2 of
 * the License, or (at your option) any later version.
 */
#include <stdlib.h>

namespace WebKit
{
int PROCESS_MAIN (int argc, char** argv);
}

int
main (int argc, char** argv)
{
    setenv ("JSC_useJIT", "0", 0);
    return WebKit::PROCESS_MAIN (argc, argv);
}
