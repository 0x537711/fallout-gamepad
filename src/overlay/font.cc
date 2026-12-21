/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

/*
 * Built-in fallback bitmap font for debug text: ASCII 0x20..0x7E in a 6x10 cell (5x7 shapes,
 * one pixel of spacing, rows 1..9 used so descenders fit). Original work, CC0.
 *
 * Each glyph is the hex of its rows, top to bottom, five bits per row with bit 4 the leftmost
 * pixel. 14 hex digits give rows 1..7; 4 more give rows 8..9 (descenders).
 */

#include "overlay/drawlist.h"

#include <cstring>

namespace fgp {
namespace overlay {

namespace {

const char *const kGlyphs[95] = {
    "00000000000000", /* space */
    "04040404040004", /* ! */
    "0A0A0A00000000", /* " */
    "0A0A1F0A1F0A0A", /* # */
    "040F140E051E04", /* $ */
    "18190204081303", /* % */
    "0C1214081512 0D" /* & */,
    "04040800000000", /* ' */
    "02040808080402", /* ( */
    "08040202020408", /* ) */
    "00041 50E1504 00" /* * */,
    "00 04 04 1F 04 04 00",       /* + */
    "00000000 0C 04 08",          /* , */
    "0000001F000000",             /* - */
    "0000000000 0C 0C",           /* . */
    "01010204081010",             /* / */
    "0E1113151911 0E",            /* 0 */
    "040C0404040 40E",            /* 1 */
    "0E1101020408 1F",            /* 2 */
    "1F020402011 10E",            /* 3 */
    "02060A121F0202",             /* 4 */
    "1F101E010111 0E",            /* 5 */
    "06081 01E11110E",            /* 6 */
    "1F010204080808",             /* 7 */
    "0E11110E11110E",             /* 8 */
    "0E11110F01020C",             /* 9 */
    "000C0C000C0C00",             /* : */
    "000C0C000C0408",             /* ; */
    "02040810080402",             /* < */
    "00001F001F0000",             /* = */
    "08040201020408",             /* > */
    "0E1101020400 04",            /* ? */
    "0E11171517100E",             /* @ */
    "0E11111F111111",             /* A */
    "1E11111E11111E",             /* B */
    "0E11101010110E",             /* C */
    "1C12111111121C",             /* D */
    "1F10101E10101F",             /* E */
    "1F10101E101010",             /* F */
    "0E1110171111 0F",            /* G */
    "11111F11111111",             /* H */
    "0E0404040404 0E",            /* I */
    "07020202021 20C",            /* J */
    "11121418141211",             /* K */
    "1010101010101F",             /* L */
    "111B1515111111",             /* M */
    "11191513111111",             /* N */
    "0E1111111111 0E",            /* O */
    "1E11111E101010",             /* P */
    "0E111111151 20D",            /* Q */
    "1E11111E141211",             /* R */
    "0F10100E01011E",             /* S */
    "1F040404040404",             /* T */
    "1111111111110E",             /* U */
    "1111111111 0A04",            /* V */
    "11111115151B11",             /* W */
    "11110A040A1111",             /* X */
    "11110A04040404",             /* Y */
    "1F010204081 01F",            /* Z */
    "0E080808080 80E",            /* [ */
    "10100804020101",             /* \ */
    "0E020202020 20E",            /* ] */
    "040A1100000000",             /* ^ */
    "0000000000001F",             /* _ */
    "08040200000000",             /* ` */
    "00000E010F110F",             /* a */
    "10101E1111111E",             /* b */
    "00000E1010110E",             /* c */
    "01010F1111110F",             /* d */
    "00000E111F100E",             /* e */
    "0608 1C 08 08 08 08",        /* f */
    "00000F1111110F 010E",        /* g */
    "10101619111111",             /* h */
    "0400 0C 04 04 04 0E",        /* i */
    "02 00 06 02 02 02 02 12 0C", /* j */
    "10101214181412",             /* k */
    "0C0404040404 0E",            /* l */
    "00001A15151515",             /* m */
    "00001619111111",             /* n */
    "00000E1111110E",             /* o */
    "00001E1111111E 1010",        /* p */
    "00000F1111110F 0101",        /* q */
    "00001619101010",             /* r */
    "00000F100E011E",             /* s */
    "08081C08080906",             /* t */
    "00001111111 30D",            /* u */
    "00001111110A04",             /* v */
    "00001111151 50A",            /* w */
    "0000110A040A11",             /* x */
    "000011111111 0F 01 0E",      /* y */
    "00001F0204081F",             /* z */
    "02040408040402",             /* { */
    "04040404040404",             /* | */
    "08040402040408",             /* } */
    "00000815020000",             /* ~ */
};

/* Parse a glyph string into 9 row bytes (rows 1..9); spaces are ignored. */
void parse(const char *s, uint8_t rows[9]) {
    std::memset(rows, 0, 9);
    int nib = 0, digits = 0;
    for (; *s; ++s) {
        int v;
        if (*s >= '0' && *s <= '9')
            v = *s - '0';
        else if (*s >= 'A' && *s <= 'F')
            v = *s - 'A' + 10;
        else
            continue;
        if (digits / 2 >= 9)
            break;
        nib = (digits & 1) ? (nib << 4 | v) : v;
        if (digits & 1)
            rows[digits / 2] = static_cast<uint8_t>(nib);
        ++digits;
    }
}

} // namespace

fgp_rect font_glyph_src(unsigned char c) {
    int i = (c >= 0x20 && c <= 0x7E) ? c - 0x20 : '?' - 0x20;
    return {(i % kFontCols) * kFontCellW, (i / kFontCols) * kFontCellH, kFontCellW, kFontCellH};
}

void font_atlas_rgba(std::vector<uint8_t> &out, int *w, int *h) {
    int aw = kFontCols * kFontCellW, ah = kFontRows * kFontCellH;
    out.assign(static_cast<size_t>(aw) * ah * 4, 0);
    for (int i = 0; i < 95; ++i) {
        uint8_t rows[9];
        parse(kGlyphs[i], rows);
        int ox = (i % kFontCols) * kFontCellW, oy = (i / kFontCols) * kFontCellH;
        for (int r = 0; r < 9; ++r)
            for (int b = 0; b < 5; ++b)
                if (rows[r] & (0x10 >> b)) {
                    uint8_t *p = &out[(static_cast<size_t>(oy + 1 + r) * aw + ox + b) * 4];
                    p[0] = p[1] = p[2] = p[3] = 255;
                }
    }
    *w = aw;
    *h = ah;
}

} // namespace overlay
} // namespace fgp
