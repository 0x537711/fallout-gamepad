/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Controls help (UX §4.22, task T3.4): what every pad input does in each input context, built at
 * run time from the effective binding tables, so remaps, presets (Southpaw), tunable variants
 * and mod layers show up on it by themselves. Pure: no drawing (widgets/libscreens.cc turns the
 * table into the `help` page).
 *
 * SECTIONS. Contexts in contexts.json order. A base context is shown when some rule can resolve
 * to it (context::resolvable: drops world, ui, global); an overlay when its pushed_by action is
 * bound somewhere (world.select is not, by default). Ids in help.hidden are dropped (none by
 * default). Contexts whose effective tables are identical (the same Binding for every input and the
 * same two stick roles) share one section: its title is the single member's
 * help.contexts.<id>.title (or the id), or for several members the title of their deepest common
 * ancestor (ui: "Menus and screens"). A title may contain "{held}": the physical input that binds
 * the overlay's pushed_by action ("While LT is held"; RT under Southpaw).
 *
 * ROWS. Every bound input appears in exactly one row: first help.groups (D-pad, left stick, ...)
 * whose inputs are all bound with the same gesture kind and slots, not used yet, and whose
 * comma-joined action texts have a label ("nav.up,nav.down,nav.left,nav.right" -> "Move
 * focus"; a group without one would only list its members' labels), then each
 * remaining bound input in input order, then one row per stick whose role is neither off nor
 * nav (nav is carried out by the ls_* bindings). Row text: "<slot word>: <label>" per filled
 * slot, joined by "  ·  ". Labels: Binding::label, help.contexts.<ctx>.actions (the section's
 * first member, then its ancestors), help.actions, else the raw action text (Row::raw; a test
 * keeps the shipped data free of those). Detail: hold time (tunable x hold.scale), repeat, aim
 * stick, toggle.
 *
 * PHYSICAL NAMES. Glyphs and input names are the physical inputs (bindings::physical_name), so
 * Southpaw changes the glyphs and names on the page, never the actions.
 *
 * DATA. data/help.json (schema data/schema/help.schema.json), top-level "help". Every layer's
 * "help" object is merged key by key, lowest first (objects member by member, arrays replaced),
 * so a mod or user layer can relabel or translate any string.
 */
#ifndef FGP_WIDGETS_HELP_H
#define FGP_WIDGETS_HELP_H

#include "core/ctx_internal.h"

#include <cstdint>
#include <string>
#include <vector>

namespace fgp {
namespace help {

struct Row {
    std::string id;          /* node-safe: "a", "dpad", "stick_ls", "dpad_lr" ... */
    std::vector<int> inputs; /* logical inputs covered (empty for a stick-role row) */
    int stick = -1;          /* 0 = logical left, 1 = right, for a role row */
    std::string glyph;       /* physical atlas id ("" when no art) */
    std::string input_text;  /* physical name, e.g. "LB", "Right stick", "Paddle L4" */
    std::string text;        /* one line: "Tap: Use or talk  ·  Hold: Action wheel" */
    std::string detail;      /* description line: thresholds, aim, repeat, toggle */
    bool dim = false;        /* every action unresolved by the host */
    bool raw = false;        /* some label fell back to the raw action text */
};

struct Section {
    std::string id; /* sanitised first member context id */
    std::string title;
    std::string also;          /* "Also: Main menu, Options, ..." for merged sections, else "" */
    std::vector<int> contexts; /* member contexts (identical effective tables) */
    std::vector<std::string> context_ids;
    std::vector<Row> rows;
};

struct Table {
    std::vector<Section> sections;
    std::vector<std::string> via_menu; /* help.via_menu: open from these -> last play context */
    std::string dim_word;              /* help.words.dim, drawn after a dim row */
    uint64_t signature = 0;            /* FNV-1a of to_text() */
};

/** Build the table from the live bindings, contexts and the merged help data. */
Table build(Ctx &ctx);

/** Stable text form (goldens, the state dump). */
std::string to_text(const Table &t);

/** The section index holding context `context_index`, or -1. */
int section_of(const Table &t, int context_index);

/** Lowercase, [a-z0-9_] only (other characters become '_'). */
std::string sanitize(const std::string &s);

} // namespace help
} // namespace fgp

#endif
