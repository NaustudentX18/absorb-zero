#include "listening_stats.h"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <map>
#include <set>

namespace az::data {
namespace {

bool parse_date(const std::string& s, int* y, int* m, int* d) {
    if (s.size() < 10) return false;
    if (std::sscanf(s.c_str(), "%4d-%2d-%2d", y, m, d) != 3) return false;
    return *y >= 1970 && *m >= 1 && *m <= 12 && *d >= 1 && *d <= 31;
}

std::time_t to_day_epoch(int y, int m, int d) {
    std::tm tm_val{};
    tm_val.tm_year = y - 1900;
    tm_val.tm_mon = m - 1;
    tm_val.tm_mday = d;
    tm_val.tm_hour = 12;
    return std::mktime(&tm_val);
}

std::string format_day(std::time_t t, char* weekday_initial) {
    std::tm tm_val{};
    localtime_r(&t, &tm_val);
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", tm_val.tm_year + 1900, tm_val.tm_mon + 1,
                  tm_val.tm_mday);
    if (weekday_initial) {
        static const char kDays[] = {'S', 'M', 'T', 'W', 'T', 'F', 'S'};
        *weekday_initial = (tm_val.tm_wday >= 0 && tm_val.tm_wday < 7) ? kDays[tm_val.tm_wday] : '?';
    }
    return buf;
}

std::string today_date_string() {
    const std::time_t now = std::time(nullptr);
    return format_day(now, nullptr);
}

}  // namespace

ListeningSummary compute_listening_summary(const std::vector<ListeningSession>& sessions,
                                           const std::string& today) {
    ListeningSummary out;
    const std::string today_str = today.empty() ? today_date_string() : today;
    int ty = 0, tm = 0, td = 0;
    if (!parse_date(today_str, &ty, &tm, &td)) {
        return out;
    }
    const std::time_t today_epoch = to_day_epoch(ty, tm, td);

    std::map<std::string, double> by_day;
    for (const auto& s : sessions) {
        if (s.date.size() < 10 || s.seconds <= 0.0) continue;
        by_day[s.date.substr(0, 10)] += s.seconds;
    }
    out.active_days = static_cast<int>(by_day.size());
    if (const auto it = by_day.find(today_str); it != by_day.end()) {
        out.today_seconds = it->second;
    }

    // Last 7 days ending today (oldest at index 0, today at index 6).
    for (int i = 0; i < 7; ++i) {
        const int offset = i - 6;
        const std::time_t day_t = today_epoch + static_cast<std::time_t>(offset) * 86400;
        char wday = '?';
        const std::string dstr = format_day(day_t, &wday);
        out.last_7_days[static_cast<size_t>(i)].date = dstr;
        out.last_7_days[static_cast<size_t>(i)].label = std::string(1, wday);
        if (const auto it = by_day.find(dstr); it != by_day.end()) {
            out.last_7_days[static_cast<size_t>(i)].seconds = it->second;
            out.week_seconds += it->second;
        }
    }

    // Convert active days to sorted day numbers (days since epoch) for streak calculation.
    std::vector<long> active_day_nums;
    active_day_nums.reserve(by_day.size());
    for (const auto& kv : by_day) {
        int y = 0, m = 0, d = 0;
        if (kv.second >= 10.0 && parse_date(kv.first, &y, &m, &d)) {
            const long day_num = static_cast<long>(to_day_epoch(y, m, d) / 86400);
            active_day_nums.push_back(day_num);
        }
    }
    std::sort(active_day_nums.begin(), active_day_nums.end());
    active_day_nums.erase(std::unique(active_day_nums.begin(), active_day_nums.end()),
                          active_day_nums.end());

    int run = 0;
    long prev = -1;
    for (long dn : active_day_nums) {
        if (prev >= 0 && dn == prev + 1) {
            ++run;
        } else {
            run = 1;
        }
        out.longest_streak = std::max(out.longest_streak, run);
        prev = dn;
    }

    // Current streak: consecutive active days ending today or yesterday.
    const long today_num = static_cast<long>(today_epoch / 86400);
    std::set<long> active_set(active_day_nums.begin(), active_day_nums.end());
    long cursor = active_set.count(today_num) ? today_num : (today_num - 1);
    while (active_set.count(cursor)) {
        ++out.current_streak;
        --cursor;
    }

    return out;
}

}  // namespace az::data
