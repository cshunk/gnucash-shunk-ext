/********************************************************************\
 * import-ask.cpp -- Running the outside program that suggests      *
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

#include <config.h>

#include "import-ask.hpp"

#include <gio/gio.h>
#include <glib/gi18n.h>
#include <glib/gstdio.h>

#include <cctype>
#include <utility>

#include "qoflog.h"

static QofLogModule log_module = "gnc.import";

std::optional<std::vector<std::string>>
command_words (const std::string& command)
{
#ifdef G_OS_WIN32
    std::vector<std::string> words;
    std::string word;
    bool in_word = false, quoted = false;
    for (char c : command)
    {
        if (c == '"')
        {
            quoted = !quoted;
            in_word = true;
        }
        else if (!quoted && std::isspace (static_cast<unsigned char>(c)))
        {
            if (in_word)
                words.push_back (std::exchange (word, {}));
            in_word = false;
        }
        else
        {
            word += c;
            in_word = true;
        }
    }
    if (quoted)
        return std::nullopt;
    if (in_word)
        words.push_back (word);
    if (words.empty ())
        return std::nullopt;
    return words;
#else
    gint argc = 0;
    gchar **argv = nullptr;
    if (!g_shell_parse_argv (command.c_str (), &argc, &argv, nullptr))
        return std::nullopt;
    std::vector<std::string> words (argv, argv + argc);
    g_strfreev (argv);
    return words;
#endif
}

/* The state outlives the job while the program is being stopped: it is freed when the job is gone
 * and no callback is still waiting. */
struct AskJob::State
{
    Done done;
    GSubprocess *process = nullptr;
    GCancellable *cancellable = g_cancellable_new ();
    gchar *folder = nullptr;
    guint timer = 0;
    bool timed_out = false;
    bool stopped = false;
    bool job_alive = true;
    bool pending = false;

    ~State ()
    {
        if (timer)
            g_source_remove (timer);
        g_clear_object (&process);
        g_clear_object (&cancellable);
        if (folder)
        {
            // Empty unless the program left files there, and then they are left alone.
            g_rmdir (folder);
            g_free (folder);
        }
    }

    void kill ()
    {
        if (!process || !pending)
            return;
#ifdef G_OS_WIN32
        // Ending cmd.exe alone would leave the programs it started, still holding the pipes.
        if (auto pid = g_subprocess_get_identifier (process))
        {
            gchar *taskkill = g_strdup_printf ("taskkill /T /F /PID %s", pid);
            g_spawn_command_line_async (taskkill, nullptr);
            g_free (taskkill);
        }
#endif
        g_subprocess_force_exit (process);
        g_cancellable_cancel (cancellable);
    }

    /** Reports the result unless the job is gone, and frees the state if so. */
    static void finish (State *state, AskResult result)
    {
        state->pending = false;
        if (state->timer)
        {
            g_source_remove (state->timer);
            state->timer = 0;
        }
        if (!state->job_alive)
        {
            delete state;
            return;
        }
        // done may destroy the job, and the state with it: nothing of the state is used after.
        auto done = std::exchange (state->done, {});
        if (done)
            done (std::move (result));
    }
};

using State = AskJob::State;

static void
communicated (GObject *source, GAsyncResult *res, gpointer data)
{
    auto state = static_cast<State*>(data);
    gchar *out = nullptr;
    GError *error = nullptr;
    bool ok = g_subprocess_communicate_utf8_finish (G_SUBPROCESS (source), res, &out, nullptr, &error);

    AskResult result;
    if (state->stopped || !state->job_alive)
        result.stopped = true;
    else if (state->timed_out)
        result.problem = _("The program took too long, and was stopped.");
    else if (!ok)
        result.problem = error ? error->message : _("The program could not be run.");
    else if (!g_subprocess_get_if_exited (state->process))
        result.problem = _("The program stopped unexpectedly.");
    else if (auto status = g_subprocess_get_exit_status (state->process))
    {
        gchar *text = g_strdup_printf (_("The program ended with exit code %d."), status);
        result.problem = text;
        g_free (text);
    }
    else
        result.output = out ? out : "";

    if (error)
    {
        DEBUG ("asking ended: %s", error->message);
        g_error_free (error);
    }
    g_free (out);
    State::finish (state, std::move (result));
}

static gboolean
time_is_up (gpointer data)
{
    auto state = static_cast<State*>(data);
    state->timer = 0;
    state->timed_out = true;
    state->kill ();
    return G_SOURCE_REMOVE;
}

/** Reports a problem from the main loop, never from inside the constructor. */
static void
fail_later (State *state, std::string problem)
{
    state->pending = true;
    auto data = new std::pair<State*, std::string> (state, std::move (problem));
    g_idle_add ([](gpointer p) -> gboolean
                {
                    auto pair = static_cast<std::pair<State*, std::string>*>(p);
                    AskResult result;
                    result.problem = std::move (pair->second);
                    auto state = pair->first;
                    delete pair;
                    State::finish (state, std::move (result));
                    return G_SOURCE_REMOVE;
                }, data);
}

AskJob::AskJob (const std::string& command, const std::string& input, unsigned seconds, Done done)
    : m_state (new State)
{
    m_state->done = std::move (done);

    auto words = command_words (command);
    if (!words)
    {
        fail_later (m_state, _("The program's command line could not be read."));
        return;
    }

    GError *error = nullptr;
    m_state->folder = g_dir_make_tmp ("gnc-ask-XXXXXX", &error);
    if (!m_state->folder)
    {
        std::string problem = error->message;
        g_error_free (error);
        fail_later (m_state, problem);
        return;
    }

    std::vector<const gchar*> argv;
    for (auto& word : *words)
        argv.push_back (word.c_str ());
    argv.push_back (nullptr);

    auto launcher = g_subprocess_launcher_new (static_cast<GSubprocessFlags>(
        G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE));
    g_subprocess_launcher_set_cwd (launcher, m_state->folder);
    m_state->process = g_subprocess_launcher_spawnv (launcher, argv.data (), &error);
    g_object_unref (launcher);
    if (!m_state->process)
    {
        gchar *text = g_strdup_printf (_("The program could not be started: %s"), error->message);
        std::string problem = text;
        g_free (text);
        g_error_free (error);
        fail_later (m_state, problem);
        return;
    }

    m_state->pending = true;
    m_state->timer = g_timeout_add_seconds (seconds, time_is_up, m_state);
    g_subprocess_communicate_utf8_async (m_state->process, input.c_str (), m_state->cancellable,
                                         communicated, m_state);
}

AskJob::~AskJob ()
{
    m_state->job_alive = false;
    m_state->done = {};
    if (m_state->pending)
        m_state->kill ();   // the waiting callback frees the state
    else
        delete m_state;
}

void
AskJob::stop ()
{
    m_state->stopped = true;
    m_state->kill ();
}