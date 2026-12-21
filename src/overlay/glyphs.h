/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Glyph atlas (G01 art, task G02): lookup of button glyphs by set, family and id, and the
 * embedded atlas images.
 *
 * data/glyphs/atlas.json lists rects [x, y, w, h] in 1x logical px under sets.<set>.<family>
 * (family-specific) and sets.<set>.common (arrows, tap/release marks). atlas@Nx.png is the 1x
 * layout scaled by N. Ids are binding input names plus a few hint ids (dpad, dpad_lr, dpad_ud,
 * arrow_*, mark_*). The art has no rim: badges.cc draws the 1 px dark rim.
 */
#ifndef FGP_OVERLAY_GLYPHS_H
#define FGP_OVERLAY_GLYPHS_H

#include "fallout_gamepad/fallout_gamepad.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace fgp {
namespace overlay {

/** Atlas family keys, in fgp_family-independent order, and the two sets. */
constexpr int kGlyphFamilyCount = 5;
extern const char *const kGlyphFamilies[kGlyphFamilyCount]; /* xbox playstation nintendo deck
                                                               generic */
extern const char *const kGlyphSets[2];                     /* mono coloured */

/** Atlas family key for an fgp_family (Steam Controller and unknown -> "generic"). */
const char *family_key(int fgp_family);

/** Glyph id for a binding input name ("a", "dpad_up", "lt", "ls_up", ...). Inputs without art
 *  (guide, misc1, paddles, touchpad) give "". */
std::string glyph_for_input(const std::string &input);

class GlyphAtlas {
public:
    /** Parse atlas.json text. false (with *err) when it is malformed. */
    bool load(const char *text, size_t len, std::string *err);
    /** Rect (1x px) of `id` for set/family, falling back to the set's common glyphs. */
    bool find(const std::string &set, const std::string &family, const std::string &id,
              fgp_rect *out) const;
    /** True when every family of every set has `id` (directly or through common). */
    bool everywhere(const std::string &id) const;
    int width() const { return w_; }
    int height() const { return h_; }
    bool loaded() const { return w_ > 0; }

private:
    std::map<std::string, fgp_rect> rects_; /* "set/family/id" */
    int w_ = 0, h_ = 0;
};

/** The embedded atlas (parsed once; empty when the data is not embedded). */
const GlyphAtlas &embedded_atlas();

/** Decode the embedded atlas@<scale>x.png (scale 1..3). Cached per scale; nullptr when it is
 *  missing or broken. */
const std::vector<uint8_t> *embedded_atlas_pixels(int scale, int *w, int *h);

} // namespace overlay
} // namespace fgp

#endif
