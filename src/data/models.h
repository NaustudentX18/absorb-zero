#pragma once

#include <string>
#include <vector>

namespace sc::data {

struct Chapter {
    double start = 0;
    double end = 0;
    std::string title;
};

struct Book {
    std::string id;
    std::string title;
    std::string subtitle;
    std::string author;
    std::string author_id;
    std::string series;
    std::string series_id;
    std::string series_sequence;
    std::string narrator;
    std::string description;
    std::string cover_url;
    std::string library_id;
    std::string publisher;
    std::string language;
    std::vector<std::string> genres;
    double duration = 0;
    int year = 0;
    int chapter_count = 0;
    std::vector<Chapter> chapters;
    float progress = 0;
    double progress_seconds = 0;
    bool finished = false;
    bool downloaded = false;
};

struct Library {
    std::string id;
    std::string name;
    std::string media_type;
};

enum class ShelfKind {
    ContinueListening,
    ContinueSeries,
    RecentlyAdded,
    RecentSeries,
    Discover,
    ListenAgain,
    NewestAuthors,
    Downloaded,
    Other,
};

struct Shelf {
    ShelfKind kind = ShelfKind::Other;
    std::string id;
    std::string title;
    std::string entity_type;  // book | series | authors
    std::vector<Book> books;
};

struct ListeningSession {
    std::string date;  // YYYY-MM-DD
    double seconds = 0;
    std::string author;
};

struct Bookmark {
    std::string id;
    std::string library_item_id;
    std::string title;
    double time = 0;
    std::string note;
};

struct Author {
    std::string id;
    std::string name;
    int book_count = 0;
};

struct Series {
    std::string id;
    std::string name;
    int book_count = 0;
};

struct Collection {
    std::string id;
    std::string name;
};

struct YearStats {
    double total_seconds = 0;
    int total_sessions = 0;
    int books_finished = 0;
    int books_listened = 0;
    std::string top_author;
    std::string top_genre;
};

}  // namespace sc::data
