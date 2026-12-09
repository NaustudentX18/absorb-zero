#include "cover_cache.h"

#include "http.h"

#include <algorithm>
#include <cstdlib>
#include <dirent.h>
#include <fstream>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace az::data {
namespace {

std::string home_dir() {
    if (const char* home = std::getenv("HOME")) return home;
    return "/tmp";
}

bool write_atomic(const std::string& path, const std::string& bytes) {
    const std::string tmp = path + ".tmp";
    std::ofstream out(tmp, std::ios::binary);
    if (!out) return false;
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    out.close();
    if (!out) return false;
    return std::rename(tmp.c_str(), path.c_str()) == 0;
}

}  // namespace

CoverCache::CoverCache(std::string stream_base, std::string token)
    : stream_base_(std::move(stream_base)), token_(std::move(token)) {
    while (!stream_base_.empty() && stream_base_.back() == '/') stream_base_.pop_back();
}

std::string CoverCache::cache_dir() const {
    return home_dir() + "/.config/absorb-zero/covers";
}

std::string CoverCache::path_for(const std::string& item_id, int width) const {
    return cache_dir() + "/" + item_id + "-" + std::to_string(width) + ".jpg";
}

std::string CoverCache::cached(const std::string& item_id, int width) const {
    const std::string dest = path_for(item_id, width);
    struct stat st {};
    if (stat(dest.c_str(), &st) == 0 && st.st_size > 32) return dest;
    return {};
}

bool CoverCache::ensure(const std::string& item_id, int width, std::string* path, std::string* error) {
    const std::string dest = path_for(item_id, width);
    if (path) *path = dest;
    struct stat st {};
    if (stat(dest.c_str(), &st) == 0 && st.st_size > 32) return true;
    mkdir((home_dir() + "/.config").c_str(), 0755);
    mkdir((home_dir() + "/.config/absorb-zero").c_str(), 0755);
    mkdir(cache_dir().c_str(), 0755);
    Http http;
    const std::string url = stream_base_ + "/items/" + item_id + "/cover?w=" + std::to_string(width) +
                            "&token=" + Http::url_encode(token_);
    const auto res = http.get(url);
    if (res.status != 200 || res.body.size() < 32) {
        if (error) *error = "cover HTTP " + std::to_string(res.status);
        return false;
    }
    if (!write_atomic(dest, res.body)) {
        if (error) *error = "cover write failed";
        return false;
    }
    return true;
}

void CoverCache::prune(int max_mb) const {
    if (max_mb <= 0) return;
    const unsigned long long limit = static_cast<unsigned long long>(max_mb) * 1024ull * 1024ull;
    const std::string dir_path = cache_dir();
    DIR* dir = ::opendir(dir_path.c_str());
    if (!dir) return;

    struct Entry {
        std::string path;
        unsigned long long size;
        time_t mtime;
    };
    std::vector<Entry> entries;
    unsigned long long total = 0;
    while (const struct dirent* ent = ::readdir(dir)) {
        if (ent->d_name[0] == '.') continue;
        const std::string p = dir_path + "/" + ent->d_name;
        struct stat st {};
        if (::stat(p.c_str(), &st) == 0 && S_ISREG(st.st_mode)) {
            const auto sz = static_cast<unsigned long long>(st.st_size);
            total += sz;
            entries.push_back({p, sz, st.st_mtime});
        }
    }
    ::closedir(dir);

    if (total <= limit) return;
    std::sort(entries.begin(), entries.end(),
              [](const Entry& a, const Entry& b) { return a.mtime < b.mtime; });
    for (const auto& entry : entries) {
        if (total <= limit) break;
        if (::unlink(entry.path.c_str()) == 0) {
            total -= entry.size;
        }
    }
}

}  // namespace az::data
