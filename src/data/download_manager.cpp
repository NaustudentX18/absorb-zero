// SPDX-FileCopyrightText: 2026 Absorb Zero contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "download_manager.h"

#include "http.h"
#include "json.h"
#include "sha256.h"

#include <netdb.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace az::data {
namespace {

std::string home_dir() {
    if (const char* home = std::getenv("HOME")) return home;
    return "/tmp";
}

std::string base_dir() { return home_dir() + "/.local/share/absorb-zero"; }

std::string books_dir() { return base_dir() + "/books"; }

std::string book_dir(const std::string& item_id) { return books_dir() + "/" + item_id; }

std::string book_path(const std::string& item_id) { return book_dir(item_id) + "/book.mp3"; }

std::string part_path(const std::string& item_id) { return book_dir(item_id) + "/book.mp3.part"; }

std::string book_meta_path(const std::string& item_id) { return book_dir(item_id) + "/book.json"; }

std::string manifest_path() { return base_dir() + "/downloads.json"; }

// Creates a directory and every missing parent.
bool make_dirs(const std::string& path) {
    std::string acc;
    size_t pos = 0;
    if (!path.empty() && path[0] == '/') {
        acc = "/";
        pos = 1;
    }
    while (pos <= path.size()) {
        const size_t next = path.find('/', pos);
        const std::string part =
            path.substr(pos, next == std::string::npos ? std::string::npos : next - pos);
        if (!part.empty()) {
            if (!acc.empty() && acc.back() != '/') acc += "/";
            acc += part;
            if (::mkdir(acc.c_str(), 0755) != 0 && errno != EEXIST) return false;
        }
        if (next == std::string::npos) break;
        pos = next + 1;
    }
    return true;
}

// The URL without its query string: the token lives in the query and must
// never reach a message or a log line.
std::string without_query(const std::string& url) {
    const size_t mark = url.find('?');
    return mark == std::string::npos ? url : url.substr(0, mark);
}

bool send_all(int fd, const std::string& data) {
    size_t sent = 0;
    while (sent < data.size()) {
        const ssize_t n = ::send(fd, data.data() + sent, data.size() - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

// A minimal HTTP POST. The shared Http client only speaks GET, and the
// transcode request needs a POST, so the request is issued here.
//
// The response is read until the server closes the connection. A transcode
// can take minutes, so the socket read timeout is short and the wait is
// restarted while the download is still wanted. `should_abort` is consulted
// between reads so a cancel takes effect at once.
bool post_json(const std::string& url, const std::function<bool()>& should_abort, int* status,
               std::string* body, std::string* error) {
    Http::Url parsed;
    std::string parse_error;
    if (!Http::parse_url(url, &parsed, &parse_error)) {
        if (error) *error = parse_error;
        return false;
    }

    addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    const std::string port = std::to_string(parsed.port);
    addrinfo* resolved = nullptr;
    if (::getaddrinfo(parsed.host.c_str(), port.c_str(), &hints, &resolved) != 0 ||
        resolved == nullptr) {
        if (error) *error = "cannot resolve " + parsed.host;
        return false;
    }

    int fd = -1;
    for (addrinfo* ai = resolved; ai != nullptr; ai = ai->ai_next) {
        fd = ::socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) continue;
        if (::connect(fd, ai->ai_addr, ai->ai_addrlen) == 0) break;
        ::close(fd);
        fd = -1;
    }
    ::freeaddrinfo(resolved);
    if (fd < 0) {
        if (error) *error = "cannot connect to " + without_query(url);
        return false;
    }

    std::string request = "POST " + parsed.path + " HTTP/1.1\r\n";
    request += "Host: " + parsed.host;
    if (parsed.port != 80) request += ":" + std::to_string(parsed.port);
    request += "\r\nContent-Type: application/json\r\nContent-Length: 0\r\n";
    request += "Connection: close\r\n\r\n";
    if (!send_all(fd, request)) {
        ::close(fd);
        if (error) *error = "cannot send request to " + without_query(url);
        return false;
    }

    // A short read timeout: a long transcode must not look like a dead socket.
    struct timeval tv;
    tv.tv_sec = 5;
    tv.tv_usec = 0;
    ::setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    std::string raw;
    for (;;) {
        if (should_abort && should_abort()) {
            ::close(fd);
            if (error) *error = "cancelled";
            return false;
        }
        char buf[8192];
        const ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) continue;  // still transcoding
            break;
        }
        if (n == 0) break;
        raw.append(buf, static_cast<size_t>(n));
    }
    ::close(fd);

    const size_t head_end = raw.find("\r\n\r\n");
    if (head_end == std::string::npos) {
        if (error) *error = "no response from " + without_query(url);
        return false;
    }
    const std::string status_line = raw.substr(0, raw.find("\r\n"));
    const int code = Http::parse_status_line(status_line);
    if (status != nullptr) *status = code;
    if (code <= 0) {
        if (error) *error = "malformed response from " + without_query(url);
        return false;
    }
    if (body != nullptr) *body = raw.substr(head_end + 4);
    return true;
}

// One persisted download.
struct ManifestItem {
    std::string item_id;
    std::string title;
    std::string author;
    std::string sha256;
    unsigned long long size = 0;
};

std::vector<ManifestItem> load_manifest() {
    std::vector<ManifestItem> items;
    std::ifstream in(manifest_path());
    if (!in) return items;
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    JsonValue root;
    std::string error;
    if (!json_parse(text, &root, &error) || !root.is_array()) return items;
    for (size_t i = 0; i < root.size(); ++i) {
        const JsonValue& entry = root.at(i);
        if (!entry.is_object()) continue;
        ManifestItem item;
        if (const auto* v = entry.member("item_id")) item.item_id = v->as_string();
        if (item.item_id.empty()) continue;
        if (const auto* v = entry.member("title")) item.title = v->as_string();
        if (const auto* v = entry.member("author")) item.author = v->as_string();
        if (const auto* v = entry.member("sha256")) item.sha256 = v->as_string();
        if (const auto* v = entry.member("size")) {
            item.size = static_cast<unsigned long long>(v->as_double());
        }
        items.push_back(std::move(item));
    }
    return items;
}

bool save_manifest(const std::vector<ManifestItem>& items) {
    if (!make_dirs(base_dir())) return false;
    std::string text = "[";
    for (size_t i = 0; i < items.size(); ++i) {
        const ManifestItem& item = items[i];
        if (i > 0) text += ",";
        text += "{\"item_id\":" + json_write_string(item.item_id);
        text += ",\"title\":" + json_write_string(item.title);
        text += ",\"author\":" + json_write_string(item.author);
        text += ",\"size\":" + std::to_string(item.size);
        text += ",\"sha256\":" + json_write_string(item.sha256);
        text += "}";
    }
    text += "]\n";
    const std::string tmp = manifest_path() + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.close();
        if (!out) return false;
    }
    return std::rename(tmp.c_str(), manifest_path().c_str()) == 0;
}

