#include "cover_cache.h"

#include "http.h"

#include <cstdlib>
#include <fstream>
#include <sys/stat.h>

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

}  // namespace az::data
