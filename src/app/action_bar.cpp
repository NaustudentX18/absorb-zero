// The action bar of a screen.
//
// The bar is the row of buttons along the bottom of the screen. It names what
// the screen can do, so the reader never has to remember which letter opens
// which list. The letters stay the fast path; the bar is the map.
//
// The bar is drawn flat, like the rest of the shell: a filled rectangle per
// button with its label, and the button under the cursor drawn in the accent
// colour.

#include "action_bar.h"

#include "shell_state.h"

#include <algorithm>
#include <cstdint>

namespace az::app {
namespace {

// The height of the bar, in pixels.
constexpr int kBarH = 16;
// The gap between two buttons, in pixels.
constexpr int kGap = 3;
// The height of the bar's top rule, in pixels.
constexpr int kRuleH = 1;

void on_button_clicked(lv_event_t* event) {
    const int index = static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(event)));
    trigger_action_bar_index(g, index);
}

}  // namespace

void set_action_bar(Shell* shell, std::vector<ActionButton> buttons) {
    if (!shell) return;
    shell->action_bar = std::move(buttons);
    if (shell->action_index >= static_cast<int>(shell->action_bar.size())) {
        shell->action_index = 0;
    }
    if (shell->action_index < 0) shell->action_index = 0;
}

void draw_action_bar(Shell* shell, lv_obj_t* scr, int y) {
    if (!shell || shell->action_bar.empty()) return;

    // The rule that separates the bar from the content above it.
    fill(scr, 0, y, kScreenW, kRuleH, border_color());
    const int top = y + kRuleH;

    // The buttons share the width evenly. A bar with many buttons gives each
    // one a narrow slice, so the label is shortened rather than overlapped.
    const int count = static_cast<int>(shell->action_bar.size());
    const int slot = (kScreenW - kGap * (count - 1)) / count;
    for (int i = 0; i < count; ++i) {
        const int x = i * (slot + kGap);
        const bool selected = shell->bar_focus && (i == shell->action_index);
        auto* btn = lv_obj_create(scr);
        lv_obj_set_pos(btn, x, top);
        lv_obj_set_size(btn, slot, kBarH);
        lv_obj_set_style_bg_color(btn, lv_color_hex(selected ? sel_color() : card_color()), 0);
        lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
        lv_obj_set_style_border_width(btn, selected ? 1 : 0, 0);
        lv_obj_set_style_border_color(btn, lv_color_hex(accent_color()), 0);
        lv_obj_set_style_radius(btn, 0, 0);
        lv_obj_set_style_pad_all(btn, 0, 0);
        lv_obj_remove_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(btn, on_button_clicked, LV_EVENT_CLICKED,
                            reinterpret_cast<void*>(static_cast<intptr_t>(i)));
        label(scr, x + 2, top + 2, slot - 4, shell->action_bar[static_cast<size_t>(i)].label,
              selected ? accent_color() : text_muted());
    }
}

// Moves the cursor along the bar. The cursor wraps, so a reader who holds a
// direction key cycles through the buttons instead of stopping at the end.
void move_action(Shell* shell, int direction) {
    if (!shell || shell->action_bar.empty()) return;
    const int count = static_cast<int>(shell->action_bar.size());
    int index = shell->action_index + direction;
    while (index < 0) index += count;
    index %= count;
    shell->action_index = index;
}

// The action under the cursor.
Action current_action(const Shell& shell) {
    if (shell.action_index < 0 ||
        shell.action_index >= static_cast<int>(shell.action_bar.size())) {
        return Action::None;
    }
    return shell.action_bar[static_cast<size_t>(shell.action_index)].action;
}

}  // namespace az::app