// The metadata file that sits next to a downloaded book.
bool write_book_meta(const ManifestItem& item) {
    if (!make_dirs(book_dir(item.item_id))) return false;
    std::string text = "{\"item_id\":" + json_write_string(item.item_id);
    text += ",\"title\":" + json_write_string(item.title);
    text += ",\"author\":" + json_write_string(item.author);
    text += ",\"size\":" + std::to_string(item.size);
    text += ",\"sha256\":" + json_write_string(item.sha256);
    text += "}\n";
    const std::string path = book_meta_path(item.item_id);
    const std::string tmp = path + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) return false;
        out.write(text.data(), static_cast<std::streamsize>(text.size()));
        out.close();
        if (!out) return false;
    }
    return std::rename(tmp.c_str(), path.c_str()) == 0;
}

// The manifest entry of one item, or nullptr when it is unknown.
const ManifestItem* find_manifest_item(const std::vector<ManifestItem>& items,
                                        const std::string& item_id) {
    for (const ManifestItem& item : items) {
        if (item.item_id == item_id) return &item;
    }
    return nullptr;
}

// The entry of a book that has a metadata file next to it.
bool load_book_meta(const std::string& item_id, ManifestItem* out) {
    std::ifstream in(book_meta_path(item_id));
    if (!in) return false;
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    JsonValue root;
    std::string error;
    if (!json_parse(text, &root, &error) || !root.is_object()) return false;
    out->item_id = item_id;
    if (const auto* v = root.member("item_id")) out->item_id = v->as_string();
    if (const auto* v = root.member("title")) out->title = v->as_string();
    if (const auto* v = root.member("author")) out->author = v->as_string();
    if (const auto* v = root.member("sha256")) out->sha256 = v->as_string();
    if (const auto* v = root.member("size")) {
        out->size = static_cast<unsigned long long>(v->as_double());
    }
    return true;
}

