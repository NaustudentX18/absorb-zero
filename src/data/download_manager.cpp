#include "download_manager.h"

#include "http.h"
#include "json.h"

#include <cstdlib>
#include <fstream>
#include <sys/stat.h>

namespace az::data {
namespace {

std::string home_dir() {
    if (const char* home = std::getenv("HOME")) return home;
    return "/tmp";
}

std::string books_dir() { return home_dir() + "/.local/share/absorb-zero/books"; }

}  // namespace

std::string DownloadManager::local_path(const std::string& item_id) const {
    return books_dir() + "/" + item_id + "/book.mp3";
}

bool DownloadManager::is_downloaded(const std::string& item_id) const {
    struct stat st {};
    return stat(local_path(item_id).c_str(), &st) == 0 && st.st_size > 1024;
}

DownloadState DownloadManager::state_of(const std::string& item_id) const {
    if (is_downloaded(item_id)) return DownloadState::Ready;
    if (item_id == active_id_) return state_;
    return DownloadState::Idle;
}
void DownloadManager::start(const std::string& stream_base, const std::string& item_id,
                            const std::string& token) {
    if (is_downloaded(item_id)) {
        state_ = DownloadState::Ready;
        active_id_ = item_id;
        return;
    }
    active_id_ = item_id;
    state_ = DownloadState::Transferring;
    error_.clear();
    Http http;
    const auto file = http.get(stream_base + "/items/" + item_id + "/download/file?token=" +
                               Http::url_encode(token));
    if (file.status != 200 || file.body.size() < 128) {
        state_ = DownloadState::Failed;
        error_ = "download HTTP " + std::to_string(file.status);
        return;
    }
    const std::string dir = books_dir() + "/" + item_id;
    mkdir((home_dir() + "/.local").c_str(), 0755);
    mkdir((home_dir() + "/.local/share").c_str(), 0755);
    mkdir((home_dir() + "/.local/share/absorb-zero").c_str(), 0755);
    mkdir(books_dir().c_str(), 0755);
    mkdir(dir.c_str(), 0755);
    const std::string dest = local_path(item_id);
    std::ofstream out(dest, std::ios::binary);
    if (!out) {
        state_ = DownloadState::Failed;
        error_ = "cannot write download";
        return;
    }
    out.write(file.body.data(), static_cast<std::streamsize>(file.body.size()));
    state_ = DownloadState::Ready;
}

}  // namespace az::data
