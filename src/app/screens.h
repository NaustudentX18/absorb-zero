#pragma once

// The screens pushed on top of a tab.
//
// Each overlay owns its own drawing and its own key handling; the shell only
// decides when to open one and when to close it. That keeps a screen's
// behaviour in one file instead of spread across the shell's switch statement.

#include "shell_state.h"

#include "key_router.h"

#include <lvgl.h>

#include <string>
#include <vector>

namespace sc::app {

// Draws a list of rows with a title above and a footer below, covering the
// whole screen. `selected` is the index of the highlighted row; -1 for none.
void draw_list_screen(lv_obj_t* scr, const std::string& title,
                      const std::vector<std::string>& rows,
                      const std::vector<std::string>& details, int selected,
                      const std::string& footer);

// The browse screens: authors, series and collections, and the books of one
// such entity. They live in browse_screen.cpp.
bool open_authors(Shell* shell);
bool open_series(Shell* shell);
bool open_collections(Shell* shell);
bool open_books_of(Shell* shell, Overlay overlay, const std::string& entity_id,
                   const std::string& entity_name);
void populate_authors_overlay(Shell* shell);
void populate_series_overlay(Shell* shell);
void populate_collections_overlay(Shell* shell);
void populate_books_of_overlay(Shell* shell, Overlay overlay, std::vector<sc::data::Book> books,
                               const std::string& entity_name);
void populate_bookmarks_overlay(Shell* shell);

// The queue, the bookmarks, the notes and quotes, the badges and the
// downloads. They live in library_screens.cpp.
bool open_queue(Shell* shell);
bool open_bookmarks(Shell* shell);
bool open_notes(Shell* shell);
bool open_achievements(Shell* shell);
bool open_downloads(Shell* shell);

// The settings screen and its groups. They live in settings_screen.cpp.
void draw_settings(Shell* shell, lv_obj_t* scr, int y0, int body);
bool open_settings_option(Shell* shell);
bool settings_option_key(Shell* shell, RoutedKey key, char ch);

}  // namespace sc::app
