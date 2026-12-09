#pragma once

#include "models.h"

#include <array>
#include <string>
#include <vector>

namespace az::data {

struct DayBucket {
    std::string date;       // YYYY-MM-DD
    std::string label;      // M, T, W, T, F, S, S
    double seconds = 0.0;
};

struct ListeningSummary {
    double today_seconds = 0.0;
    double week_seconds = 0.0;
    int active_days = 0;
    int current_streak = 0;
    int longest_streak = 0;
    std::array<DayBucket, 7> last_7_days{};
};

// Computes streak, today's total, weekly total, and the 7-day activity chart
// from Audiobookshelf listening sessions. `today` must be YYYY-MM-DD (empty
// uses local system clock).
ListeningSummary compute_listening_summary(const std::vector<ListeningSession>& sessions,
                                           const std::string& today = "");

}  // namespace az::data