// Deletes a downloaded book: the audio file, its metadata and the directory.
// Returns true when something was there to delete.
bool remove_book_files(const std::string& item_id) {
    bool removed = false;
    if (::unlink(book_path(item_id).c_str()) == 0) removed = true;
    if (::unlink(part_path(item_id).c_str()) == 0) removed = true;
    if (::unlink(book_meta_path(item_id).c_str()) == 0) removed = true;
    if (::rmdir(book_dir(item_id).c_str()) == 0) removed = true;
    return removed;
}

bool file_size_of(const std::string& path, unsigned long long* size) {
    struct stat st {};
    if (::stat(path.c_str(), &st) != 0) return false;
    if (size != nullptr) *size = static_cast<unsigned long long>(st.st_size);
    return true;
}

bool same_digest(const std::string& a, const std::string& b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        char x = a[i];
        char y = b[i];
        if (x >= 'A' && x <= 'F') x = static_cast<char>(x - 'A' + 'a');
        if (y >= 'A' && y <= 'F') y = static_cast<char>(y - 'A' + 'a');
        if (x != y) return false;
    }
    return true;
}

}  // namespace

DownloadManager::DownloadManager(std::string stream_base, std::string token)
    : stream_base_(std::move(stream_base)), token_(std::move(token)) {
    while (!stream_base_.empty() && stream_base_.back() == '/') stream_base_.pop_back();
    worker_ = std::thread(&DownloadManager::worker_loop, this);
}

DownloadManager::~DownloadManager() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopping_ = true;
        for (const auto& entry : live_) cancelled_.insert(entry.first);
        queue_.clear();
    }
    wake_.notify_all();
    if (worker_.joinable()) worker_.join();
}

void DownloadManager::start(const std::string& item_id, const std::string& title,
                            const std::string& author) {
    // A book that is already on disk and matches the manifest needs no work.
    unsigned long long size_on_disk = 0;
    const bool have_file = file_size_of(book_path(item_id), &size_on_disk) && size_on_disk > 0;
    if (have_file) {
        const std::vector<ManifestItem> manifest = load_manifest();
        const ManifestItem* known = find_manifest_item(manifest, item_id);
        unsigned long long expected = 0;
        bool have_expected = false;
        if (known != nullptr) {
            expected = known->size;
            have_expected = true;
        } else {
            ManifestItem meta;
            if (load_book_meta(item_id, &meta)) {
                expected = meta.size;
                have_expected = true;
            }
        }
        if (have_expected && expected == size_on_disk) {
            std::lock_guard<std::mutex> lock(mutex_);
            DownloadEntry& entry = live_[item_id];
            entry.item_id = item_id;
            if (!title.empty()) entry.title = title;
            if (!author.empty()) entry.author = author;
            entry.state = DownloadState::Ready;
            entry.bytes_total = size_on_disk;
            entry.bytes_done = size_on_disk;
            entry.error.clear();
            return;
        }
    }

    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = live_.find(item_id);
        if (it != live_.end() && (it->second.state == DownloadState::Queued ||
                                  it->second.state == DownloadState::Transcoding ||
                                  it->second.state == DownloadState::Transferring)) {
            // Already in flight; only the labels are refreshed.
            if (!title.empty()) it->second.title = title;
            if (!author.empty()) it->second.author = author;
            return;
        }
        cancelled_.erase(item_id);
        DownloadEntry& entry = live_[item_id];
        entry.item_id = item_id;
        entry.title = title;
        entry.author = author;
        entry.state = DownloadState::Queued;
        entry.bytes_total = 0;
        entry.bytes_done = 0;
        entry.error.clear();
        queue_.push_back(Pending{item_id, title, author});
    }
    wake_.notify_all();
}

