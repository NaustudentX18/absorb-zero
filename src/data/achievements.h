#pragma once

#include <string>
#include <vector>

namespace az::data {

// Offline badge engine. The upstream Absorb app fetches a badge catalogue from its
// BookOrbit server, which is not reachable offline, so the catalogue is computed
// locally from the user's own listening data while keeping Absorb's category,
// rarity and tier-set vocabulary.

enum class AchievementCategory { Reading, Library, Exploration, Dedication, Devices };
enum class AchievementRarity { Common, Rare, Epic, Legendary };

struct AchievementTier {
    std::string name;        // e.g. "First Listen"
    std::string description; // e.g. "Finish your first book"
    double threshold = 0;    // the value that unlocks this tier
    double progress = 0;     // current value toward the tier
    bool earned = false;
    AchievementRarity rarity = AchievementRarity::Common;
};

struct AchievementSet {
    std::string key;         // Absorb set key, see below
    std::string unit;        // Absorb unit, see below
    AchievementCategory category = AchievementCategory::Reading;
    std::vector<AchievementTier> tiers; // lowest tier first
};

struct AchievementInputs {
    int books_finished = 0;
    int books_added = 0;
    double hours_listened = 0;
    int active_days = 0;
    int current_streak = 0;
    int longest_streak = 0;
    int notes = 0;
    int long_books = 0;                 // books at least 10 hours long
    std::vector<std::string> genres;    // distinct genres the user has
    std::vector<std::string> languages; // distinct languages the user has
};

// Builds the full badge catalogue for the given inputs. Sets are returned in a stable
// order: Reading, Library, Exploration, Dedication, Devices (no Devices set is
// defined); within a category the upstream Absorb table order is kept.
std::vector<AchievementSet> compute_achievements(const AchievementInputs& in);

// Counts the earned tiers across all sets.
int achievements_earned(const std::vector<AchievementSet>& sets);

}  // namespace az::data
