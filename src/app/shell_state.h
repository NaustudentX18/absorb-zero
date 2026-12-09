#pragma once

// Shared state for the Absorb shell.
//
// The shell is a single LVGL screen with a tab strip; every screen reads and
// writes the same `Shell` state, so that state lives here rather than in one
// translation unit. Drawing primitives (label, fill) are shared for the same
// reason: they are the only two things every screen needs.

#include "abs_client.h"
#include "achievements.h"
#include "download_manager.h"
#include "models.h"
#include "notes.h"
#include "player.h"
#include "settings_store.h"

#include <lvgl.h>

#include <functional>
#include <string>
#include <vector>

namespace az::app {

// Panel geometry. The Cardputer Zero display is 320x170.
constexpr int kScreenW = 320;
constexpr int kScreenH = 170;
constexpr int kTabH = 18;

// The covers. The small one sits beside a row of books, the middle one on the
// player screen and the large one on the detail screen. Each is fetched at
// the size it is drawn at, so the device never holds an image bigger than it
// needs.
constexpr int kCoverWidth = 20;
constexpr int kCoverPlayer = 44;
constexpr int kCoverLarge = 76;

// The five tabs in the top strip.
enum class Tab { Home, Library, Player, Stats, Settings, Detail };
constexpr const char* kTabName[] = {"Home", "Library", "Play", "Stats", "Set"};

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
};

// One row of a settings group: a label, its current value, and whether the
// setting can be changed on this device.
struct SettingOption {
    std::string label;
    std::string value;
    bool enabled = true;
    std::string reason;  // why a disabled option cannot be changed
};

// A button on the action bar of a screen.
//
// The action bar is the row of buttons along the bottom of a screen. It shows
// what the screen can do, so the reader never has to remember a shortcut. The
// keys that open a screen are still the fast path.
enum class Action {
    None,
    Play,
    Download,
    Queue,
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
    Chapters,
    NextChapter,
    PrevChapter,
    SleepTimer,
    Speed,
    SkipBack,
    SkipForward,
    ClearQueue,
    Reload,
};

enum class TextInputKind {
    None,
    Bookmark,
    Note,
    Quote,
    ServerUrl,
    ApiToken,
};

// One button of the action bar.
struct ActionButton {
    Action action = Action::None;
    const char* label = "";
};

struct Shell {
    Settings settings;
    az::data::AbsClient client;
    az::audio::Player player;
    std::vector<az::data::Shelf> shelves;
    std::vector<az::data::Book> books;
    std::vector<az::data::Book> all_books;
    az::data::Book current;
    std::string status = "Connecting";
    std::string search;
    bool search_focus = false;
    bool chapters_open = false;
    int chapter_row = 0;
    int sleep_minutes = 0;
    std::vector<az::data::Book> queue;
    Tab tab = Tab::Home;
    int row = 0;
    int tab_index = 0;
    int settings_row = 0;
    double stats_total = 0;
    az::data::YearStats year_stats;
    bool loaded = false;

    // Set by the settings screen when an option asks the shell to act.
    bool reload_requested = false;
    bool filter_requested = false;
    bool clear_queue_requested = false;
    bool clear_downloads_requested = false;

    // The pushed screen and where its cursor is.
    Overlay overlay = Overlay::None;
    Overlay overlay_parent = Overlay::None;
    int overlay_row = 0;

    // Inline text prompt for adding a bookmark or note.
    bool text_input_open = false;
    TextInputKind text_input_kind = TextInputKind::None;
    std::string text_input_title;
    std::string text_input_buf;

    // The title above the overlay rows.
    std::string overlay_title;

    // The overlay's rows, drawn as a list.
    std::vector<std::string> overlay_lines;
    std::vector<std::string> overlay_details;

    // The books behind an entity list, so Enter can open one of them.
    std::vector<az::data::Book> overlay_books;

    // Browse entities.
    std::vector<az::data::Author> authors;
    std::vector<az::data::Series> series;
    std::vector<az::data::Collection> collections;

    // The libraries the server offers, so the settings screen can name them.
    std::vector<az::data::Library> libraries;

    // Bookmarks across every book, and the notes and quotes the user wrote.
    std::vector<az::data::Bookmark> bookmarks;
    std::vector<az::data::Note> notes;

    // The badge catalogue, computed from the user's own listening data.
    std::vector<az::data::AchievementSet> achievements;
    int achievements_earned = 0;

    // Downloads known to the device.
    std::vector<az::data::DownloadEntry> downloads;

    // The download manager. Created once the settings are known, because it
    // needs the stream URL and the token.
    std::unique_ptr<az::data::DownloadManager> downloader;

    // The options of the settings group that is open.
    std::vector<SettingOption> settings_options;
    std::string settings_option_title;

    // The action bar of the current screen and the button under the cursor.
    std::vector<ActionButton> action_bar;
    int action_index = 0;
    // True when the cursor is on the action bar rather than on the list.
    bool bar_focus = false;

    // Optional callback to sync external dark mode observers (e.g. help/bezel).
    std::function<void(bool)> on_dark_mode;
};

// The one live shell. Defined in shell_draw.cpp.
extern Shell* g;

// A single line of text, truncated with an ellipsis when too long.
void label(lv_obj_t* parent, int x, int y, int w, const char* text, uint32_t color);

// A filled rectangle.
void fill(lv_obj_t* parent, int x, int y, int w, int h, uint32_t color);

// The accent colour of the current theme, as a packed 0xRRGGBB value. The
// screens use it for everything they want to draw attention to.
uint32_t accent_color();

// Palette colours respecting Light/Dark mode and the current accent.
uint32_t bg_color();
uint32_t card_color();
uint32_t sel_color();
uint32_t border_color();
uint32_t text_primary();
uint32_t text_secondary();
uint32_t text_muted();

// Draws a cover at the given place. An empty path draws the placeholder, so
// a row always has the same shape whether or not the art has arrived yet.
void draw_cover(lv_obj_t* scr, int x, int y, int size, const std::string& path, bool selected);

// Registers the LVGL file-system driver that serves cached cover images.
void ensure_fs();

// Path of the cached cover for a book, or an empty string when there is none.
std::string cover_path(const az::data::Book& book);

// Triggers the action-bar button at `index` and redraws (used by Fn+1..6 and
// pointer clicks in the desktop simulator).
void trigger_action_bar_index(Shell* shell, int index);

// Opens an inline text prompt to edit a setting or enter a bookmark/note/quote.
void open_text_prompt(Shell* shell, TextInputKind kind, const std::string& title,
                      const std::string& initial);

// Opens the Server Info or Keyboard Map overlay.
bool open_server_info(Shell* shell);
bool open_keyboard_map(Shell* shell);

}  // namespace az::app
