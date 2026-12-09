#include "achievements.h"

#include <algorithm>
#include <cstring>
#include <set>

namespace sc::data {
namespace {

struct TierSpec {
    const char* name;
    const char* description;
    double threshold;
    AchievementRarity rarity;
};

struct SetSpec {
    const char* key;
    const char* unit;
    AchievementCategory category;
    const TierSpec* tiers;
    int tier_count;
};

// Built-in listening badge sets. Tier thresholds ascend; the set order here follows the
// upstream table and is re-ordered by category when the catalogue is built.
const TierSpec kBooksFinishedTiers[] = {
    {"First Listen", "Finish your first book", 1, AchievementRarity::Common},
    {"Getting Serious", "Finish 10 books", 10, AchievementRarity::Common},
    {"Bookworm", "Finish 50 books", 50, AchievementRarity::Rare},
    {"Centurion", "Finish 100 books", 100, AchievementRarity::Epic},
    {"Library Owner", "Finish 250 books", 250, AchievementRarity::Legendary},
};

const TierSpec kHoursReadTiers[] = {
    {"First Hour", "Listen for 1 hour", 1, AchievementRarity::Common},
    {"Ten Hours In", "Listen for 10 hours", 10, AchievementRarity::Common},
    {"Marathon Listener", "Listen for 50 hours", 50, AchievementRarity::Rare},
    {"Century of Hours", "Listen for 100 hours", 100, AchievementRarity::Epic},
    {"Time Lord", "Listen for 500 hours", 500, AchievementRarity::Legendary},
};

const TierSpec kStreakTiers[] = {
    {"Three in a Row", "Read for 3 days in a row", 3, AchievementRarity::Common},
    {"Week Streak", "Read for 7 days in a row", 7, AchievementRarity::Rare},
    {"Month Streak", "Read for 30 days in a row", 30, AchievementRarity::Epic},
    {"Century of Days", "Read for 100 days in a row", 100, AchievementRarity::Legendary},
};

const TierSpec kLongBookTiers[] = {
    {"Deep Dive", "Finish 1 long book", 1, AchievementRarity::Common},
    {"Long Haul", "Finish 5 long books", 5, AchievementRarity::Rare},
    {"Abyss", "Finish 20 long books", 20, AchievementRarity::Epic},
};

const TierSpec kLibraryBuilderTiers[] = {
    {"Collector", "Add 10 books to your library", 10, AchievementRarity::Common},
    {"Librarian", "Add 50 books to your library", 50, AchievementRarity::Rare},
    {"Archivist", "Add 100 books to your library", 100, AchievementRarity::Epic},
    {"Curator", "Add 500 books to your library", 500, AchievementRarity::Legendary},
};

const TierSpec kAnnotatorTiers[] = {
    {"Annotator", "Write 1 annotation", 1, AchievementRarity::Common},
    {"Scholar", "Write 10 annotations", 10, AchievementRarity::Rare},
    {"Commentator", "Write 50 annotations", 50, AchievementRarity::Epic},
    {"Scribe", "Write 100 annotations", 100, AchievementRarity::Legendary},
};

const TierSpec kGenreExplorerTiers[] = {
    {"Curious", "Explore 3 genres", 3, AchievementRarity::Common},
    {"Explorer", "Explore 5 genres", 5, AchievementRarity::Rare},
    {"Connoisseur", "Explore 10 genres", 10, AchievementRarity::Epic},
    {"Omnivore", "Explore 20 genres", 20, AchievementRarity::Legendary},
};

const TierSpec kPolyglotTiers[] = {
    {"Bilingual", "Read in 2 languages", 2, AchievementRarity::Common},
    {"Polyglot", "Read in 3 languages", 3, AchievementRarity::Rare},
    {"Polymath", "Read in 5 languages", 5, AchievementRarity::Epic},
    {"Polyglot Pro", "Read in 10 languages", 10, AchievementRarity::Legendary},
};

const SetSpec kSets[] = {
    {"books_finished", "books", AchievementCategory::Reading, kBooksFinishedTiers,
     static_cast<int>(sizeof(kBooksFinishedTiers) / sizeof(kBooksFinishedTiers[0]))},
    {"hours_read", "hours", AchievementCategory::Reading, kHoursReadTiers,
     static_cast<int>(sizeof(kHoursReadTiers) / sizeof(kHoursReadTiers[0]))},
    {"streak", "days", AchievementCategory::Dedication, kStreakTiers,
     static_cast<int>(sizeof(kStreakTiers) / sizeof(kStreakTiers[0]))},
    {"long_book", "pages", AchievementCategory::Reading, kLongBookTiers,
     static_cast<int>(sizeof(kLongBookTiers) / sizeof(kLongBookTiers[0]))},
    {"library_builder", "books", AchievementCategory::Library, kLibraryBuilderTiers,
     static_cast<int>(sizeof(kLibraryBuilderTiers) / sizeof(kLibraryBuilderTiers[0]))},
    {"annotator", "annotations", AchievementCategory::Reading, kAnnotatorTiers,
     static_cast<int>(sizeof(kAnnotatorTiers) / sizeof(kAnnotatorTiers[0]))},
    {"genre_explorer", "genres", AchievementCategory::Exploration, kGenreExplorerTiers,
     static_cast<int>(sizeof(kGenreExplorerTiers) / sizeof(kGenreExplorerTiers[0]))},
    {"polyglot", "languages", AchievementCategory::Exploration, kPolyglotTiers,
     static_cast<int>(sizeof(kPolyglotTiers) / sizeof(kPolyglotTiers[0]))},
};

int category_rank(AchievementCategory c) {
    switch (c) {
        case AchievementCategory::Reading: return 0;
        case AchievementCategory::Library: return 1;
        case AchievementCategory::Exploration: return 2;
        case AchievementCategory::Dedication: return 3;
        case AchievementCategory::Devices: return 4;
    }
    return 5;
}

int distinct_count(const std::vector<std::string>& values) {
    std::set<std::string> unique(values.begin(), values.end());
    return static_cast<int>(unique.size());
}

double measured_value(const char* key, const AchievementInputs& in) {
    if (std::strcmp(key, "books_finished") == 0) return in.books_finished;
    if (std::strcmp(key, "hours_read") == 0) return in.hours_listened;
    if (std::strcmp(key, "streak") == 0) return in.current_streak;
    if (std::strcmp(key, "long_book") == 0) return in.long_books;
    if (std::strcmp(key, "library_builder") == 0) return in.books_added;
    if (std::strcmp(key, "annotator") == 0) return in.notes;
    if (std::strcmp(key, "genre_explorer") == 0) return distinct_count(in.genres);
    if (std::strcmp(key, "polyglot") == 0) return distinct_count(in.languages);
    return 0;
}

}  // namespace

std::vector<AchievementSet> compute_achievements(const AchievementInputs& in) {
    std::vector<AchievementSet> sets;
    sets.reserve(sizeof(kSets) / sizeof(kSets[0]));
    for (const SetSpec& spec : kSets) {
        AchievementSet set;
        set.key = spec.key;
        set.unit = spec.unit;
        set.category = spec.category;
        const double value = measured_value(spec.key, in);
        set.tiers.reserve(static_cast<size_t>(spec.tier_count));
        for (int i = 0; i < spec.tier_count; ++i) {
            const TierSpec& ts = spec.tiers[i];
            AchievementTier tier;
            tier.name = ts.name;
            tier.description = ts.description;
            tier.threshold = ts.threshold;
            tier.rarity = ts.rarity;
            tier.earned = value >= ts.threshold;
            // Progress is the measured value clamped to the tier's threshold, so a tier
            // reads as "full" once earned and never reports more than it can hold.
            tier.progress = std::max(0.0, std::min(value, ts.threshold));
            set.tiers.push_back(tier);
        }
        sets.push_back(std::move(set));
    }
    std::stable_sort(sets.begin(), sets.end(), [](const AchievementSet& a, const AchievementSet& b) {
        return category_rank(a.category) < category_rank(b.category);
    });
    return sets;
}

int achievements_earned(const std::vector<AchievementSet>& sets) {
    int count = 0;
    for (const AchievementSet& set : sets) {
        for (const AchievementTier& tier : set.tiers) {
            if (tier.earned) ++count;
        }
    }
    return count;
}

}  // namespace sc::data
