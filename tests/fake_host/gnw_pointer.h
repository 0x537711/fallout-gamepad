/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

#pragma once

/* GnwPointer: a behavioural model of how the engine's window manager turns pointer polls into
 * button events, for tests that need a click to land the way it does in the game.
 *
 * Observed engine behaviour that the model keeps (architecture §3.4):
 *   - one hover transition per poll: a poll that leaves the hovered button only sends its exit;
 *     the next poll with no button event enters the button under the pointer;
 *   - a press counts only on the button that is already hovered (or held): a press on a button
 *     the pointer reached on the same poll, or on the poll that left another button, is lost;
 *   - the release fires the button's up event when the pointer is still over the pressed button;
 *   - the top-most window that contains the pointer handles the poll; when the pointer moves to
 *     another window, the poll that notices it only sends the exit of the old window's button.
 *
 * Usage: after each fgp_tick, call poll(ctx). It reads fgp_get_pointer, moves FakeHost's cursor
 * when the pointer is owned, and runs one engine poll over FakeHost's windows and elements. Every
 * down/up that the model accepts is recorded in `events`. */

#include "fake_host/fake_host.h"

#include <cstdint>
#include <string>
#include <vector>

namespace fgp_test {

struct GnwEvent {
    enum Kind { Enter, Exit, Down, Up } kind;
    int32_t window_id, element_id;
    int32_t code; /* the element's event code for this kind (-1 when it has none) */
    bool right;
};

class GnwPointer {
public:
    explicit GnwPointer(FakeHost &fh) : fh_(fh) {}

    /** One engine poll: read the library's pointer, then the window manager's button pass. */
    void poll(fgp_ctx *ctx);

    std::vector<GnwEvent> events;

    /** Up events (completed clicks) on `element_id`, any window. */
    int clicks_on(int32_t element_id) const;
    /** Down events (presses) on `element_id`, any window. */
    int presses_on(int32_t element_id) const;
    /** Up events whose code is `code`. */
    int ups_with_code(int32_t code) const;
    /** Down events whose code is `code`. */
    int downs_with_code(int32_t code) const;
    /** Presses the model dropped (button went down over an element that was not hovered). */
    int lost_presses = 0;

    std::string describe() const;

private:
    struct Ref {
        int32_t window = -1, element = -1;
        bool valid() const { return window >= 0; }
        bool operator==(const Ref &o) const { return window == o.window && element == o.element; }
    };
    const FakeElement *element(const Ref &r) const;
    void emit(GnwEvent::Kind k, const Ref &r, bool right);

    FakeHost &fh_;
    uint32_t last_buttons_ = 0;
    Ref hovered_, pressed_;
};

} // namespace fgp_test
