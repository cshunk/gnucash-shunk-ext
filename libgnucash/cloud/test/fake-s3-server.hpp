/********************************************************************\
 * fake-s3-server.hpp -- A small imitation of S3 for testing.      *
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

#ifndef GNC_CLOUD_FAKE_S3_SERVER_HPP
#define GNC_CLOUD_FAKE_S3_SERVER_HPP

#include <algorithm>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include <gio/gio.h>

/** Answers on a free port of this computer, and keeps objects in memory. It understands only what
 *  S3Store sends, and doesn't check signatures. */
class FakeS3Server
{
public:
    struct Request
    {
        std::string method;
        std::string path;       ///< As sent, encoded.
        std::map<std::string, std::string> headers;     ///< With names in lower case.
        std::string body;

        std::string header (const std::string& name) const
        {
            auto it = headers.find (name);
            return it == headers.end () ? "" : it->second;
        }
    };

    struct Answer
    {
        int status {200};
        std::map<std::string, std::string> headers {};
        std::string body {};
        bool cut_short {};      ///< Promise more content than is sent.
    };

    FakeS3Server ()
    {
        /* Its own main context, so that it never takes the one that GTK's dialogs need. */
        m_context = g_main_context_new ();
        g_main_context_push_thread_default (m_context);
        m_service = g_threaded_socket_service_new (4);
        auto address = g_inet_socket_address_new_from_string ("127.0.0.1", 0);
        GSocketAddress *actual = nullptr;
        g_socket_listener_add_address (G_SOCKET_LISTENER (m_service), address, G_SOCKET_TYPE_STREAM,
                                       G_SOCKET_PROTOCOL_TCP, nullptr, &actual, nullptr);
        port = g_inet_socket_address_get_port (G_INET_SOCKET_ADDRESS (actual));
        g_object_unref (address);
        g_object_unref (actual);
        g_signal_connect (m_service, "run", G_CALLBACK (run), this);
        g_socket_service_start (m_service);
        g_main_context_pop_thread_default (m_context);

        /* The service accepts connections in that context, so it needs a thread to run it. */
        m_loop = g_main_loop_new (m_context, FALSE);
        m_thread = g_thread_new ("fake-s3", [] (gpointer loop) -> gpointer
        {
            auto main_loop = static_cast<GMainLoop*> (loop);
            g_main_context_push_thread_default (g_main_loop_get_context (main_loop));
            g_main_loop_run (main_loop);
            g_main_context_pop_thread_default (g_main_loop_get_context (main_loop));
            return nullptr;
        }, m_loop);
    }

    ~FakeS3Server ()
    {
        g_socket_service_stop (m_service);
        g_socket_listener_close (G_SOCKET_LISTENER (m_service));
        while (!g_main_loop_is_running (m_loop))
            g_usleep (1000);
        g_main_loop_quit (m_loop);
        g_thread_join (m_thread);
        g_main_loop_unref (m_loop);
        g_object_unref (m_service);
        g_main_context_unref (m_context);
    }

    FakeS3Server (const FakeS3Server&) = delete;
    FakeS3Server& operator= (const FakeS3Server&) = delete;

    std::string endpoint () const { return "http://127.0.0.1:" + std::to_string (port); }

    static Answer error (int status, const std::string& code)
    {
        return {status, {}, "<?xml version=\"1.0\"?>\n<Error><Code>" + code +
                "</Code><Message>About " + code + "</Message></Error>"};
    }

    int port {};
    /** If set, called first. It can give the answer in place of the usual one. */
    std::function<std::optional<Answer> (const Request&)> intercept;
    std::vector<Request> requests;

private:
    struct Object
    {
        std::string content, etag, md5;
    };

    static std::string decode (const std::string& path)
    {
        auto text = g_uri_unescape_string (path.c_str (), nullptr);
        std::string result {text ? text : ""};
        g_free (text);
        return result;
    }

    Answer answer (const Request& request)
    {
        std::lock_guard lock {m_mutex};
        requests.push_back (request);
        if (intercept)
            if (auto result = intercept (request))
                return *result;

        if (auto query = request.path.find ('?'); query != request.path.npos)
            return list (request.path.substr (0, query), request.path.substr (query + 1));
        auto path = decode (request.path);
        if (!path.starts_with ("/test-bucket/"))
            return error (404, "NoSuchBucket");
        auto it = m_objects.find (path);
        auto exists = it != m_objects.end ();

        if (request.method == "PUT")
        {
            if (request.header ("if-none-match") == "*" && exists)
                return error (412, "PreconditionFailed");
            if (auto match = request.header ("if-match"); !match.empty ())
            {
                if (!exists)
                    return error (404, "NoSuchKey");
                if (match != it->second.etag)
                    return error (412, "PreconditionFailed");
            }
            auto etag = "\"etag-" + std::to_string (++m_count) + "\"";
            if (auto from = request.header ("x-amz-copy-source"); !from.empty ())
            {
                auto source = m_objects.find (decode (from));
                if (source == m_objects.end ())
                    return error (404, "NoSuchKey");
                if (request.header ("x-amz-copy-source-if-match") != source->second.etag)
                    return error (412, "PreconditionFailed");
                m_objects[path] = {source->second.content, etag, source->second.md5};
                return {200, {}, "<CopyObjectResult><ETag>" + etag + "</ETag></CopyObjectResult>"};
            }
            m_objects[path] = {request.body, etag, request.header ("x-amz-meta-gnc-md5")};
            return {200, {{"ETag", etag}}};
        }
        if (!exists)
            return error (404, "NoSuchKey");
        return {200, {{"ETag", it->second.etag}, {"x-amz-meta-gnc-md5", it->second.md5},
                      {"Last-Modified", "Fri, 01 Jan 2027 00:00:00 GMT"}}, it->second.content};
    }

