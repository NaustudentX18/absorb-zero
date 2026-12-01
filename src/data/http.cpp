// SPDX-FileCopyrightText: 2026 Absorb Zero contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "http.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/types.h>
#include <unistd.h>

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace az::data {
namespace {

constexpr size_t kMaxHeaderLine = 8192;
constexpr size_t kMaxHeaderCount = 128;
// Upper bound for a buffered (non-streaming) body, keeping the process well
// inside the 64 MB RSS budget (G11).
constexpr size_t kMaxBufferedBody = 8u * 1024u * 1024u;
constexpr size_t kReadChunk = 16384;

std::string to_lower(std::string s) {
    for (char& c : s) {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return s;
}

// Trims surrounding whitespace. CR and LF are included because header lines
// handed to the public helpers still carry their trailing "\r\n".
std::string trim(const std::string& s) {
    size_t b = 0;
    size_t e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) {
        ++b;
    }
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) {
        --e;
    }
    return s.substr(b, e - b);
}

// Case-insensitive header lookup over a parsed header map.
const std::string* find_header(const std::map<std::string, std::string>& headers,
                               const std::string& name) {
    const std::string wanted = to_lower(name);
    for (const auto& kv : headers) {
        if (to_lower(kv.first) == wanted) {
            return &kv.second;
        }
    }
    return nullptr;
}

// A buffered reader over a socket: HTTP headers arrive line by line, bodies
// arrive in arbitrary pieces.
class SocketReader {
public:
    explicit SocketReader(int fd) : fd_(fd) {}

    bool read_line(std::string* out) {
        out->clear();
        for (;;) {
            const size_t nl = buffer_.find('\n', pos_);
            if (nl != std::string::npos) {
                std::string line = buffer_.substr(pos_, nl - pos_);
                pos_ = nl + 1;
                if (!line.empty() && line.back() == '\r') {
                    line.pop_back();
                }
                *out = std::move(line);
                return true;
            }
            if (buffer_.size() - pos_ > kMaxHeaderLine) {
                return false;
            }
            if (!fill()) {
                return false;
            }
        }
    }

    // Reads exactly n bytes into dst.
    bool read_exact(char* dst, size_t n) {
        size_t got = 0;
        while (got < n) {
            if (pos_ < buffer_.size()) {
                const size_t avail = buffer_.size() - pos_;
                const size_t take = (n - got) < avail ? (n - got) : avail;
                memcpy(dst + got, buffer_.data() + pos_, take);
                pos_ += take;
                got += take;
                continue;
            }
            if (!fill()) {
                return false;
            }
        }
        return true;
    }

    // Reads whatever is available, up to max bytes.
    bool read_some(char* dst, size_t max, size_t* got) {
        *got = 0;
        if (pos_ < buffer_.size()) {
            const size_t avail = buffer_.size() - pos_;
            const size_t take = max < avail ? max : avail;
            memcpy(dst, buffer_.data() + pos_, take);
            pos_ += take;
            *got = take;
            return true;
        }
        return fill();
    }

private:
    bool fill() {
        char tmp[kReadChunk];
        const ssize_t n = ::recv(fd_, tmp, sizeof(tmp), 0);
        if (n <= 0) {
            return false;
        }
        if (pos_ > 0) {
            buffer_.erase(0, pos_);
            pos_ = 0;
        }
        buffer_.append(tmp, static_cast<size_t>(n));
        return true;
    }

    int fd_;
    std::string buffer_;
    size_t pos_ = 0;
};

bool send_all(int fd, const std::string& data) {
    size_t sent = 0;
    while (sent < data.size()) {
        const ssize_t n = ::send(fd, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return false;
        }
        if (n == 0) {
            return false;
        }
        sent += static_cast<size_t>(n);
    }
    return true;
}

// Opens a TCP connection with a bounded connect timeout.
// Returns the socket fd or -1 (with *error set).
int connect_to(const std::string& host, int port, std::string* error) {
    struct addrinfo hints;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;

    char port_str[16];
    snprintf(port_str, sizeof(port_str), "%d", port);

    struct addrinfo* res = nullptr;
    const int rc = ::getaddrinfo(host.c_str(), port_str, &hints, &res);
    if (rc != 0 || res == nullptr) {
        if (error) {
            *error = std::string("cannot resolve host: ") + gai_strerror(rc);
        }
        return -1;
    }

    int last_errno = 0;
    for (struct addrinfo* ai = res; ai != nullptr; ai = ai->ai_next) {
        const int fd = ::socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) {
            last_errno = errno;
            continue;
        }
        const int one = 1;
        ::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof(one));

        // Connect with a timeout so a dead host cannot hang the UI.
        const int flags = ::fcntl(fd, F_GETFL, 0);
        ::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
        int cr = ::connect(fd, ai->ai_addr, ai->ai_addrlen);
        if (cr != 0 && errno == EINPROGRESS) {
            struct pollfd pfd;
            pfd.fd = fd;
            pfd.events = POLLOUT;
            pfd.revents = 0;
            const int pr = ::poll(&pfd, 1, Http::kSocketTimeoutSeconds * 1000);
            if (pr > 0) {
                int soerr = 0;
                socklen_t len = sizeof(soerr);
                if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &len) == 0 && soerr == 0) {
                    cr = 0;
                } else {
                    errno = soerr ? soerr : ETIMEDOUT;
                    cr = -1;
                }
            } else {
                errno = (pr == 0) ? ETIMEDOUT : errno;
                cr = -1;
            }
        }
        ::fcntl(fd, F_SETFL, flags);
        if (cr != 0) {
            last_errno = errno;
            ::close(fd);
            continue;
        }

        // Bounded reads so a stalled server cannot wedge the caller.
        struct timeval tv;
        tv.tv_sec = Http::kSocketTimeoutSeconds;
        tv.tv_usec = 0;
        ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

        ::freeaddrinfo(res);
        return fd;
    }

    ::freeaddrinfo(res);
    if (error) {
        *error = std::string("cannot connect: ") + strerror(last_errno ? last_errno : ECONNREFUSED);
    }
    return -1;
}

