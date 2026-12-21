/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/* GnwPointer: see gnw_pointer.h. */

#include "fake_host/gnw_pointer.h"

#include <algorithm>
#include <cstring>

namespace fgp_test {
namespace {

bool inside(const fgp_rect &r, int32_t x, int32_t y) {
    return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

const char *kind_name(GnwEvent::Kind k) {
    switch (k) {
    case GnwEvent::Enter:
        return "enter";
    case GnwEvent::Exit:
        return "exit";
    case GnwEvent::Down:
        return "down";
    case GnwEvent::Up:
        return "up";
    }
    return "?";
}

} // namespace

const FakeElement *GnwPointer::element(const Ref &r) const {
    for (const FakeWindow &w : fh_.windows)
        if (w.id == r.window)
            for (const FakeElement &e : w.elements)
                if (e.id == r.element)
                    return &e;
    return nullptr;
}

void GnwPointer::emit(GnwEvent::Kind k, const Ref &r, bool right) {
    const FakeElement *e = element(r);
    int32_t code = -1;
    if (e) {
        switch (k) {
        case GnwEvent::Enter:
            code = e->code_enter;
            break;
        case GnwEvent::Exit:
            code = e->code_exit;
            break;
        case GnwEvent::Down:
            code = right ? e->code_rdown : e->code_down;
            break;
        case GnwEvent::Up:
            code = right ? e->code_rup : e->code_up;
            break;
        }
    }
    events.push_back(GnwEvent{k, r.window, r.element, code, right});
}

void GnwPointer::poll(fgp_ctx *ctx) {
    fgp_pointer p;
    std::memset(&p, 0, sizeof p);
    p.struct_size = sizeof p;
    fgp_get_pointer(ctx, &p);
    if (p.owned) {
        fh_.state.cursor_x = p.x;
        fh_.state.cursor_y = p.y;
    }
    const int32_t x = fh_.state.cursor_x, y = fh_.state.cursor_y;
    const uint32_t buttons = p.owned ? (p.buttons & (FGP_PTR_LEFT | FGP_PTR_RIGHT)) : 0u;
    const uint32_t went_down = buttons & ~last_buttons_;
    const uint32_t went_up = last_buttons_ & ~buttons;
    const bool no_event = buttons == 0 && last_buttons_ == 0;
    last_buttons_ = buttons;

    /* The top-most visible window under the pointer handles the poll. */
    std::vector<const FakeWindow *> order;
    for (const FakeWindow &w : fh_.windows)
        if (!(w.flags & FGP_WIN_HIDDEN))
            order.push_back(&w);
    std::stable_sort(order.begin(), order.end(),
                     [](const FakeWindow *a, const FakeWindow *b) { return a->z < b->z; });
    Ref under;
    for (const FakeWindow *w : order) {
        if (!inside(w->rect, x, y))
            continue;
        for (const FakeElement &e : w->elements)
            if (!(e.flags & FGP_EL_DISABLED) && inside(e.rect, x, y)) {
                under = Ref{w->id, e.id};
                break;
            }
        break;
    }

    /* Leaving the hovered button (or its window) is the whole poll. */
    if (hovered_.valid() && !(under == hovered_)) {
        emit(GnwEvent::Exit, hovered_, false);
        hovered_ = Ref{};
        return;
    }
    /* Back over the held button: re-entered, nothing else this poll. */
    if (!hovered_.valid() && pressed_.valid() && under == pressed_) {
        emit(GnwEvent::Enter, pressed_, false);
        hovered_ = pressed_;
        return;
    }

    if (!under.valid()) {
        if (no_event)
            pressed_ = Ref{};
        return;
    }
    if (went_down) {
        const bool right = (went_down & FGP_PTR_RIGHT) != 0;
        if (under == hovered_ || under == pressed_) {
            pressed_ = under;
            hovered_ = under;
            emit(GnwEvent::Down, under, right);
        } else {
            ++lost_presses;
        }
        return;
    }
    if (went_up && under == pressed_) {
        emit(GnwEvent::Up, under, (went_up & FGP_PTR_RIGHT) != 0);
        pressed_ = Ref{};
        hovered_ = under;
        return;
    }
    if (no_event) {
        pressed_ = Ref{};
        if (!hovered_.valid()) {
            hovered_ = under;
            emit(GnwEvent::Enter, under, false);
        }
    }
}

int GnwPointer::clicks_on(int32_t element_id) const {
    return static_cast<int>(std::count_if(events.begin(), events.end(), [&](const GnwEvent &e) {
        return e.kind == GnwEvent::Up && e.element_id == element_id;
    }));
}

int GnwPointer::presses_on(int32_t element_id) const {
    return static_cast<int>(std::count_if(events.begin(), events.end(), [&](const GnwEvent &e) {
        return e.kind == GnwEvent::Down && e.element_id == element_id;
    }));
}

int GnwPointer::ups_with_code(int32_t code) const {
    return static_cast<int>(std::count_if(events.begin(), events.end(), [&](const GnwEvent &e) {
        return e.kind == GnwEvent::Up && e.code == code;
    }));
}

int GnwPointer::downs_with_code(int32_t code) const {
    return static_cast<int>(std::count_if(events.begin(), events.end(), [&](const GnwEvent &e) {
        return e.kind == GnwEvent::Down && e.code == code;
    }));
}

std::string GnwPointer::describe() const {
    std::string s;
    for (const GnwEvent &e : events)
        s += std::string(kind_name(e.kind)) + "(" + std::to_string(e.window_id) + ":" +
             std::to_string(e.element_id) + " code " + std::to_string(e.code) + ") ";
    s += "lost presses " + std::to_string(lost_presses);
    return s;
}

} // namespace fgp_test