void DownloadManager::cancel(const std::string& item_id) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        cancelled_.insert(item_id);
        for (auto it = queue_.begin(); it != queue_.end();) {
            if (it->item_id == item_id) {
                it = queue_.erase(it);
            } else {
                ++it;
            }
        }
        auto it = live_.find(item_id);
        if (it != live_.end() && (it->second.state == DownloadState::Queued ||
                                  it->second.state == DownloadState::Transcoding ||
                                  it->second.state == DownloadState::Transferring)) {
            it->second.state = DownloadState::Idle;
            it->second.bytes_total = 0;
            it->second.bytes_done = 0;
            it->second.error.clear();
        }
    }
    ::unlink(part_path(item_id).c_str());
}

DownloadState DownloadManager::state_of(const std::string& item_id) const {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        const auto it = live_.find(item_id);
        if (it != live_.end()) return it->second.state;
    }
    unsigned long long size = 0;
    if (file_size_of(book_path(item_id), &size) && size > 0) return DownloadState::Ready;
    // The manifest says this book was downloaded but its file is gone.
    if (find_manifest_item(load_manifest(), item_id) != nullptr) return DownloadState::Failed;
    return DownloadState::Idle;
}

bool DownloadManager::is_downloaded(const std::string& item_id) const {
    unsigned long long size = 0;
    return file_size_of(book_path(item_id), &size) && size > 0;
}

std::string DownloadManager::local_path(const std::string& item_id) const {
    return book_path(item_id);
}

unsigned long long DownloadManager::bytes_done(const std::string& item_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = live_.find(item_id);
    return it == live_.end() ? 0 : it->second.bytes_done;
}

unsigned long long DownloadManager::bytes_total(const std::string& item_id) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto it = live_.find(item_id);
    return it == live_.end() ? 0 : it->second.bytes_total;
}

std::vector<DownloadEntry> DownloadManager::entries() const {
    std::lock_guard<std::mutex> lock(mutex_);

    std::vector<DownloadEntry> result;
    const std::vector<ManifestItem> manifest = load_manifest();
    for (const ManifestItem& item : manifest) {
        DownloadEntry entry;
        entry.item_id = item.item_id;
        entry.title = item.title;
        entry.author = item.author;
        unsigned long long size = 0;
        if (file_size_of(book_path(item.item_id), &size) && size > 0) {
            entry.state = DownloadState::Ready;
            entry.bytes_total = size;
            entry.bytes_done = size;
        } else {
            // The manifest entry outlived its file.
            entry.state = DownloadState::Failed;
            entry.error = "file missing";
        }
        result.push_back(std::move(entry));
    }

    // Anything running or queued now comes on top of the persisted list.
    for (const auto& kv : live_) {
        const DownloadEntry& live = kv.second;
        bool merged = false;
        for (DownloadEntry& entry : result) {
            if (entry.item_id != live.item_id) continue;
            // A cancelled download leaves the stored book alone.
            if (live.state != DownloadState::Idle || entry.state != DownloadState::Ready) {
                entry.state = live.state;
                entry.bytes_total = live.bytes_total;
                entry.bytes_done = live.bytes_done;
                entry.error = live.error;
            }
            if (!live.title.empty()) entry.title = live.title;
            if (!live.author.empty()) entry.author = live.author;
            merged = true;
            break;
        }
        if (!merged) result.push_back(live);
    }
    return result;
}