struct ParsedHeaders {
    int status = 0;
    std::map<std::string, std::string> headers;
};

// Reads the status line and header block.
bool read_headers(SocketReader& reader, ParsedHeaders* out, std::string* error) {
    std::string line;
    if (!reader.read_line(&line)) {
        if (error) {
            *error = "no response from server";
        }
        return false;
    }
    out->status = Http::parse_status_line(line);
    if (out->status <= 0) {
        if (error) {
            *error = "malformed status line";
        }
        return false;
    }
    size_t count = 0;
    for (;;) {
        if (!reader.read_line(&line)) {
            if (error) {
                *error = "truncated response headers";
            }
            return false;
        }
        if (line.empty()) {
            break;
        }
        if (++count > kMaxHeaderCount) {
            if (error) {
                *error = "too many response headers";
            }
            return false;
        }
        const size_t colon = line.find(':');
        if (colon == std::string::npos) {
            continue;  // tolerate malformed header lines
        }
        // Keep the name as the server sent it; lookups are case-insensitive.
        const std::string name = trim(line.substr(0, colon));
        const std::string value = trim(line.substr(colon + 1));
        out->headers[name] = value;
    }
    return true;
}

// Streams a chunked body to the sink. Returns false on error.
bool read_chunked(SocketReader& reader, const std::function<bool(const char*, size_t)>& sink,
                  std::string* error) {
    for (;;) {
        std::string line;
        if (!reader.read_line(&line)) {
            if (error) {
                *error = "truncated chunk header";
            }
            return false;
        }
        // A chunk size may carry extensions after ';'.
        const size_t semi = line.find(';');
        if (semi != std::string::npos) {
            line = line.substr(0, semi);
        }
        line = trim(line);
        if (line.empty()) {
            continue;
        }
        char* end = nullptr;
        const unsigned long long size = strtoull(line.c_str(), &end, 16);
        if (end == line.c_str()) {
            if (error) {
                *error = "invalid chunk size";
            }
            return false;
        }
        if (size == 0) {
            // Trailer section, terminated by an empty line.
            std::string trailer;
            while (reader.read_line(&trailer)) {
                if (trailer.empty()) {
                    break;
                }
            }
            return true;
        }
        std::vector<char> buf(static_cast<size_t>(size));
        if (!reader.read_exact(buf.data(), buf.size())) {
            if (error) {
                *error = "truncated chunk body";
            }
            return false;
        }
        std::string crlf;
        if (!reader.read_line(&crlf)) {
            if (error) {
                *error = "missing chunk terminator";
            }
            return false;
        }
        if (sink && !sink(buf.data(), buf.size())) {
            if (error) {
                *error = "aborted by consumer";
            }
            return false;
        }
    }
}

