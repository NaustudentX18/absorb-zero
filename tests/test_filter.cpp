#include "data/filter.h"

#include <cassert>
#include <string>

int main() {
    using sc::data::Book;
    using sc::data::FilterState;
    Book a;
    a.id = "1";
    a.title = "Zebra";
    a.author = "Ann";
    a.finished = false;
    a.progress = 0.1f;
    a.progress_seconds = 10;
    Book b;
    b.id = "2";
    b.title = "Apple";
    b.author = "Bob";
    b.finished = true;
    b.progress = 1.0f;
    Book c;
    c.id = "3";
    c.title = "Mango";
    c.author = "Ann";
    c.finished = false;
    c.progress = 0.5f;
    c.progress_seconds = 20;
    std::vector<Book> all{a, b, c};

    FilterState by_title;
    by_title.sort_key = "title";
    auto sorted = sc::data::apply_filter(all, by_title);
    assert(sorted.size() == 3);
    assert(sorted[0].title == "Apple");
    assert(sorted[2].title == "Zebra");

    FilterState finished;
    finished.finished_only = true;
    auto done = sc::data::apply_filter(all, finished);
    assert(done.size() == 1 && done[0].id == "2");

    FilterState progress;
    progress.in_progress_only = true;
    auto mid = sc::data::apply_filter(all, progress);
    assert(mid.size() == 2);

    FilterState author;
    author.author = "Ann";
    auto ann = sc::data::apply_filter(all, author);
    assert(ann.size() == 2);
    return 0;
}
