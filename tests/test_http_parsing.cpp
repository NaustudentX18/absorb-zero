#include "data/http.h"

#include <cassert>
#include <string>

int main() {
    using sc::data::Http;
    // Real headers observed from ABS 2.37.1.
    assert(Http::parse_status_line("HTTP/1.1 200 OK") == 200);
    assert(Http::parse_status_line("HTTP/1.1 206 Partial Content") == 206);
    assert(Http::parse_status_line("HTTP/1.1 401 Unauthorized") == 401);
    assert(Http::parse_content_length("Content-Length: 864664702\r\n") == 864664702u);
    assert(Http::parse_content_length("content-length:   42\r\n") == 42u);
    assert(Http::is_chunked("Transfer-Encoding: chunked\r\n"));
    assert(Http::url_encode("a b&c=d") == "a%20b%26c%3Dd");
    assert(Http::url_encode("Sebastian Mallaby - The Infinity Machine.m4b")
           == "Sebastian%20Mallaby%20-%20The%20Infinity%20Machine.m4b");

    // --- Additional coverage -------------------------------------------

    // Malformed status lines yield 0 rather than a bogus code.
    assert(Http::parse_status_line("garbage") == 0);
    assert(Http::parse_status_line("HTTP/1.1") == 0);
    assert(Http::parse_status_line("HTTP/1.1 abc OK") == 0);
    assert(Http::parse_status_line("HTTP/1.1 20x OK") == 0);

    // Content-Length parsing is strict about the header name and the value.
    assert(Http::parse_content_length("Content-Type: application/json\r\n") == 0u);
    assert(Http::parse_content_length("Content-Length: abc\r\n") == 0u);
    assert(Http::parse_content_length("no-colon-here") == 0u);

    // Chunked detection is case-insensitive and tolerates a value list.
    assert(Http::is_chunked("transfer-encoding: Chunked\r\n"));
    assert(Http::is_chunked("Transfer-Encoding: gzip, chunked\r\n"));
    assert(!Http::is_chunked("Transfer-Encoding: gzip\r\n"));
    assert(!Http::is_chunked("Content-Length: 10\r\n"));

    // Percent-encoding leaves unreserved characters alone.
    assert(Http::url_encode("abcXYZ019-_.~") == "abcXYZ019-_.~");
    assert(Http::url_encode("/") == "%2F");
    assert(Http::url_encode("a+b") == "a%2Bb");

    // URL splitting: host, port, path and query.
    sc::data::Http::Url url;
    std::string err;
    assert(Http::parse_url("http://192.168.4.219:13378/api/libraries", &url, &err));
    assert(url.host == "192.168.4.219");
    assert(url.port == 13378);
    assert(url.path == "/api/libraries");

    // Default port is 80 and the path defaults to "/".
    assert(Http::parse_url("http://audiobooks.lan/", &url, &err));
    assert(url.host == "audiobooks.lan");
    assert(url.port == 80);
    assert(url.path == "/");
    assert(Http::parse_url("http://audiobooks.lan", &url, &err));
    assert(url.path == "/");

    // The query string stays part of the request target.
    assert(Http::parse_url("http://192.168.4.219:13380/stream?token=abc123", &url, &err));
    assert(url.path == "/stream?token=abc123");
    assert(url.port == 13380);

    // https is rejected: the device has no TLS stack.
    assert(!Http::parse_url("https://192.168.4.219/api", &url, &err));
    assert(!err.empty());
    assert(!Http::parse_url("not a url", &url, &err));
    assert(!Http::parse_url("", &url, &err));

    // A failed request reports an error instead of throwing or crashing.
    sc::data::Http http;
    const auto res = http.get("http://127.0.0.1:1/api/libraries");
    assert(res.status == 0);
    assert(!res.error.empty());

    // Header lookup is case-insensitive regardless of how the server spelled
    // the name.
    sc::data::HttpResponse hr;
    hr.headers["Content-Type"] = "application/json";
    assert(sc::data::header_value(hr, "content-type") == "application/json");
    assert(sc::data::header_value(hr, "Content-Type") == "application/json");
    assert(sc::data::header_value(hr, "CONTENT-TYPE") == "application/json");
    assert(sc::data::header_value(hr, "missing", "fallback") == "fallback");

    // Streaming reports the same failure through its out-parameters.
    int status = 0;
    std::string serr;
    const bool ok = http.get_streaming("http://127.0.0.1:1/api/libraries", "",
                                       [](const char*, size_t) { return true; }, &status, &serr);
    assert(!ok);
    assert(!serr.empty());

    return 0;
}
