#include "data/achievements.h"

#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

using az::data::AchievementCategory;
using az::data::AchievementInputs;
using az::data::AchievementRarity;
using az::data::AchievementSet;
using az::data::AchievementTier;

namespace {

const AchievementSet* find_set(const std::vector<AchievementSet>& sets, const std::string& key) {
    for (const AchievementSet& set : sets) {
        if (set.key == key) return &set;
    }
    return nullptr;
}

const AchievementTier* find_tier(const AchievementSet& set, const std::string& name) {
    for (const AchievementTier& tier : set.tiers) {
        if (tier.name == name) return &tier;
    }
    return nullptr;
}

bool tier_earned(const std::vector<AchievementSet>& sets, const std::string& set_key,
                 const std::string& tier_name) {
    const AchievementSet* set = find_set(sets, set_key);
    if (!set) return false;
    const AchievementTier* tier = find_tier(*set, tier_name);
    return tier && tier->earned;
}

int count_earned_in(const std::vector<AchievementSet>& sets, const std::string& set_key) {
    const AchievementSet* set = find_set(sets, set_key);
    if (!set) return -1;
    int n = 0;
    for (const AchievementTier& tier : set->tiers) {
        if (tier.earned) ++n;
    }
    return n;
}

}  // namespace

int main() {
    // Zeroed input: the full catalogue exists, nothing is earned.
    AchievementInputs zero;
    std::vector<AchievementSet> sets = az::data::compute_achievements(zero);
    assert(sets.size() == 8);

    // Sets are ordered by category: Reading, Library, Exploration, Dedication.
    const std::vector<std::string> expected_order = {
        "books_finished", "hours_read", "long_book", "annotator",  // Reading
        "library_builder",                                       // Library
        "genre_explorer", "polyglot",                            // Exploration
        "streak",                                                // Dedication
    };
    const std::vector<std::string> expected_units = {
        "books", "hours", "pages", "annotations", "books", "genres", "languages", "days"};
    for (size_t i = 0; i < expected_order.size(); ++i) {
        assert(sets[i].key == expected_order[i]);
        assert(sets[i].unit == expected_units[i]);
        assert(!sets[i].tiers.empty());
    }
    assert(sets[0].category == AchievementCategory::Reading);
    assert(sets[4].category == AchievementCategory::Library);
    assert(sets[5].category == AchievementCategory::Exploration);
    assert(sets[7].category == AchievementCategory::Dedication);
    assert(az::data::achievements_earned(sets) == 0);

    // Every tier carries a description and the expected rarity vocabulary.
    const AchievementSet* books = find_set(sets, "books_finished");
    assert(books != nullptr);
    assert(books->tiers.size() == 5);
    assert(books->tiers[0].name == "First Listen");
    assert(books->tiers[0].description == "Finish your first book");
    assert(books->tiers[0].rarity == AchievementRarity::Common);
    assert(books->tiers[2].rarity == AchievementRarity::Rare);
    assert(books->tiers[3].rarity == AchievementRarity::Epic);
    assert(books->tiers[4].rarity == AchievementRarity::Legendary);
    for (const AchievementSet& set : sets) {
        for (const AchievementTier& tier : set.tiers) {
            assert(!tier.description.empty());
            assert(tier.threshold > 0);
        }
    }

    // Tier thresholds ascend inside every set.
    for (const AchievementSet& set : sets) {
        for (size_t i = 1; i < set.tiers.size(); ++i) {
            assert(set.tiers[i - 1].threshold < set.tiers[i].threshold);
        }
    }

    // One finished book earns exactly the first books_finished tier.
    AchievementInputs one_book;
    one_book.books_finished = 1;
    std::vector<AchievementSet> s1 = az::data::compute_achievements(one_book);
    assert(count_earned_in(s1, "books_finished") == 1);
    assert(tier_earned(s1, "books_finished", "First Listen"));
    assert(!tier_earned(s1, "books_finished", "Getting Serious"));
    assert(az::data::achievements_earned(s1) == 1);

    // 250 finished books earns all five books_finished tiers.
    AchievementInputs many;
    many.books_finished = 250;
    std::vector<AchievementSet> s250 = az::data::compute_achievements(many);
    assert(count_earned_in(s250, "books_finished") == 5);
    assert(tier_earned(s250, "books_finished", "Library Owner"));
    assert(az::data::achievements_earned(s250) == 5);

    // A 30 day streak earns the first three streak tiers but not the fourth.
    AchievementInputs streak;
    streak.current_streak = 30;
    std::vector<AchievementSet> ss = az::data::compute_achievements(streak);
    assert(count_earned_in(ss, "streak") == 3);
    assert(tier_earned(ss, "streak", "Three in a Row"));
    assert(tier_earned(ss, "streak", "Week Streak"));
    assert(tier_earned(ss, "streak", "Month Streak"));
    assert(!tier_earned(ss, "streak", "Century of Days"));

    // 99.5 hours is short of the 100 hour tier.
    AchievementInputs hours;
    hours.hours_listened = 99.5;
    std::vector<AchievementSet> sh = az::data::compute_achievements(hours);
    assert(tier_earned(sh, "hours_read", "Marathon Listener"));
    assert(!tier_earned(sh, "hours_read", "Century of Hours"));
    const AchievementSet* hour_set = find_set(sh, "hours_read");
    const AchievementTier* century = find_tier(*hour_set, "Century of Hours");
    assert(century != nullptr);
    assert(century->progress == 99.5);
    assert(!century->earned);

    // Five genres: Explorer yes, Connoisseur no.
    AchievementInputs genres;
    genres.genres = {"a", "b", "c", "d", "e"};
    std::vector<AchievementSet> sg = az::data::compute_achievements(genres);
    assert(tier_earned(sg, "genre_explorer", "Explorer"));
    assert(!tier_earned(sg, "genre_explorer", "Connoisseur"));

    // Three languages: Polyglot yes, Polymath no.
    AchievementInputs langs;
    langs.languages = {"x", "y", "z"};
    std::vector<AchievementSet> sl = az::data::compute_achievements(langs);
    assert(tier_earned(sl, "polyglot", "Polyglot"));
    assert(!tier_earned(sl, "polyglot", "Polymath"));

    // 100 notes earns all four annotator tiers.
    AchievementInputs notes;
    notes.notes = 100;
    std::vector<AchievementSet> sn = az::data::compute_achievements(notes);
    assert(count_earned_in(sn, "annotator") == 4);
    assert(tier_earned(sn, "annotator", "Scribe"));

    // Long books and library size feed their own sets.
    AchievementInputs longbooks;
    longbooks.long_books = 20;
    longbooks.books_added = 500;
    std::vector<AchievementSet> slb = az::data::compute_achievements(longbooks);
    assert(count_earned_in(slb, "long_book") == 3);
    assert(count_earned_in(slb, "library_builder") == 4);
    assert(tier_earned(slb, "library_builder", "Curator"));

    // A fully saturated input earns every tier in the catalogue.
    AchievementInputs full;
    full.books_finished = 250;
    full.books_added = 500;
    full.hours_listened = 500;
    full.current_streak = 100;
    full.notes = 100;
    full.long_books = 20;
    full.genres = {"g1", "g2", "g3", "g4", "g5", "g6", "g7", "g8", "g9", "g10",
                    "g11", "g12", "g13", "g14", "g15", "g16", "g17", "g18", "g19", "g20"};
    full.languages = {"l1", "l2", "l3", "l4", "l5", "l6", "l7", "l8", "l9", "l10"};
    std::vector<AchievementSet> sf = az::data::compute_achievements(full);
    int total_tiers = 0;
    for (const AchievementSet& set : sf) total_tiers += static_cast<int>(set.tiers.size());
    assert(total_tiers == 33);
    assert(az::data::achievements_earned(sf) == total_tiers);

    std::printf("PASS test_achievements\n");
    return 0;
}
