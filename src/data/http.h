// SPDX-FileCopyrightText: 2026 ShelfCast contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <cstddef>
#include <functional>
#include <map>
#include <string>

namespace sc::data {

// A completed HTTP response.
//
// Header names are stored as the server sent them; use header_value() for a
// case-insensitive lookup.
struct HttpResponse {
    int status = 0;
    std::map<std::string, std::string> headers;
    std::string body;
    std::string error;
};

// Case-insensitive header lookup (returns def when absent).
std::string header_value(const HttpResponse& res, const std::string& name,
                         const std::string& def = "");

// A minimal HTTP/1.1 client over plain TCP sockets.
//
// The LAN path is plain HTTP only (no TLS on the device), so this is a
// hand-rolled client rather than a library: it speaks just enough HTTP/1.1
// for Audiobookshelf and shelfcast-streamd.
class Http {
public:
    // Socket read/write timeout in seconds.
    static constexpr int kSocketTimeoutSeconds = 30;

    // Performs a GET and buffers the whole body.
    // `bearer` is sent as "Authorization: Bearer <token>" when non-empty.
    // The token is never logged or echoed back.
    HttpResponse get(const std::string& url, const std::string& bearer = "");

    // Streaming variant: the callback receives body chunks as they arrive.
    // Returning false from the callback aborts the transfer (and makes this
    // function return false with an error).
    // Handles both Content-Length and Transfer-Encoding: chunked bodies.
    bool get_streaming(const std::string& url, const std::string& bearer,
                       const std::function<bool(const char*, size_t)>& on_chunk,
                       int* status, std::string* error);

    // Percent-encodes a string for use in a URL query component.
    // Unreserved characters (A-Z a-z 0-9 - _ . ~) pass through; a space
    // becomes %20 (never '+').
    static std::string url_encode(const std::string& s);

    // --- header parsing helpers (exposed for testing) --------------------

    // "HTTP/1.1 200 OK" -> 200. Returns 0 when the line is not a status line.
    static int parse_status_line(const std::string& line);
    // "Content-Length: 42\r\n" -> 42. Returns 0 when absent or malformed.
    static unsigned long long parse_content_length(const std::string& header_line);
    // True when the header line declares a chunked transfer encoding.
    static bool is_chunked(const std::string& header_line);

    // --- URL parsing ------------------------------------------------------

    struct Url {
        std::string scheme;
        std::string host;
        int port = 80;
        std::string path = "/";  // includes the query string
    };

    // Splits "http://host[:port][/path][?query]" into its parts.
    // Only the http scheme is accepted; https is rejected because the device
    // has no TLS stack.
    static bool parse_url(const std::string& url, Url* out, std::string* error);
};

} // namespace sc::data
