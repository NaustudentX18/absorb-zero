#pragma once

// Shared state for the ShelfCast shell.
//
// The shell is a single LVGL screen with a top navigation strip; every screen
// reads and writes the same `Shell` state, so that state lives here rather
// than in one translation unit. Drawing primitives (label, fill, round_rect,
// pill, progress_bar, ColorScheme helpers) live in shell_draw.cpp.

#include "abs_client.h"
#include "achievements.h"
#include "async_worker.h"
#include "color_scheme.h"
#include "download_manager.h"
#include "listening_stats.h"
#include "models.h"
#include "notes.h"
#include "player.h"
#include "settings_store.h"

#include <lvgl.h>

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace app {
class AssetManager;
}

namespace sc::app {

// Panel geometry. The Cardputer Zero display is 320x170.
constexpr int kScreenW = 320;
constexpr int kScreenH = 170;
constexpr int kTabH = 20;

// Cover art sizes fetched from the stream proxy and cached on disk.
constexpr int kCoverWidth = 20;
constexpr int kCoverGrid = 38;
constexpr int kCoverPlayer = 48;
constexpr int kCoverLarge = 68;

// The five tabs in the top strip + Detail view.
enum class Tab { Home, Library, Player, Stats, Settings, Detail };
constexpr const char* kTabName[] = {"Home", "Lib", "Play", "Stats", "Set"};

// Library filter modes (matching ShelfCast's inline library pills).
enum class LibSubTab { Books, Authors, Series, Collections };
enum class LibFilter { All, Active, Finished, Offline };

// A screen pushed on top of a tab. Back returns to the tab underneath.
enum class Overlay {
    None,
    Authors,
    AuthorBooks,
    Series,
    SeriesBooks,
    Collections,
    CollectionBooks,
    Queue,
    Bookmarks,
    Notes,
    Achievements,
    Downloads,
    SettingsOption,
    ServerInfo,
    KeyboardMap,
    LogViewer,
};

// One row of a settings group: a label, its current value, and whether the
// setting can be changed on this device.
struct SettingOption {
    std::string label;
    std::string value;
    bool enabled = true;
    std::string reason;
};

// A button on the action bar of a screen.
enum class Action {
    None,
    Play,
    Download,
    Queue,
    PlayNext,
    OpenQueue,
    Author,
    Series,
    Collections,
    Bookmarks,
    AddBookmark,
    Notes,
    AddNote,
    AddQuote,
    Downloads,
    Achievements,
    Search,
    Sort,
    ToggleView,
    CycleFilter,
    Chapters,
    NextChapter,
    PrevChapter,
    SleepTimer,
    Speed,
    AudioEq,
    SkipBack,
    SkipForward,
    ClearQueue,
    Reload,
    MarkFinished,
    ResetProgress,
};

enum class TextInputKind {
    None,
    Bookmark,
    EditBookmark,
    Note,
    Quote,
    ServerUrl,
    StreamUrl,
    ApiToken,
    LoginUser,
    LoginPass,
    SleepMinutes,
};

// One button of the action bar.
struct ActionButton {
    Action action = Action::None;
    const char* label = "";
};

// Live LVGL object handles for in-place partial updates on Player & telemetry
// without calling lv_obj_clean(scr) every tick.
struct LiveUiRefs {
    bool valid = false;
    Tab rendered_tab = Tab::Home;
    lv_obj_t* telemetry_wifi = nullptr;
    lv_obj_t* telemetry_bat = nullptr;
    lv_obj_t* status_label = nullptr;

    // Player in-place handles
    lv_obj_t* player_ch_label = nullptr;
    lv_obj_t* player_ch_bar_fill = nullptr;
    int player_ch_bar_w = 0;
    lv_obj_t* player_ch_time = nullptr;
    lv_obj_t* player_book_bar_fill = nullptr;
    int player_book_bar_w = 0;
    lv_obj_t* player_book_time = nullptr;
    lv_obj_t* player_state_pill = nullptr;
    lv_obj_t* player_sleep_pill = nullptr;
    lv_obj_t* player_err_label = nullptr;

    void clear() {
        valid = false;
        telemetry_wifi = nullptr;
        telemetry_bat = nullptr;
        status_label = nullptr;
        player_ch_label = nullptr;
        player_ch_bar_fill = nullptr;
        player_ch_bar_w = 0;
        player_ch_time = nullptr;
        player_book_bar_fill = nullptr;
        player_book_bar_w = 0;
        player_book_time = nullptr;
        player_state_pill = nullptr;
        player_sleep_pill = nullptr;
        player_err_label = nullptr;
    }
};

struct Shell {
    Settings settings;
    sc::data::AbsClient client;
    sc::audio::Player player;
    sc::data::AsyncWorker async_worker;
    ::app::AssetManager* assets = nullptr;

    std::vector<sc::data::Shelf> shelves;
    std::vector<sc::data::Book> books;
    std::vector<sc::data::Book> all_books;
    sc::data::Book current;
    std::string status = "Connecting...";
    std::string search;
    bool search_focus = false;
    bool chapters_open = false;
    int chapter_row = 0;
    int sleep_minutes = 0;
    std::vector<sc::data::Book> queue;
    std::map<std::string, double> book_speeds;
    uint64_t pause_timestamp_ms = 0;