bool DownloadManager::remove(const std::string& item_id) {
    bool removed = remove_book_files(item_id);

    std::vector<ManifestItem> manifest = load_manifest();
    for (size_t i = 0; i < manifest.size(); ++i) {
        if (manifest[i].item_id != item_id) continue;
        manifest.erase(manifest.begin() + static_cast<long>(i));
        save_manifest(manifest);
        removed = true;
        break;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    cancelled_.insert(item_id);
    live_.erase(item_id);
    return removed;
}

unsigned long long DownloadManager::free_space_bytes() const {
    struct statvfs vfs {};
    if (::statvfs(books_dir().c_str(), &vfs) != 0) {
        if (::statvfs(base_dir().c_str(), &vfs) != 0) return 0;
    }
    return static_cast<unsigned long long>(vfs.f_bavail) *
           static_cast<unsigned long long>(vfs.f_frsize);
}

std::string DownloadManager::last_error() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return last_error_;
}

void DownloadManager::set_state(const std::string& item_id, DownloadState state) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = live_.find(item_id);
    if (it == live_.end()) return;
    it->second.state = state;
}

void DownloadManager::fail(const std::string& item_id, const std::string& message) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = live_.find(item_id);
    if (it != live_.end()) {
        it->second.state = DownloadState::Failed;
        it->second.error = message;
    }
    last_error_ = message;
}

void DownloadManager::worker_loop() {
    for (;;) {
        Pending job;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            wake_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
            if (stopping_) return;
            job = queue_.front();
            queue_.pop_front();
        }
        run_download(job);
    }
}

