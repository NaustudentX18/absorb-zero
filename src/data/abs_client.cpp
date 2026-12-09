#include "abs_client.h"

#include "abs_entities.h"
#include "base64.h"
#include "http.h"
#include "json.h"

#include <arpa/inet.h>
#include <cerrno>
#include <netdb.h>
#include <sstream>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

namespace az::data {
namespace {

std::string str_member(const JsonValue& obj, const char* key, const std::string& def = "") {
    const JsonValue* m = obj.member(key);
    return m ? m->as_string(def) : def;
}

double num_member(const JsonValue& obj, const char* key, double def = 0) {
    const JsonValue* m = obj.member(key);
    return m ? m->as_double(def) : def;
}

ShelfKind kind_from_id(const std::string& id) {
    if (id == "continue-listening") return ShelfKind::ContinueListening;
    if (id == "continue-series") return ShelfKind::ContinueSeries;
    if (id == "recently-added") return ShelfKind::RecentlyAdded;
    if (id == "recent-series") return ShelfKind::RecentSeries;
    if (id == "discover") return ShelfKind::Discover;
    if (id == "listen-again") return ShelfKind::ListenAgain;
    if (id == "newest-authors") return ShelfKind::NewestAuthors;
    if (id == "downloaded-books") return ShelfKind::Downloaded;
    return ShelfKind::Other;
}

bool http_request_json(const std::string& method, const Http::Url& url, const std::string& token,
                       const std::string& body, int* status, std::string* response_body,
                       std::string* error) {
    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    addrinfo* res = nullptr;
    const std::string port = std::to_string(url.port);
    if (getaddrinfo(url.host.c_str(), port.c_str(), &hints, &res) != 0) {
        if (error) *error = "dns failed";
        return false;
    }
    int fd = -1;
    for (addrinfo* ai = res; ai; ai = ai->ai_next) {
        fd = ::socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) continue;
        struct timeval tv{};
        tv.tv_sec = 8;
        tv.tv_usec = 0;
        ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        ::setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        if (::connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) break;
        ::close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    if (fd < 0) {
        if (error) *error = "connect failed";
        return false;
    }
    std::ostringstream req;
    req << method << " " << url.path << " HTTP/1.1\r\nHost: " << url.host;
    if (url.port != 80) req << ":" << url.port;
    req << "\r\n";
    if (!token.empty()) req << "Authorization: Bearer " << token << "\r\n";
    req << "Content-Type: application/json\r\n"
        << "Content-Length: " << body.size() << "\r\nConnection: close\r\n\r\n" << body;
    const std::string bytes = req.str();
    size_t sent = 0;
    while (sent < bytes.size()) {
        const ssize_t n = ::send(fd, bytes.data() + sent, bytes.size() - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            ::close(fd);
            if (error) *error = "send failed";
            return false;
        }
        if (n == 0) break;
        sent += static_cast<size_t>(n);
    }
    std::string raw;
    char buf[2048];
    for (;;) {
        const ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (n == 0) break;
        raw.append(buf, static_cast<size_t>(n));
        if (raw.size() > 256 * 1024) break;
    }
    ::close(fd);
    const auto line_end = raw.find("\r\n");
    const std::string line = line_end == std::string::npos ? raw : raw.substr(0, line_end);
    const int code = Http::parse_status_line(line);
    if (status) *status = code;
    const auto head_end = raw.find("\r\n\r\n");
    if (response_body && head_end != std::string::npos) {
        *response_body = raw.substr(head_end + 4);
    }
    if (code < 200 || code >= 300) {
        if (error) *error = code > 0 ? ("HTTP " + std::to_string(code)) : "no response";
        return false;
    }
    return true;
}

bool http_method(const std::string& method, const Http::Url& url, const std::string& token,
                 const std::string& body, int* status, std::string* error) {
    return http_request_json(method, url, token, body, status, nullptr, error);
}

}  // namespace

bool AbsClient::set_server(const std::string& base_url, const std::string& token) {
    if (base_url.empty() || token.empty()) return false;
    base_ = base_url;
    while (!base_.empty() && base_.back() == '/') base_.pop_back();
    token_ = token;
    return true;
}

bool AbsClient::get_json(const std::string& path, JsonValue* out, std::string* error) {
    Http http;
    const auto res = http.get(base_ + path, token_);
    if (res.status != 200) {
        if (error) {
            *error = "HTTP " + std::to_string(res.status);
            if (!res.error.empty()) *error += " " + res.error;
        }
        return false;
    }
    return json_parse(res.body, out, error);
}

Book AbsClient::book_from_item(const JsonValue& item) {
    Book b = book_from_library_item(item);
    if (!item.member("media") && b.title.empty()) {
        b.title = str_member(item, "name", b.id.empty() ? "Untitled" : b.id);
    }
    return b;
}

bool AbsClient::ping(std::string* error) {
    JsonValue v;
    return get_json("/api/me", &v, error);
}

bool AbsClient::login(const std::string& base_url, const std::string& username,
                      const std::string& password, std::string* out_token, std::string* error) {
    if (base_url.empty() || username.empty()) {
        if (error) *error = "server and username required";
        return false;
    }
    std::string clean_base = base_url;
    while (!clean_base.empty() && clean_base.back() == '/') clean_base.pop_back();
    Http::Url url;
    if (!Http::parse_url(clean_base + "/login", &url, error)) return false;

    const std::string body =
        "{\"username\":" + json_write_string(username) +
        ",\"password\":" + json_write_string(password) + "}";
    int status = 0;
    std::string resp_body;
    if (!http_request_json("POST", url, "", body, &status, &resp_body, error)) {
        // Audiobookshelf >= 2.x also exposes /api/login in some reverse proxies;
        // fallback if /login returned 404.
        if (status == 404) {
            if (!Http::parse_url(clean_base + "/api/login", &url, error)) return false;
            resp_body.clear();
            if (!http_request_json("POST", url, "", body, &status, &resp_body, error)) {
                return false;
            }
        } else {
            return false;
        }
    }

    JsonValue v;
    if (!json_parse(resp_body, &v, error)) return false;
    std::string tok;
    if (const JsonValue* user = v.member("user"); user && user->is_object()) {
        tok = str_member(*user, "token");
    }
    if (tok.empty()) tok = str_member(v, "token");
    if (tok.empty()) {
        if (error) *error = "token missing in login response";
        return false;
    }
    if (out_token) *out_token = tok;
    return true;
}

bool AbsClient::test_connection(std::string* out_username, std::string* error) {
    JsonValue v;
    if (!get_json("/api/me", &v, error)) return false;
    if (out_username) *out_username = str_member(v, "username");
    return true;
}

bool AbsClient::list_libraries(std::vector<Library>* out, std::string* error) {
    JsonValue v;
    if (!get_json("/api/libraries", &v, error)) return false;
    const JsonValue* libs = v.member("libraries");
    if (!libs || !libs->is_array()) {
        if (error) *error = "libraries missing";
        return false;
    }
    out->clear();
    for (size_t i = 0; i < libs->size(); ++i) {
        Library lib;
        lib.id = str_member(libs->at(i), "id");
        lib.name = str_member(libs->at(i), "name");
        lib.media_type = str_member(libs->at(i), "mediaType");
        out->push_back(std::move(lib));
    }
    return true;
}

bool AbsClient::list_shelves(const std::string& library_id, std::vector<Shelf>* out,
                             std::string* error) {
    JsonValue v;
    if (!get_json("/api/libraries/" + library_id + "/personalized?minified=1&limit=12", &v, error))
        return false;
    if (!v.is_array()) {
        if (error) *error = "personalized response is not an array";
        return false;
    }
    out->clear();
    for (size_t i = 0; i < v.size(); ++i) {
        Shelf shelf;
        shelf.id = str_member(v.at(i), "id");
        shelf.title = str_member(v.at(i), "label", shelf.id);
        shelf.entity_type = str_member(v.at(i), "type", "book");
        shelf.kind = kind_from_id(shelf.id);
        if (shelf.entity_type != "book") continue;
        if (const JsonValue* ents = v.at(i).member("entities"); ents && ents->is_array()) {
            for (size_t e = 0; e < ents->size(); ++e) {
                Book b = book_from_item(ents->at(e));
                if (b.library_id.empty()) b.library_id = library_id;
                shelf.books.push_back(std::move(b));
            }
        }
        out->push_back(std::move(shelf));
    }
    return true;
}

bool AbsClient::list_books(const std::string& library_id, std::vector<Book>* out, std::string* error) {
    JsonValue v;
    if (!get_json("/api/libraries/" + library_id + "/items?limit=200&minified=1", &v, error))
        return false;
    const JsonValue* results = v.member("results");
    if (!results || !results->is_array()) {
        if (error) *error = "items missing";
        return false;
    }
    out->clear();
    for (size_t i = 0; i < results->size(); ++i) out->push_back(book_from_item(results->at(i)));
    return true;
}

bool AbsClient::search_books(const std::string& library_id, const std::string& query,
                             std::vector<Book>* out, std::string* error) {
    if (query.empty()) return list_books(library_id, out, error);
    JsonValue v;
    const std::string path =
        "/api/libraries/" + library_id + "/search?q=" + Http::url_encode(query) + "&limit=40";
    if (!get_json(path, &v, error)) return false;
    out->clear();
    const JsonValue* book = v.member("book");
    if (book && book->is_array()) {
        for (size_t i = 0; i < book->size(); ++i) {
            const JsonValue& hit = book->at(i);
            if (const JsonValue* item = hit.member("libraryItem")) out->push_back(book_from_item(*item));
            else out->push_back(book_from_item(hit));
        }
    }
    return true;
}

bool AbsClient::get_book(const std::string& item_id, Book* out, std::string* error) {
    JsonValue v;
    if (!get_json("/api/items/" + item_id + "?expanded=1", &v, error)) return false;
    *out = book_from_item(v);
    if (const JsonValue* prog = v.member("userMediaProgress"); prog && prog->is_object()) {
        out->progress = static_cast<float>(num_member(*prog, "progress"));
        out->progress_seconds = num_member(*prog, "currentTime");
        if (const JsonValue* fin = prog->member("isFinished")) out->finished = fin->as_bool();
    }
    return !out->id.empty();
}

bool AbsClient::get_progress(std::vector<Book>* out, std::string* error) {
    JsonValue v;
    if (!get_json("/api/me/progress", &v, error)) {
        if (!get_json("/api/me", &v, error)) return false;
    }
    out->clear();
    const JsonValue* arr = v.is_array() ? &v : v.member("mediaProgress");
    if (!arr || !arr->is_array()) return true;
    for (size_t i = 0; i < arr->size(); ++i) {
        Book b;
        b.id = str_member(arr->at(i), "libraryItemId");
        b.progress = static_cast<float>(num_member(arr->at(i), "progress"));
        b.progress_seconds = num_member(arr->at(i), "currentTime");
        b.duration = num_member(arr->at(i), "duration");
        if (const JsonValue* fin = arr->at(i).member("isFinished")) b.finished = fin->as_bool();
        out->push_back(std::move(b));
    }
    return true;
}

bool AbsClient::set_progress(const Book& book, double seconds, bool finished, std::string* error) {
    const double duration = book.duration > 0 ? book.duration : seconds;
    const double progress = duration > 0 ? seconds / duration : 0;
    std::ostringstream body;
    body << "{\"currentTime\":" << seconds << ",\"duration\":" << duration
         << ",\"progress\":" << progress << ",\"isFinished\":" << (finished ? "true" : "false")
         << "}";
    Http::Url url;
    if (!Http::parse_url(base_ + "/api/me/progress/" + book.id, &url, error)) return false;
    int status = 0;
    return http_method("PATCH", url, token_, body.str(), &status, error);
}

bool AbsClient::get_bookmarks(const std::string& item_id, std::vector<Bookmark>* out,
                              std::string* error) {
    JsonValue v;
    if (!get_json("/api/me/bookmarks/" + item_id, &v, error)) return false;
    out->clear();
    const JsonValue* arr = v.is_array() ? &v : v.member("bookmarks");
    if (!arr || !arr->is_array()) return true;
    for (size_t i = 0; i < arr->size(); ++i) {
        Bookmark bm;
        bm.id = str_member(arr->at(i), "id");
        bm.library_item_id = str_member(arr->at(i), "libraryItemId");
        bm.title = str_member(arr->at(i), "title");
        bm.time = num_member(arr->at(i), "time");
        bm.note = str_member(arr->at(i), "note");
        out->push_back(std::move(bm));
    }
    return true;
}

bool AbsClient::add_bookmark(const std::string& item_id, double seconds, const std::string& title,
                             std::string* error) {
    std::ostringstream body;
    body << "{\"time\":" << seconds << ",\"title\":" << json_write_string(title) << "}";
    Http::Url url;
    if (!Http::parse_url(base_ + "/api/me/item/" + item_id + "/bookmark", &url, error)) return false;
    int status = 0;
    return http_method("POST", url, token_, body.str(), &status, error);
}

bool AbsClient::year_stats(int year, std::vector<ListeningSession>* out, double* total_seconds,
                           std::string* error, YearStats* summary) {
    JsonValue v;
    if (!get_json("/api/me/stats/year/" + std::to_string(year), &v, error)) return false;
    if (out) out->clear();
    double total = num_member(v, "totalListeningTime", -1.0);
    if (summary) {
        summary->total_seconds = total > 0 ? total : 0;
        summary->total_sessions = static_cast<int>(num_member(v, "totalListeningSessions"));
        summary->books_finished = static_cast<int>(num_member(v, "numBooksFinished"));
        summary->books_listened = static_cast<int>(num_member(v, "numBooksListened"));
        if (const JsonValue* authors = v.member("topAuthors"); authors && authors->is_array() && authors->size() > 0) {
            summary->top_author = str_member(authors->at(0), "name");
        }
        if (const JsonValue* genres = v.member("topGenres"); genres && genres->is_array() && genres->size() > 0) {
            summary->top_genre = str_member(genres->at(0), "genre");
        }
    }
    double session_sum = 0;
    if (out || total < 0) {
        JsonValue sessions;
        if (get_json("/api/me/listening-sessions?itemsPerPage=500", &sessions, nullptr)) {
            const JsonValue* arr = sessions.is_array() ? &sessions : sessions.member("sessions");
            if (arr && arr->is_array()) {
                for (size_t i = 0; i < arr->size(); ++i) {
                    ListeningSession s;
                    const double secs = num_member(arr->at(i), "timeListening",
                                                   num_member(arr->at(i), "duration"));
                    s.seconds = secs;
                    s.date = str_member(arr->at(i), "date");
                    if (s.date.empty()) {
                        const std::string created = str_member(arr->at(i), "createdAt");
                        if (created.size() >= 10) s.date = created.substr(0, 10);
                    }
                    s.author = str_member(arr->at(i), "displayAuthor", str_member(arr->at(i), "author"));
                    if (s.date.size() >= 4 && s.date.substr(0, 4) == std::to_string(year)) {
                        session_sum += secs;
                        if (out) out->push_back(std::move(s));
                    }
                }
            }
        }
    }
    if (total < 0) total = session_sum;
    if (summary && summary->total_seconds <= 0) summary->total_seconds = total;
    if (total_seconds) *total_seconds = total;
    return true;
}

bool AbsClient::list_authors(const std::string& library_id, std::vector<Author>* out,
                             std::string* error) {
    JsonValue v;
    if (!get_json("/api/libraries/" + library_id + "/authors?limit=200", &v, error)) return false;
    const JsonValue* arr = v.member("authors");
    if (!arr || !arr->is_array()) {
        if (error) *error = "authors missing";
        return false;
    }
    out->clear();
    parse_authors(v, out);
    return true;
}

bool AbsClient::list_series(const std::string& library_id, std::vector<Series>* out,
                             std::string* error) {
    JsonValue v;
    if (!get_json("/api/libraries/" + library_id + "/series?limit=100", &v, error)) return false;
    const JsonValue* arr = v.member("results");
    if (!arr || !arr->is_array()) {
        if (error) *error = "series missing";
        return false;
    }
    out->clear();
    parse_series(v, out);
    return true;
}

bool AbsClient::list_collections(const std::string& library_id, std::vector<Collection>* out,
                                 std::string* error) {
    JsonValue v;
    if (!get_json("/api/libraries/" + library_id + "/collections?limit=50", &v, error))
        return false;
    const JsonValue* arr = v.member("results");
    if (!arr || !arr->is_array()) {
        if (error) *error = "collections missing";
        return false;
    }
    out->clear();
    parse_collections(v, out);
    return true;
}

bool AbsClient::books_by_author(const std::string& library_id, const std::string& author_id,
                                std::vector<Book>* out, std::string* error) {
    out->clear();
    JsonValue v;
    const std::string path = "/api/libraries/" + library_id + "/items?limit=200&filter=authors." +
                             Http::url_encode(base64_encode(author_id));
    if (!get_json(path, &v, error)) return false;
    const JsonValue* results = v.member("results");
    if (!results || !results->is_array()) {
        if (error) *error = "items missing";
        return false;
    }
    for (size_t i = 0; i < results->size(); ++i)
        out->push_back(book_from_library_item(results->at(i)));
    return true;
}

bool AbsClient::books_by_series(const std::string& library_id, const std::string& series_id,
                                std::vector<Book>* out, std::string* error) {
    out->clear();
    JsonValue v;
    const std::string path = "/api/libraries/" + library_id + "/items?limit=200&filter=series." +
                             Http::url_encode(base64_encode(series_id));
    if (!get_json(path, &v, error)) return false;
    const JsonValue* results = v.member("results");
    if (!results || !results->is_array()) {
        if (error) *error = "items missing";
        return false;
    }
    for (size_t i = 0; i < results->size(); ++i)
        out->push_back(book_from_library_item(results->at(i)));
    return true;
}

bool AbsClient::books_by_collection(const std::string& collection_id, std::vector<Book>* out,
                                    std::string* error) {
    out->clear();
    JsonValue v;
    if (!get_json("/api/collections/" + collection_id, &v, error)) return false;
    const JsonValue* books = v.member("books");
    if (!books || !books->is_array()) {
        if (error) *error = "items missing";
        return false;
    }
    for (size_t i = 0; i < books->size(); ++i)
        out->push_back(book_from_library_item(books->at(i)));
    return true;
}

bool AbsClient::list_bookmarks(std::vector<Bookmark>* out, std::string* error) {
    JsonValue v;
    if (!get_json("/api/me/bookmarks", &v, error)) return false;
    const JsonValue* arr = v.is_array() ? &v : v.member("bookmarks");
    if (!arr || !arr->is_array()) {
        if (error) *error = "bookmarks missing";
        return false;
    }
    out->clear();
    parse_bookmarks(v, out);
    return true;
}

bool AbsClient::delete_bookmark(const std::string& item_id, double time, std::string* error) {
    Http::Url url;
    const std::string path = "/api/me/item/" + item_id + "/bookmark/" + json_write_number(time);
    if (!Http::parse_url(base_ + path, &url, error)) return false;
    int status = 0;
    return http_method("DELETE", url, token_, "", &status, error);
}

bool AbsClient::update_bookmark(const std::string& item_id, double time, const std::string& title,
                                std::string* error) {
    std::ostringstream body;
    body << "{\"time\":" << json_write_number(time) << ",\"title\":" << json_write_string(title)
         << "}";
    Http::Url url;
    if (!Http::parse_url(base_ + "/api/me/item/" + item_id + "/bookmark", &url, error)) return false;
    int status = 0;
    return http_method("PATCH", url, token_, body.str(), &status, error);
}

std::string AbsClient::cover_url(const std::string& item_id, int width) const {
    return stream_base_ + "/items/" + item_id + "/cover?w=" + std::to_string(width) +
           "&token=" + Http::url_encode(token_);
}

std::string AbsClient::stream_url(const std::string& item_id, int offset_seconds) const {
    return stream_base_ + "/items/" + item_id + "/stream?offset=" + std::to_string(offset_seconds) +
           "&token=" + Http::url_encode(token_);
}

}  // namespace az::data
