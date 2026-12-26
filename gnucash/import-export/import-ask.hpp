/********************************************************************\
 * import-ask.hpp -- Running the outside program that suggests      *
 *                   categories, in the background.                 *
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

#ifndef IMPORT_ASK_HPP
#define IMPORT_ASK_HPP

#include <functional>
#include <optional>
#include <string>
#include <vector>

/** The words of a command line. On Windows only double quotes group words, so that backslashes in
 *  paths stay as they are; elsewhere the shell's rules apply. Nothing if it can't be read. */
std::optional<std::vector<std::string>> command_words (const std::string& command);

/** How the program ended. */
struct AskResult
{
    /** Its standard output, if it ran to the end and exited with 0. */
    std::optional<std::string> output;
    /** Otherwise why not, translated. */
    std::string problem;
    /** Stopped by the user (stop, or the job was destroyed). */
    bool stopped = false;
};

/** Runs a program in a new, empty temporary folder, writes the input to its standard input, and
 *  reads its standard output, without blocking GnuCash's window. It is stopped after `seconds`, or
 *  when stop is called or the job destroyed. done is called once, from GTK's main loop, unless the
 *  job was destroyed first. */
class AskJob
{
public:
    using Done = std::function<void (AskResult)>;

    AskJob (const std::string& command, const std::string& input, unsigned seconds, Done done);
    ~AskJob ();
    AskJob (const AskJob&) = delete;
    AskJob& operator= (const AskJob&) = delete;

    void stop ();

    /** Private to import-ask.cpp. */
    struct State;

private:
    State* m_state;
};

#endif
