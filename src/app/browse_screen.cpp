// Browse screens: authors, series and collections.

#include "screens.h"

#include <algorithm>
#include <cstdio>

namespace sc::app {

void draw_list_screen(lv_obj_t* scr, const std::string& title,
                      const std::vector<std::string>& rows,
                      const std::vector<std::string>& details, int selected,
                      const std::string& footer) {
    fill(scr, 0, 0, kScreenW, kScreenH, bg_color());
    fill(scr, 0, 0, kScreenW, kTabH, card_color());
    label_sized(scr, 6, 3, kScreenW - 12, 16, title.c_str(), accent_color(), font_12(), false);
    fill(scr, 0, kTabH, kScreenW, 1, border_color());

    const int body = kScreenH - kTabH - 15;
    int y = kTabH + 3;
    const int start = selected < 0 ? 0 : std::max(0, selected - 5);
    for (int i = start; i < static_cast<int>(rows.size()) && y + 17 <= kTabH + 3 + body; ++i) {
        const bool sel = i == selected;
        if (sel) {
            round_rect(scr, 3, y, kScreenW - 6, 16, 4, sel_color(), 1, accent_color());
        }
        const bool has_det =
            i < static_cast<int>(details.size()) && !details[static_cast<size_t>(i)].empty();
        const int main_w = has_det ? 196 : (kScreenW - 16);
        label_sized(scr, 8, y + 2, main_w, 13, rows[static_cast<size_t>(i)].c_str(),
                    sel ? text_primary() : text_secondary(), font_10(), false);
        if (has_det) {
            auto* det = label_sized(scr, 206, y + 2, 106, 13,
                                    details[static_cast<size_t>(i)].c_str(),
                                    sel ? accent_color() : text_muted(), font_10(), false);
            lv_obj_set_style_text_align(det, LV_TEXT_ALIGN_RIGHT, 0);
        }
        y += 18;
    }
    if (rows.empty()) {
        label_sized(scr, 8, kTabH + 12, kScreenW - 16, 16, "Nothing here yet", text_secondary(),
                    font_12(), false);
    }

    if (!footer.empty()) {
        fill(scr, 0, kScreenH - 13, kScreenW, 13, card_color());
        label_sized(scr, 4, kScreenH - 12, kScreenW - 8, 12, footer.c_str(), text_muted(),
                    font_10(), false);
    }
}

namespace {

template <typename Entity>
void fill_entity_rows(const std::vector<Entity>& entities, std::vector<std::string>* lines,
                      std::vector<std::string>* details) {
    lines->clear();
    details->clear();
    for (const auto& entity : entities) {
        lines->push_back(entity.name);
        char buf[32];
        std::snprintf(buf, sizeof(buf), "%d books", entity.book_count);
        details->emplace_back(buf);
    }
}

void fill_book_rows(const std::vector<sc::data::Book>& books, std::vector<std::string>* lines,
                    std::vector<std::string>* details) {
    lines->clear();
    details->clear();
    for (const auto& book : books) {
        lines->push_back(book.title);
        char buf[32];
        if (book.finished) {
            std::snprintf(buf, sizeof(buf), "Done %dm", static_cast<int>(book.duration / 60.0));
        } else if (book.progress > 0.01f) {
            std::snprintf(buf, sizeof(buf), "%d%%  %dm", static_cast<int>(book.progress * 100.0f),
                          static_cast<int>(book.duration / 60.0));
        } else {
            std::snprintf(buf, sizeof(buf), "%d min", static_cast<int>(book.duration / 60.0));
        }
        details->emplace_back(buf);
    }
}

}  // namespace

void populate_authors_overlay(Shell* shell) {
    if (!shell) return;
    shell->authors.erase(std::remove_if(shell->authors.begin(), shell->authors.end(),
                                        [](const sc::data::Author& a) { return a.book_count <= 0; }),
                         shell->authors.end());
    std::sort(shell->authors.begin(), shell->authors.end(),
              [](const sc::data::Author& a, const sc::data::Author& b) {
                  return a.name < b.name;
              });
    shell->overlay_lines.clear();
    shell->overlay_details.clear();
    fill_entity_rows(shell->authors, &shell->overlay_lines, &shell->overlay_details);
    shell->overlay_title = "Authors (" + std::to_string(shell->authors.size()) + ")";
    shell->overlay_parent = Overlay::None;
    shell->overlay = Overlay::Authors;
    shell->overlay_row = 0;
}

void populate_series_overlay(Shell* shell) {
    if (!shell) return;
    shell->series.erase(std::remove_if(shell->series.begin(), shell->series.end(),
                                       [](const sc::data::Series& s) { return s.book_count <= 0; }),
                        shell->series.end());
    std::sort(shell->series.begin(), shell->series.end(),
              [](const sc::data::Series& a, const sc::data::Series& b) { return a.name < b.name; });
    shell->overlay_lines.clear();
    shell->overlay_details.clear();
    fill_entity_rows(shell->series, &shell->overlay_lines, &shell->overlay_details);
    shell->overlay_title = "Series (" + std::to_string(shell->series.size()) + ")";
    shell->overlay_parent = Overlay::None;
    shell->overlay = Overlay::Series;
    shell->overlay_row = 0;
}

void populate_collections_overlay(Shell* shell) {
    if (!shell) return;
    std::sort(shell->collections.begin(), shell->collections.end(),
              [](const sc::data::Collection& a, const sc::data::Collection& b) {
                  return a.name < b.name;
              });
    shell->overlay_lines.clear();
    shell->overlay_details.clear();
    for (const auto& collection : shell->collections) {
        shell->overlay_lines.push_back(collection.name);
        shell->overlay_details.emplace_back();
    }
    shell->overlay_title = "Collections (" + std::to_string(shell->collections.size()) + ")";
    shell->overlay_parent = Overlay::None;
    shell->overlay = Overlay::Collections;
    shell->overlay_row = 0;
}

void populate_books_of_overlay(Shell* shell, Overlay overlay, std::vector<sc::data::Book> books,
                               const std::string& entity_name) {
    if (!shell) return;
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
}

bool open_authors(Shell* shell) {
    if (!shell) return false;
    std::string err;
    if (!shell->client.list_authors(shell->settings.library_id, &shell->authors, &err)) {
        shell->status = err.empty() ? "Cannot list authors" : err;
        return false;
    }
    populate_authors_overlay(shell);
    return true;
}

bool open_series(Shell* shell) {
    if (!shell) return false;
    std::string err;
    if (!shell->client.list_series(shell->settings.library_id, &shell->series, &err)) {
        shell->status = err.empty() ? "Cannot list series" : err;
        return false;
    }
    populate_series_overlay(shell);
    return true;
}

bool open_collections(Shell* shell) {
    if (!shell) return false;
    std::string err;
    if (!shell->client.list_collections(shell->settings.library_id, &shell->collections, &err)) {
        shell->status = err.empty() ? "Cannot list collections" : err;
        return false;
    }
    populate_collections_overlay(shell);
    return true;
}

bool open_books_of(Shell* shell, Overlay overlay, const std::string& entity_id,
                   const std::string& entity_name) {
    if (!shell) return false;
    std::string err;
    std::vector<sc::data::Book> books;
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
    populate_books_of_overlay(shell, overlay, std::move(books), entity_name);
    return true;
}

}  // namespace sc::app