// Streams a body of known length.
bool read_sized(SocketReader& reader, unsigned long long length,
                const std::function<bool(const char*, size_t)>& sink, std::string* error) {
    char buf[kReadChunk];
    unsigned long long left = length;
    while (left > 0) {
        const size_t want = left < sizeof(buf) ? static_cast<size_t>(left) : sizeof(buf);
        if (!reader.read_exact(buf, want)) {
            if (error) {
                *error = "truncated response body";
            }
            return false;
        }
        left -= want;
        if (sink && !sink(buf, want)) {
            if (error) {
                *error = "aborted by consumer";
            }
            return false;
        }
    }
    return true;
}

// Streams the body until the server closes the connection.
bool read_to_eof(SocketReader& reader, const std::function<bool(const char*, size_t)>& sink,
                 std::string* error) {
    char buf[kReadChunk];
    for (;;) {
        size_t got = 0;
        if (!reader.read_some(buf, sizeof(buf), &got)) {
            return true;  // clean EOF
        }
        if (got == 0) {
            return true;
        }
        if (sink && !sink(buf, got)) {
            if (error) {
                *error = "aborted by consumer";
            }
            return false;
        }
    }
}

// Parses a bare Content-Length value (no header name).
unsigned long long parse_content_length_value(const std::string& value) {
    if (value.empty()) {
        return 0;
    }
    for (const char c : value) {
        if (!std::isdigit(static_cast<unsigned char>(c))) {
            return 0;
        }
    }
    errno = 0;
    char* end = nullptr;
    const unsigned long long len = strtoull(value.c_str(), &end, 10);
    if (errno != 0 || end == value.c_str()) {
        return 0;
    }
    return len;
}

// True when a Transfer-Encoding value list names "chunked".
bool chunked_value(const std::string& value) {
    std::string lower = to_lower(trim(value));
    size_t start = 0;
    while (start <= lower.size()) {
        const size_t comma = lower.find(',', start);
        const std::string token =
            trim(lower.substr(start, comma == std::string::npos ? std::string::npos : comma - start));
        if (token == "chunked") {
            return true;
        }
        if (comma == std::string::npos) {
            break;
        }
        start = comma + 1;
    }
    return false;
}

// Dispatches the body according to the framing headers.
bool read_body(SocketReader& reader, const ParsedHeaders& headers,
               const std::function<bool(const char*, size_t)>& sink, std::string* error) {
    const std::string* encoding = find_header(headers.headers, "transfer-encoding");
    if (encoding != nullptr && chunked_value(*encoding)) {
        return read_chunked(reader, sink, error);
    }
    const std::string* length = find_header(headers.headers, "content-length");
    if (length != nullptr) {
        const unsigned long long len = parse_content_length_value(*length);
        if (len == 0) {
            return true;
        }
        return read_sized(reader, len, sink, error);
    }
    return read_to_eof(reader, sink, error);
}

} // namespace

std::string header_value(const HttpResponse& res, const std::string& name, const std::string& def) {
    const std::string* value = find_header(res.headers, name);
    if (value == nullptr) {
        return def;
    }
    return *value;
}

