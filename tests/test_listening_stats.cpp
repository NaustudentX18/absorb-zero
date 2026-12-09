// Host unit test for listening streak & 7-day activity chart math.
#include "data/listening_stats.h"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>

int main() {
    std::vector<az::data::ListeningSession> sessions = {
        {"2026-12-09", 1800.0, "Author A"},
        {"2026-12-09", 600.0, "Author B"},
        {"2026-12-08", 1200.0, "Author A"},
        {"2026-12-07", 900.0, "Author A"},
        // Gap on 2026-12-06
        {"2026-12-05", 3600.0, "Author C"},
        {"2026-12-04", 3600.0, "Author C"},
        {"2026-12-03", 3600.0, "Author C"},
        {"2026-12-02", 3600.0, "Author C"},
    };

    const auto sum = az::data::compute_listening_summary(sessions, "2026-12-09");
    assert(std::fabs(sum.today_seconds - 2400.0) < 0.01);
    assert(sum.active_days == 7);
    assert(sum.current_streak == 3);
    assert(sum.longest_streak == 4);
    assert(sum.last_7_days[6].date == "2026-12-09");
    assert(std::fabs(sum.last_7_days[6].seconds - 2400.0) < 0.01);
    assert(sum.last_7_days[3].date == "2026-12-06");
    assert(sum.last_7_days[3].seconds == 0.0);
    assert(std::fabs(sum.week_seconds - 15300.0) < 0.01);

    // Streak continues if today has no listening yet, as long as yesterday did.
    const auto sum_yesterday = az::data::compute_listening_summary(
        {{"2026-12-08", 600.0, "A"}, {"2026-12-07", 600.0, "A"}}, "2026-12-09");
    assert(sum_yesterday.current_streak == 2);

    std::printf("PASS test_listening_stats\n");
    return 0;
}
