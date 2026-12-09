// The action bar of a screen.

#include "action_bar.h"

#include "shell_state.h"

#include <algorithm>
#include <cstdint>

namespace az::app {
namespace {

constexpr int kBarH = 16;
constexpr int kGap = 3;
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

    fill(scr, 0, y, kScreenW, kRuleH, border_color());
    const int top = y + kRuleH + 1;

    const int count = static_cast<int>(shell->action_bar.size());
    const int slot = (kScreenW - 4 - kGap * (count - 1)) / count;
    for (int i = 0; i < count; ++i) {
        const int x = 2 + i * (slot + kGap);
        const bool selected = shell->bar_focus && (i == shell->action_index);
        auto* btn = round_rect(scr, x, top, slot, kBarH - 1, 5,
                               selected ? sel_color() : card_color(),
                               selected ? 1 : 0, accent_color());
        lv_obj_add_flag(btn, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_add_event_cb(btn, on_button_clicked, LV_EVENT_CLICKED,
                            reinterpret_cast<void*>(static_cast<intptr_t>(i)));
        auto* lbl = label_sized(btn, 2, 2, slot - 4, kBarH - 3,
                                shell->action_bar[static_cast<size_t>(i)].label,
                                selected ? accent_color() : text_secondary(), font_10(), false);
        lv_obj_set_style_text_align(lbl, LV_TEXT_ALIGN_CENTER, 0);
    }
}

void move_action(Shell* shell, int direction) {
    if (!shell || shell->action_bar.empty()) return;
    const int count = static_cast<int>(shell->action_bar.size());
    int index = shell->action_index + direction;
    while (index < 0) index += count;
    index %= count;
    shell->action_index = index;
}

Action current_action(const Shell& shell) {
    if (shell.action_index < 0 ||
        shell.action_index >= static_cast<int>(shell.action_bar.size())) {
        return Action::None;
    }
    return shell.action_bar[static_cast<size_t>(shell.action_index)].action;
}

}  // namespace az::app