HttpResponse Http::get(const std::string& url, const std::string& bearer) {
    HttpResponse res;
    Url parsed;
    std::string err;
    if (!parse_url(url, &parsed, &err)) {
        res.error = err;
        return res;
    }

    const int fd = connect_to(parsed.host, parsed.port, &err);
    if (fd < 0) {
        res.error = err;
        return res;
    }

    std::string request = "GET " + parsed.path + " HTTP/1.1\r\n";
    request += "Host: " + parsed.host;
    if (parsed.port != 80) {
        request += ":" + std::to_string(parsed.port);
    }
    request += "\r\n";
    if (!bearer.empty()) {
        request += "Authorization: Bearer " + bearer + "\r\n";
    }
    request += "Connection: close\r\n";
    request += "Accept: */*\r\n";
    request += "\r\n";

    if (!send_all(fd, request)) {
        res.error = "failed to send request";
        ::close(fd);
        return res;
    }

    SocketReader reader(fd);
    ParsedHeaders headers;
    if (!read_headers(reader, &headers, &err)) {
        res.error = err;
        ::close(fd);
        return res;
    }
    res.status = headers.status;
    res.headers = headers.headers;

    bool overflow = false;
    const bool ok = read_body(reader, headers,
                              [&res, &overflow](const char* data, size_t len) -> bool {
                                  if (res.body.size() + len > kMaxBufferedBody) {
                                      overflow = true;
                                      return false;
                                  }
                                  res.body.append(data, len);
                                  return true;
                              },
                              &err);
    ::close(fd);
    if (!ok) {
        if (overflow) {
            res.error = "response body too large";
        } else {
            res.error = err;
        }
        res.body.clear();
    }
    return res;
}

bool Http::get_streaming(const std::string& url, const std::string& bearer,
                          const std::function<bool(const char*, size_t)>& on_chunk,
                          int* status, std::string* error) {
    if (status) {
        *status = 0;
    }
    auto fail = [&](const std::string& msg) {
        if (error) {
            *error = msg;
        }
        return false;
    };

    Url parsed;
    std::string err;
    if (!parse_url(url, &parsed, &err)) {
        return fail(err);
    }

    const int fd = connect_to(parsed.host, parsed.port, &err);
    if (fd < 0) {
        return fail(err);
    }

    std::string request = "GET " + parsed.path + " HTTP/1.1\r\n";
    request += "Host: " + parsed.host;
    if (parsed.port != 80) {
        request += ":" + std::to_string(parsed.port);
    }
    request += "\r\n";
    if (!bearer.empty()) {
        request += "Authorization: Bearer " + bearer + "\r\n";
    }
    request += "Connection: close\r\n";
    request += "Accept: */*\r\n";
    request += "\r\n";

    if (!send_all(fd, request)) {
        ::close(fd);
        return fail("failed to send request");
    }

    SocketReader reader(fd);
    ParsedHeaders headers;
    if (!read_headers(reader, &headers, &err)) {
        ::close(fd);
        return fail(err);
    }
    if (status) {
        *status = headers.status;
    }
    const bool ok = read_body(reader, headers, on_chunk, &err);
    ::close(fd);
    if (!ok) {
        return fail(err);
    }
    return true;
}

std::string Http::url_encode(const std::string& s) {
    static const char* kHex = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size());
    for (const char c : s) {
        const unsigned char u = static_cast<unsigned char>(c);
        const bool unreserved = (u >= 'A' && u <= 'Z') || (u >= 'a' && u <= 'z') ||
                                (u >= '0' && u <= '9') || u == '-' || u == '_' || u == '.' ||
                                u == '~';
        if (unreserved) {
            out.push_back(c);
        } else {
            out.push_back('%');
            out.push_back(kHex[(u >> 4) & 0x0F]);
            out.push_back(kHex[u & 0x0F]);
        }
    }
    return out;
}

