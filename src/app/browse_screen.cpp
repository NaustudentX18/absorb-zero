// Browse screens: authors, series and collections.
//
// Absorb lets the reader walk from a book to its author, series or collection
// and back to a list of books. Audiobookshelf exposes the same three entities,
// so the screens mirror the upstream flow: pick an entity, see its books.

#include "screens.h"

#include <algorithm>
#include <cstdio>

namespace az::app {

void draw_list_screen(lv_obj_t* scr, const std::string& title,
                      const std::vector<std::string>& rows,
                      const std::vector<std::string>& details, int selected,
                      const std::string& footer) {
    // The overlay covers the tab strip: it is a pushed screen, not a tab.
    fill(scr, 0, 0, kScreenW, kScreenH, bg_color());
    label(scr, 4, 2, kScreenW - 8, title.c_str(), accent_color());
    fill(scr, 0, kTabH, kScreenW, 1, border_color());

    const int body = kScreenH - kTabH - 14;
    int y = kTabH + 4;
    const int start = selected < 0 ? 0 : std::max(0, selected - 6);
    // A row is 18 pixels tall, so the last one has to start early enough to
    // finish above the footer.
    for (int i = start; i < static_cast<int>(rows.size()) && y + 18 <= kTabH + 4 + body; ++i) {
        const bool sel = i == selected;
        if (sel) fill(scr, 2, y - 1, kScreenW - 4, 16, sel_color());
        label(scr, 6, y, 196, rows[static_cast<size_t>(i)].c_str(),
              sel ? text_primary() : text_secondary());
        if (i < static_cast<int>(details.size()) && !details[static_cast<size_t>(i)].empty()) {
            label(scr, 204, y, 112, details[static_cast<size_t>(i)].c_str(), text_muted());
        }
        y += 18;
    }
    if (rows.empty()) label(scr, 8, kTabH + 10, kScreenW - 16, "Nothing here yet", text_secondary());

    if (!footer.empty()) label(scr, 2, kScreenH - 12, kScreenW - 4, footer.c_str(), text_muted());
}

namespace {

// Fills the overlay rows from a list of entities.
template <typename Entity>
void fill_entity_rows(const std::vector<Entity>& entities, std::vector<std::string>* lines,
                      std::vector<std::string>* details) {
    lines->clear();
    details->clear();
    for (const auto& entity : entities) {
        lines->push_back(entity.name);
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%d", entity.book_count);
        details->emplace_back(buf);
    }
}

// Fills the overlay rows from a list of books.
void fill_book_rows(const std::vector<az::data::Book>& books, std::vector<std::string>* lines,
                    std::vector<std::string>* details) {
    lines->clear();
    details->clear();
    for (const auto& book : books) {
        lines->push_back(book.title);
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%d min", static_cast<int>(book.duration / 60.0));
        details->emplace_back(buf);
    }
}

}  // namespace

bool open_authors(Shell* shell) {
    if (!shell) return false;
    std::string err;
    if (!shell->client.list_authors(shell->settings.library_id, &shell->authors, &err)) {
        shell->status = err.empty() ? "Cannot list authors" : err;
        return false;
    }
    // Authors with no books in the library are noise; Absorb hides them too.
    shell->authors.erase(std::remove_if(shell->authors.begin(), shell->authors.end(),
                                        [](const az::data::Author& a) { return a.book_count <= 0; }),
                         shell->authors.end());
    std::sort(shell->authors.begin(), shell->authors.end(),
              [](const az::data::Author& a, const az::data::Author& b) {
                  return a.name < b.name;
              });
    shell->overlay_lines.clear();
    shell->overlay_details.clear();
    fill_entity_rows(shell->authors, &shell->overlay_lines, &shell->overlay_details);
    shell->overlay_title = "Authors";
    shell->overlay_parent = Overlay::None;
    shell->overlay = Overlay::Authors;
    shell->overlay_row = 0;
    return true;
}

bool open_series(Shell* shell) {
    if (!shell) return false;
    std::string err;
    if (!shell->client.list_series(shell->settings.library_id, &shell->series, &err)) {
        shell->status = err.empty() ? "Cannot list series" : err;
        return false;
    }
    shell->series.erase(std::remove_if(shell->series.begin(), shell->series.end(),
                                       [](const az::data::Series& s) { return s.book_count <= 0; }),
                        shell->series.end());
    std::sort(shell->series.begin(), shell->series.end(),
              [](const az::data::Series& a, const az::data::Series& b) { return a.name < b.name; });
    shell->overlay_lines.clear();
    shell->overlay_details.clear();
    fill_entity_rows(shell->series, &shell->overlay_lines, &shell->overlay_details);
    shell->overlay_title = "Series";
    shell->overlay_parent = Overlay::None;
    shell->overlay = Overlay::Series;
    shell->overlay_row = 0;
    return true;
}

bool open_collections(Shell* shell) {
    if (!shell) return false;
    std::string err;
    if (!shell->client.list_collections(shell->settings.library_id, &shell->collections, &err)) {
        shell->status = err.empty() ? "Cannot list collections" : err;
        return false;
    }
    std::sort(shell->collections.begin(), shell->collections.end(),
              [](const az::data::Collection& a, const az::data::Collection& b) {
                  return a.name < b.name;
              });
    shell->overlay_lines.clear();
    shell->overlay_details.clear();
    for (const auto& collection : shell->collections) {
        shell->overlay_lines.push_back(collection.name);
        shell->overlay_details.emplace_back();
    }
    shell->overlay_title = "Collections";
    shell->overlay_parent = Overlay::None;
    shell->overlay = Overlay::Collections;
    shell->overlay_row = 0;
    return true;
}

bool open_books_of(Shell* shell, Overlay overlay, const std::string& entity_id,
                   const std::string& entity_name) {
    if (!shell) return false;
    std::string err;
    std::vector<az::data::Book> books;
    switch (overlay) {
        case Overlay::AuthorBooks:
            if (!shell->client.books_by_author(shell->settings.library_id, entity_id, &books, &err)) {
                shell->status = err.empty() ? "Cannot load author" : err;
                return false;
            }
            break;
        case Overlay::SeriesBooks:
            if (!shell->client.books_by_series(shell->settings.library_id, entity_id, &books, &err)) {
                shell->status = err.empty() ? "Cannot load series" : err;
                return false;
            }
            break;
        case Overlay::CollectionBooks:
            if (!shell->client.books_by_collection(entity_id, &books, &err)) {
                shell->status = err.empty() ? "Cannot load collection" : err;
                return false;
            }
            break;
        default:
            return false;
    }
    shell->overlay_books = std::move(books);
    shell->overlay_lines.clear();
    shell->overlay_details.clear();
    fill_book_rows(shell->overlay_books, &shell->overlay_lines, &shell->overlay_details);
    shell->overlay_title = entity_name;
    if (shell->overlay == Overlay::Authors || shell->overlay == Overlay::Series ||
        shell->overlay == Overlay::Collections) {
        shell->overlay_parent = shell->overlay;
    } else {
        shell->overlay_parent = Overlay::None;
    }
    shell->overlay = overlay;
    shell->overlay_row = 0;
    return true;
}

}  // namespace az::app
