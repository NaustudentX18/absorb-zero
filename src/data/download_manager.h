// SPDX-FileCopyrightText: 2026 ShelfCast contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

namespace sc::data {

// The lifecycle of one book download.
enum class DownloadState { Idle, Queued, Transcoding, Transferring, Ready, Failed };

// One download as the UI sees it.
struct DownloadEntry {
    std::string item_id;
    std::string title;
    std::string author;
    DownloadState state = DownloadState::Idle;
    unsigned long long bytes_total = 0;
    unsigned long long bytes_done = 0;
    std::string error;
};

// Downloads books from the shelfcast-streamd proxy for offline playback.
//
// The device has little memory, so nothing is ever buffered whole: the file
// is streamed from the socket into a ".part" file and hashed as it arrives.
// The work runs on a background thread; the UI only ever reads state.
class DownloadManager {
public:
    // `stream_base` is the proxy's base URL, `token` its access token. The
    // token is never written to disk nor included in an error message.
    DownloadManager(std::string stream_base, std::string token);
    ~DownloadManager();

    // Starts (or restarts) a download. Returns immediately: the work happens
    // on a worker thread.
    void start(const std::string& item_id, const std::string& title, const std::string& author);
    // Cancels an active download and removes its partial file.
    void cancel(const std::string& item_id);

    DownloadState state_of(const std::string& item_id) const;
    bool is_downloaded(const std::string& item_id) const;
    std::string local_path(const std::string& item_id) const;

    unsigned long long bytes_done(const std::string& item_id) const;
    unsigned long long bytes_total(const std::string& item_id) const;

    // Every known download: the persisted manifest plus anything active now.
    std::vector<DownloadEntry> entries() const;
    // Deletes the stored file and the manifest entry.
    bool remove(const std::string& item_id);

    unsigned long long free_space_bytes() const;
    std::string last_error() const;

private:
    struct Pending {
        std::string item_id;
        std::string title;
        std::string author;
    };

    void worker_loop();
    void run_download(const Pending& job);
    void set_state(const std::string& item_id, DownloadState state);
    void fail(const std::string& item_id, const std::string& message);
    void write_manifest(const std::string& item_id, const std::string& title,
                        const std::string& author, unsigned long long size,
                        const std::string& sha256);

    std::string stream_base_;
    std::string token_;

    mutable std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<Pending> queue_;
    std::map<std::string, DownloadEntry> live_;
    std::set<std::string> cancelled_;
    std::string last_error_;
    bool stopping_ = false;
    std::thread worker_;
};

}  // namespace sc::data
