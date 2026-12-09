#include "app_persistence.h"

#include "json.h"

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <dirent.h>
#include <fstream>
#include <sys/stat.h>

namespace az::data {
namespace {

std::string home_dir() {
    if (const char* home = std::getenv("HOME")) return home;
    return "/tmp";
}

std::string data_dir() { return home_dir() + "/.local/share/absorb-zero"; }
std::string books_dir() { return data_dir() + "/books"; }
std::string queue_path() { return data_dir() + "/queue.json"; }
std::string speeds_path() { return data_dir() + "/book_speeds.json"; }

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

bool write_atomic(const std::string& path, const std::string& content) {
    const std::string tmp = path + ".tmp";
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    if (!out) return false;
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    out.close();
    if (!out) return false;
    return std::rename(tmp.c_str(), path.c_str()) == 0;
}

std::string serialize_book(const Book& b) {
    std::string out = "{";
    out += "\"id\":" + json_write_string(b.id);
    out += ",\"title\":" + json_write_string(b.title);
    out += ",\"author\":" + json_write_string(b.author);
    out += ",\"author_id\":" + json_write_string(b.author_id);
    out += ",\"series\":" + json_write_string(b.series);
    out += ",\"series_id\":" + json_write_string(b.series_id);
    out += ",\"series_sequence\":" + json_write_string(b.series_sequence);
    out += ",\"narrator\":" + json_write_string(b.narrator);
    out += ",\"description\":" + json_write_string(b.description);
    out += ",\"library_id\":" + json_write_string(b.library_id);
    out += ",\"duration\":" + json_write_number(b.duration);
    out += ",\"year\":" + std::to_string(b.year);
    out += ",\"chapter_count\":" + std::to_string(b.chapter_count);
    out += ",\"progress\":" + json_write_number(b.progress);
    out += ",\"progress_seconds\":" + json_write_number(b.progress_seconds);
    out += ",\"finished\":";
    out += b.finished ? "true" : "false";
    if (!b.chapters.empty()) {
        out += ",\"chapters\":[";
        for (size_t i = 0; i < b.chapters.size(); ++i) {
            if (i > 0) out += ",";
            out += "{\"start\":" + json_write_number(b.chapters[i].start);
            out += ",\"end\":" + json_write_number(b.chapters[i].end);
            out += ",\"title\":" + json_write_string(b.chapters[i].title) + "}";
        }
        out += "]";
    }
    out += "}";
    return out;
}

Book deserialize_book(const JsonValue& v) {
    Book b;
    if (const auto* m = v.member("id")) b.id = m->as_string();
    if (b.id.empty()) {
        if (const auto* m = v.member("item_id")) b.id = m->as_string();
    }
    if (const auto* m = v.member("title")) b.title = m->as_string();
    if (const auto* m = v.member("author")) b.author = m->as_string();
    if (const auto* m = v.member("author_id")) b.author_id = m->as_string();
    if (const auto* m = v.member("series")) b.series = m->as_string();
    if (const auto* m = v.member("series_id")) b.series_id = m->as_string();
    if (const auto* m = v.member("series_sequence")) b.series_sequence = m->as_string();
    if (const auto* m = v.member("narrator")) b.narrator = m->as_string();
    if (const auto* m = v.member("description")) b.description = m->as_string();
    if (const auto* m = v.member("library_id")) b.library_id = m->as_string();
    if (const auto* m = v.member("duration")) b.duration = m->as_double();
    if (const auto* m = v.member("year")) b.year = static_cast<int>(m->as_double());
    if (const auto* m = v.member("chapter_count")) b.chapter_count = static_cast<int>(m->as_double());
    if (const auto* m = v.member("progress")) b.progress = static_cast<float>(m->as_double());
    if (const auto* m = v.member("progress_seconds")) b.progress_seconds = m->as_double();
    if (const auto* m = v.member("finished")) b.finished = m->as_bool();
    if (const auto* chs = v.member("chapters"); chs && chs->is_array()) {
        for (size_t i = 0; i < chs->size(); ++i) {
            Chapter ch;
            if (const auto* s = chs->at(i).member("start")) ch.start = s->as_double();
            if (const auto* e = chs->at(i).member("end")) ch.end = e->as_double();
            if (const auto* t = chs->at(i).member("title")) ch.title = t->as_string();
            b.chapters.push_back(std::move(ch));
        }
        if (b.chapter_count == 0) b.chapter_count = static_cast<int>(b.chapters.size());
    }
    return b;
}

}  // namespace

bool save_queue(const std::vector<Book>& queue) {
    if (!make_dirs(data_dir())) return false;
    std::string out = "[";
    for (size_t i = 0; i < queue.size(); ++i) {
        if (i > 0) out += ",";
        out += serialize_book(queue[i]);
    }
    out += "]\n";
    return write_atomic(queue_path(), out);
}

bool load_queue(std::vector<Book>* out) {
    if (!out) return false;
    out->clear();
    std::ifstream in(queue_path());
    if (!in) return true;
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    JsonValue v;
    std::string err;
    if (!json_parse(text, &v, &err) || !v.is_array()) return false;
    for (size_t i = 0; i < v.size(); ++i) {
        Book b = deserialize_book(v.at(i));
        if (!b.id.empty()) out->push_back(std::move(b));
    }
    return true;
}

bool save_book_speeds(const std::map<std::string, double>& speeds) {
    if (!make_dirs(data_dir())) return false;
    std::string out = "[";
    bool first = true;
    for (const auto& kv : speeds) {
        if (kv.first.empty()) continue;
        if (!first) out += ",";
        first = false;
        out += "{\"id\":" + json_write_string(kv.first) + ",\"speed\":" +
               json_write_number(kv.second) + "}";
    }
    out += "]\n";
    return write_atomic(speeds_path(), out);
}

bool load_book_speeds(std::map<std::string, double>* out) {
    if (!out) return false;
    out->clear();
    std::ifstream in(speeds_path());
    if (!in) return true;
    const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    JsonValue v;
    std::string err;
    if (!json_parse(text, &v, &err) || !v.is_array()) return false;
    for (size_t i = 0; i < v.size(); ++i) {
        const auto& entry = v.at(i);
        const auto* id = entry.member("id");
        const auto* sp = entry.member("speed");
        if (id && sp && !id->as_string().empty()) {
            (*out)[id->as_string()] = sp->as_double(1.0);
        }
    }
    return true;
}

bool save_offline_book_meta(const Book& book) {
    if (book.id.empty()) return false;
    const std::string dir = books_dir() + "/" + book.id;
    if (!make_dirs(dir)) return false;
    return write_atomic(dir + "/meta.json", serialize_book(book) + "\n");
}

std::vector<Book> load_offline_books() {
    std::vector<Book> result;
    const std::string root = books_dir();
    DIR* dir = ::opendir(root.c_str());
    if (!dir) return result;

    while (const struct dirent* ent = ::readdir(dir)) {
        if (ent->d_name[0] == '.') continue;
        const std::string id = ent->d_name;
        const std::string bdir = root + "/" + id;
        const std::string mp3 = bdir + "/book.mp3";
        struct stat st {};
        if (::stat(mp3.c_str(), &st) != 0 || st.st_size <= 0) continue;

        Book book;
        bool parsed = false;
        for (const std::string& cand : {bdir + "/meta.json", bdir + "/book.json"}) {
            std::ifstream in(cand);
            if (!in) continue;
            const std::string text((std::istreambuf_iterator<char>(in)),
                                   std::istreambuf_iterator<char>());
            JsonValue v;
            std::string err;
            if (json_parse(text, &v, &err) && v.is_object()) {
                book = deserialize_book(v);
                if (book.id.empty()) book.id = id;
                parsed = true;
                break;
            }
        }
        if (!parsed) {
            book.id = id;
            book.title = id;
        }
        book.downloaded = true;
        result.push_back(std::move(book));
    }
    ::closedir(dir);
    return result;
}

}  // namespace az::data