    Tab tab = Tab::Home;
    int row = 0;
    int home_shelf = 0;
    int tab_index = 0;
    int settings_row = 0;

    // Library sub-tabs & filters.
    LibSubTab lib_sub = LibSubTab::Books;
    LibFilter lib_filter = LibFilter::All;

    // Detail description scroll state.
    int detail_desc_scroll = 0;

    // Stats & listening sessions.
    double stats_total = 0;
    sc::data::YearStats year_stats;
    std::vector<sc::data::ListeningSession> listening_sessions;
    sc::data::ListeningSummary listening_summary;
    bool loaded = false;
    bool offline_active = false;
    bool loading = false;
    uint64_t load_generation = 0;

    // Flags set by settings or actions.
    bool reload_requested = false;
    bool filter_requested = false;
    bool clear_queue_requested = false;
    bool clear_downloads_requested = false;
    bool redraw_requested = false;

    // Pushed overlay state.
    Overlay overlay = Overlay::None;
    Overlay overlay_parent = Overlay::None;
    int overlay_row = 0;
    bool bookmarks_this_book = false;
    bool notes_this_book = false;
    int achievements_category_filter = -1;  // -1 = All

    // Inline text prompt (bookmark, edit bookmark, note, quote, server, stream, token, login, sleep).
    bool text_input_open = false;
    TextInputKind text_input_kind = TextInputKind::None;
    std::string text_input_title;
    std::string text_input_buf;
    std::string pending_login_user;
    std::string edit_bookmark_item_id;
    double edit_bookmark_time = 0.0;

    // Overlay display rows.
    std::string overlay_title;
    std::vector<std::string> overlay_lines;
    std::vector<std::string> overlay_details;
    std::vector<sc::data::Book> overlay_books;

    // Browse entities.
    std::vector<sc::data::Author> authors;
    std::vector<sc::data::Series> series;
    std::vector<sc::data::Collection> collections;
    std::vector<sc::data::Library> libraries;
    std::vector<sc::data::Bookmark> bookmarks;
    std::vector<sc::data::Note> notes;
    std::vector<sc::data::AchievementSet> achievements;
    int achievements_earned = 0;
    std::vector<sc::data::DownloadEntry> downloads;
    std::unique_ptr<sc::data::DownloadManager> downloader;

    // Open settings group options.
    std::vector<SettingOption> settings_options;
    std::string settings_option_title;

    // Action bar state.
    std::vector<ActionButton> action_bar;
    int action_index = 0;
    bool bar_focus = false;

    LiveUiRefs live_ui;
    std::function<void(bool)> on_dark_mode;
};

// The one live shell. Defined in shell_draw.cpp.
extern Shell* g;

// Typography & drawing primitives (shell_draw.cpp).
const lv_font_t* font_10();
const lv_font_t* font_12();
const lv_font_t* font_14();
const lv_font_t* icon_font_12();

lv_obj_t* label(lv_obj_t* parent, int x, int y, int w, const char* text, uint32_t color);
lv_obj_t* label_sized(lv_obj_t* parent, int x, int y, int w, int h, const char* text,
                      uint32_t color, const lv_font_t* f, bool wrap = false);
lv_obj_t* icon_label(lv_obj_t* parent, int x, int y, const char* glyph, uint32_t color);
lv_obj_t* fill(lv_obj_t* parent, int x, int y, int w, int h, uint32_t color);
lv_obj_t* round_rect(lv_obj_t* parent, int x, int y, int w, int h, int radius, uint32_t bg,
                     int border_w = 0, uint32_t border_color = 0);
lv_obj_t* pill(lv_obj_t* parent, int x, int y, int h, const char* text, uint32_t bg,
               uint32_t fg, const lv_font_t* f = nullptr, int pad_x = 6);
lv_obj_t* progress_bar(lv_obj_t* parent, int x, int y, int w, int h, float frac,
                       uint32_t track_color, uint32_t fill_color, lv_obj_t** out_fill = nullptr);

// Live Material 3 ColorScheme & semantic colours.
sc::theme::ColorScheme active_scheme();
sc::theme::ColorScheme book_scheme(const std::string& item_id);
uint32_t blend_rgb(uint32_t a, uint32_t b, int pct_b);

uint32_t accent_color();
uint32_t bg_color();
uint32_t card_color();
uint32_t card_high_color();
uint32_t sel_color();
uint32_t border_color();
uint32_t text_primary();
uint32_t text_secondary();
uint32_t text_muted();
uint32_t on_accent_color();
uint32_t error_color();
uint32_t tonal_wash_color(const std::string& item_id);

// Draws a rounded cover image or placeholder card.
void draw_cover(lv_obj_t* scr, int x, int y, int size, const std::string& path, bool selected,
                int radius = 5);

// Registers the LVGL file-system driver that serves cached cover images.
void ensure_fs();

// Path of the cached cover for a book at `width` (or fallback size), or empty.
std::string cover_path(const sc::data::Book& book, int width = kCoverWidth);

// Action bar & prompt helpers (shelfcast_shell.cpp).
void trigger_action_bar_index(Shell* shell, int index);
void open_text_prompt(Shell* shell, TextInputKind kind, const std::string& title,
                      const std::string& initial);
bool open_server_info(Shell* shell);
bool open_keyboard_map(Shell* shell);
bool open_log_viewer(Shell* shell);

}  // namespace sc::app
