#pragma once

#include <string>

namespace az::data {

enum class DownloadState { Idle, Queued, Transcoding, Transferring, Ready, Failed };

class DownloadManager {
public:
    void start(const std::string& stream_base, const std::string& item_id, const std::string& token);
    DownloadState state_of(const std::string& item_id) const;
    bool is_downloaded(const std::string& item_id) const;
    std::string local_path(const std::string& item_id) const;
    std::string last_error() const { return error_; }

private:
    std::string error_;
    std::string active_id_;
    DownloadState state_ = DownloadState::Idle;
};

}  // namespace az::data