void DownloadManager::run_download(const Pending& job) {
    const std::string& item_id = job.item_id;

    // --- 1. ask the server to transcode -----------------------------------
    set_state(item_id, DownloadState::Transcoding);

    const std::string transcode_url =
        stream_base_ + "/items/" + item_id + "/download?token=" + Http::url_encode(token_);
    int status = 0;
    std::string body;
    std::string error;
    const auto should_abort = [this, &item_id] {
        std::lock_guard<std::mutex> lock(mutex_);
        return stopping_ || cancelled_.count(item_id) > 0;
    };
    if (!post_json(transcode_url, should_abort, &status, &body, &error)) {
        if (should_abort()) {
            ::unlink(part_path(item_id).c_str());
            std::lock_guard<std::mutex> lock(mutex_);
            auto it = live_.find(item_id);
            if (it != live_.end() && it->second.state != DownloadState::Idle) {
                it->second.state = DownloadState::Idle;
            }
            return;
        }
        fail(item_id, error.empty() ? "transcode request failed" : error);
        return;
    }
    if (should_abort()) {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = live_.find(item_id);
        if (it != live_.end() && it->second.state != DownloadState::Idle) {
            it->second.state = DownloadState::Idle;
        }
        return;
    }
    if (status != 200) {
        fail(item_id, "transcode HTTP " + std::to_string(status));
        return;
    }

    JsonValue info;
    std::string parse_error;
    if (!json_parse(body, &info, &parse_error) || !info.is_object()) {
        fail(item_id, "transcode response malformed");
        return;
    }
    const std::string state = info.member("state") ? info.member("state")->as_string() : "";
    if (state != "ready") {
        fail(item_id, "transcode state " + (state.empty() ? "unknown" : state));
        return;
    }
    unsigned long long expected_size = 0;
    if (const auto* v = info.member("size")) {
        expected_size = static_cast<unsigned long long>(v->as_double());
    }
    const std::string expected_digest =
        info.member("sha256") ? info.member("sha256")->as_string() : "";

    // --- 2. transfer the file ---------------------------------------------
    if (!make_dirs(book_dir(item_id))) {
        fail(item_id, "cannot create download directory");
        return;
    }

    set_state(item_id, DownloadState::Transferring);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = live_.find(item_id);
        if (it != live_.end()) it->second.bytes_total = expected_size;
    }

    const std::string part = part_path(item_id);
    std::ofstream out(part, std::ios::binary | std::ios::trunc);
    if (!out) {
        fail(item_id, "cannot write download file");
        return;
    }

    Sha256 hasher;
    unsigned long long written = 0;
    bool aborted_transfer = false;
    bool write_failed = false;
    const std::string file_url =
        stream_base_ + "/items/" + item_id + "/download/file?token=" + Http::url_encode(token_);

    Http http;
    int file_status = 0;
    std::string file_error;
    const bool ok = http.get_streaming(
        file_url, "",
        [&](const char* data, size_t length) -> bool {
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (stopping_ || cancelled_.count(item_id) > 0) {
                    aborted_transfer = true;
                    return false;
                }
            }
            out.write(data, static_cast<std::streamsize>(length));
            if (!out) {
                write_failed = true;
                return false;
            }
            hasher.update(data, length);
            written += length;
            std::lock_guard<std::mutex> lock(mutex_);
            auto it = live_.find(item_id);
            if (it != live_.end()) it->second.bytes_done = written;
            return true;
        },
        &file_status, &file_error);
    out.close();

    // A cancel that landed while the last chunk was in flight must still
    // throw the transfer away.
    if (aborted_transfer || should_abort()) {
        ::unlink(part.c_str());
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = live_.find(item_id);
        if (it != live_.end() && it->second.state != DownloadState::Idle) {
            it->second.state = DownloadState::Idle;
            it->second.bytes_done = 0;
            it->second.bytes_total = 0;
        }
        return;
    }
    if (write_failed) {
        ::unlink(part.c_str());
        fail(item_id, "cannot write download file");
        return;
    }
    if (!ok) {
        ::unlink(part.c_str());
        fail(item_id, file_error.empty() ? "download transfer failed" : file_error);
        return;
    }
    if (file_status != 200) {
        ::unlink(part.c_str());
        fail(item_id, "download HTTP " + std::to_string(file_status));
        return;
    }

    // --- 3. verify what arrived -------------------------------------------
    if (!expected_digest.empty()) {
        const std::string digest = hasher.hex_digest();
        if (!same_digest(digest, expected_digest)) {
            ::unlink(part.c_str());
            fail(item_id, "checksum mismatch (expected " + expected_digest + ", got " + digest + ")");
            return;
        }
    }
    if (expected_size != 0 && written != expected_size) {
        ::unlink(part.c_str());
        fail(item_id, "size mismatch (expected " + std::to_string(expected_size) + ", got " +
                          std::to_string(written) + ")");
        return;
    }

    // --- 4. publish the finished book -------------------------------------
    if (std::rename(part.c_str(), book_path(item_id).c_str()) != 0) {
        ::unlink(part.c_str());
        fail(item_id, "cannot store download file");
        return;
    }

    write_manifest(item_id, job.title, job.author, written, hasher.hex_digest());

    std::lock_guard<std::mutex> lock(mutex_);
    auto it = live_.find(item_id);
    if (it != live_.end()) {
        it->second.state = DownloadState::Ready;
        it->second.bytes_total = written;
        it->second.bytes_done = written;
        it->second.error.clear();
    }
}

void DownloadManager::write_manifest(const std::string& item_id, const std::string& title,
                                     const std::string& author, unsigned long long size,
                                     const std::string& sha256) {
    std::vector<ManifestItem> manifest = load_manifest();
    ManifestItem item;
    item.item_id = item_id;
    item.title = title;
    item.author = author;
    item.size = size;
    item.sha256 = sha256;
    bool replaced = false;
    for (size_t i = 0; i < manifest.size(); ++i) {
        if (manifest[i].item_id != item_id) continue;
        manifest[i] = item;
        replaced = true;
        break;
    }
    if (!replaced) manifest.push_back(item);
    save_manifest(manifest);
    write_book_meta(item);
}

}  // namespace az::data