    /* ListObjectsV2, with what S3Store asks for: a delimiter, keys encoded, and pages. */
    Answer list (const std::string& path, const std::string& query)
    {
        if (path != "/test-bucket")
            return error (404, "NoSuchBucket");
        std::map<std::string, std::string> params;
        size_t start = 0;
        while (start <= query.size ())
        {
            auto end = std::min (query.find ('&', start), query.size ());
            auto field = query.substr (start, end - start);
            auto equals = field.find ('=');
            params[field.substr (0, equals)] = equals == field.npos ? "" : decode (field.substr (equals + 1));
            start = end + 1;
        }
        if (params["list-type"] != "2" || params["delimiter"] != "/" || params["encoding-type"] != "url")
            return error (400, "InvalidArgument");
        auto prefix = "/test-bucket/" + params["prefix"];
        auto max_keys = std::stoul (params["max-keys"].empty () ? "1000" : params["max-keys"]);
        auto& after = params["continuation-token"];

        std::string contents, next;
        size_t count = 0;
        for (const auto& [key, object] : m_objects)
        {
            if (!key.starts_with (prefix) || key.find ('/', prefix.size ()) != key.npos ||
                (!after.empty () && key <= after))
                continue;
            if (count++ == max_keys)
                break;
            next = key;
            auto escaped = g_uri_escape_string (key.substr (13).c_str (), "/ ", FALSE);
            std::string encoded {escaped};
            /* As S3 does it. */
            std::replace (encoded.begin (), encoded.end (), ' ', '+');
            contents += "<Contents><Key>" + encoded + "</Key><LastModified>"
                "2027-01-01T00:00:00.000Z</LastModified><ETag>" + object.etag + "</ETag><Size>" +
                std::to_string (object.content.size ()) + "</Size></Contents>";
            g_free (escaped);
        }
        auto truncated = count > max_keys;
        return {200, {}, "<?xml version=\"1.0\"?>\n<ListBucketResult><Name>test-bucket</Name>" + contents +
                "<IsTruncated>" + (truncated ? "true" : "false") + "</IsTruncated>" +
                (truncated ? "<NextContinuationToken>" + next + "</NextContinuationToken>" : "") +
                "</ListBucketResult>"};
    }

    static gboolean run (GThreadedSocketService*, GSocketConnection* connection, GObject*, gpointer data)
    {
        auto in = g_data_input_stream_new (g_io_stream_get_input_stream (G_IO_STREAM (connection)));
        auto out = g_io_stream_get_output_stream (G_IO_STREAM (connection));
        g_data_input_stream_set_newline_type (in, G_DATA_STREAM_NEWLINE_TYPE_CR_LF);
        auto send = [out] (const std::string& text)
        {
            g_output_stream_write_all (out, text.data (), text.size (), nullptr, nullptr, nullptr);
        };
        auto read_line = [in] () -> std::string
        {
            auto text = g_data_input_stream_read_line (in, nullptr, nullptr, nullptr);
            std::string result {text ? text : ""};
            g_free (text);
            return result;
        };

        Request request;
        auto start = read_line ();
        auto space = start.find (' '), end = start.rfind (' ');
        if (space != start.npos && end > space)
        {
            request.method = start.substr (0, space);
            request.path = start.substr (space + 1, end - space - 1);
            for (auto line = read_line (); !line.empty (); line = read_line ())
            {
                auto colon = line.find (':');
                if (colon == line.npos)
                    continue;
                auto name = line.substr (0, colon);
                std::transform (name.begin (), name.end (), name.begin (), g_ascii_tolower);
                auto first = line.find_first_not_of (' ', colon + 1);
                request.headers[name] = first == line.npos ? "" : line.substr (first);
            }
            if (!request.header ("expect").empty ())
                send ("HTTP/1.1 100 Continue\r\n\r\n");
            if (auto length = request.header ("content-length"); !length.empty ())
            {
                request.body.resize (std::stoul (length));
                g_input_stream_read_all (G_INPUT_STREAM (in), request.body.data (),
                                         request.body.size (), nullptr, nullptr, nullptr);
            }

            auto answer = static_cast<FakeS3Server*> (data)->answer (request);
            auto head = "HTTP/1.1 " + std::to_string (answer.status) + " Status\r\n";
            for (const auto& [name, value] : answer.headers)
                head += name + ": " + value + "\r\n";
            auto length = answer.body.size () + (answer.cut_short ? 10 : 0);
            head += "Content-Length: " + std::to_string (length) + "\r\nConnection: close\r\n\r\n";
            send (request.method == "HEAD" ? head : head + answer.body);
        }
        g_object_unref (in);
        g_io_stream_close (G_IO_STREAM (connection), nullptr, nullptr);
        return TRUE;
    }

    GMainContext *m_context;
    GSocketService *m_service;
    GMainLoop *m_loop;
    GThread *m_thread;
    std::mutex m_mutex;
    std::map<std::string, Object> m_objects;
    int m_count {};
};

#endif