int Http::parse_status_line(const std::string& line) {
    // "HTTP/1.1 200 OK" or "HTTP/1.0 404 Not Found".
    const size_t sp = line.find(' ');
    if (sp == std::string::npos) {
        return 0;
    }
    if (line.compare(0, 5, "HTTP/") != 0) {
        return 0;
    }
    const size_t sp2 = line.find(' ', sp + 1);
    const std::string code = line.substr(sp + 1, sp2 == std::string::npos ? std::string::npos
                                                                         : sp2 - sp - 1);
    if (code.size() != 3) {
        return 0;
    }
    for (const char c : code) {
        if (!std::isdigit(static_cast<unsigned char>(c))) {
            return 0;
        }
    }
    const int status = atoi(code.c_str());
    if (status < 100 || status > 599) {
        return 0;
    }
    return status;
}

unsigned long long Http::parse_content_length(const std::string& header_line) {
    const size_t colon = header_line.find(':');
    if (colon == std::string::npos) {
        return 0;
    }
    const std::string name = to_lower(trim(header_line.substr(0, colon)));
    if (name != "content-length") {
        return 0;
    }
    return parse_content_length_value(trim(header_line.substr(colon + 1)));
}

bool Http::is_chunked(const std::string& header_line) {
    const size_t colon = header_line.find(':');
    if (colon == std::string::npos) {
        return false;
    }
    const std::string name = to_lower(trim(header_line.substr(0, colon)));
    if (name != "transfer-encoding") {
        return false;
    }
    return chunked_value(header_line.substr(colon + 1));
}

bool Http::parse_url(const std::string& url, Url* out, std::string* error) {
    if (!out) {
        return false;
    }
    const std::string trimmed = trim(url);
    if (trimmed.empty()) {
        if (error) {
            *error = "empty URL";
        }
        return false;
    }

    const size_t scheme_end = trimmed.find("://");
    if (scheme_end == std::string::npos) {
        if (error) {
            *error = "URL has no scheme";
        }
        return false;
    }
    const std::string scheme = to_lower(trimmed.substr(0, scheme_end));
    if (scheme != "http") {
        if (error) {
            // The device has no TLS stack; the LAN servers are plain HTTP.
            *error = "unsupported URL scheme (only http is supported)";
        }
        return false;
    }

    const std::string rest = trimmed.substr(scheme_end + 3);
    if (rest.empty()) {
        if (error) {
            *error = "URL has no host";
        }
        return false;
    }

    size_t path_start = rest.find_first_of("/?#");
    std::string authority = path_start == std::string::npos ? rest : rest.substr(0, path_start);
    std::string path = path_start == std::string::npos ? std::string() : rest.substr(path_start);
    if (path.empty() || path[0] != '/') {
        path = "/" + path;
    }
    const size_t hash = path.find('#');
    if (hash != std::string::npos) {
        path = path.substr(0, hash);
    }

    // Strip userinfo (unused, but must not be mistaken for the host).
    const size_t at = authority.rfind('@');
    if (at != std::string::npos) {
        authority = authority.substr(at + 1);
    }

    std::string host;
    int port = 80;
    if (!authority.empty() && authority[0] == '[') {
        // IPv6 literal.
        const size_t close = authority.find(']');
        if (close == std::string::npos) {
            if (error) {
                *error = "malformed IPv6 host in URL";
            }
            return false;
        }
        host = authority.substr(1, close - 1);
        if (close + 1 < authority.size() && authority[close + 1] == ':') {
            port = atoi(authority.c_str() + close + 2);
        }
    } else {
        const size_t colon = authority.rfind(':');
        if (colon != std::string::npos) {
            host = authority.substr(0, colon);
            const std::string port_str = authority.substr(colon + 1);
            if (!port_str.empty()) {
                for (const char c : port_str) {
                    if (!std::isdigit(static_cast<unsigned char>(c))) {
                        if (error) {
                            *error = "malformed port in URL";
                        }
                        return false;
                    }
                }
                port = atoi(port_str.c_str());
            }
        } else {
            host = authority;
        }
    }

    if (host.empty()) {
        if (error) {
            *error = "URL has no host";
        }
        return false;
    }
    if (port <= 0 || port > 65535) {
        if (error) {
            *error = "port out of range in URL";
        }
        return false;
    }

    out->scheme = scheme;
    out->host = host;
    out->port = port;
    out->path = path;
    return true;
}

} // namespace az::data
