#pragma once

#include <string>

namespace az::data {

class CoverCache {
public:
    explicit CoverCache(std::string stream_base, std::string token);
    std::string cache_dir() const;
    std::string path_for(const std::string& item_id, int width) const;

    // The path of a cover that is already on the device, or an empty string
    // when it is not there yet. This never touches the network, so it is safe
    // to call while drawing.
    std::string cached(const std::string& item_id, int width) const;

    // Fetches a cover if it is not on the device yet. This talks to the
    // server, so it belongs in a background pass and not in a draw.
    bool ensure(const std::string& item_id, int width, std::string* path, std::string* error);

    // Enforces the maximum disk cache size in megabytes by deleting the
    // oldest cached covers first.
    void prune(int max_mb) const;

private:
    std::string stream_base_;
    std::string token_;
};

}  // namespace az::data
