#pragma once

#include <string>

namespace az::data {

class CoverCache {
public:
    explicit CoverCache(std::string stream_base, std::string token);
    std::string cache_dir() const;
    std::string path_for(const std::string& item_id, int width) const;
    bool ensure(const std::string& item_id, int width, std::string* path, std::string* error);

private:
    std::string stream_base_;
    std::string token_;
};

}  // namespace az::data
