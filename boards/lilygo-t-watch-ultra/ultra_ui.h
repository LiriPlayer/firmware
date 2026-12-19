#pragma once
#include <stdint.h>
// Physical 410x502 CO5300, also used rotated. Leave room for the curved glass.
// Distances from the short edge: 10 px at the status line, 40 at the title,
// 66 at the list, 12 under the footer. Keep the whole middle of the panel.
namespace UltraUI {
constexpr int statusInset = 90;
constexpr int titleInset = 50;
constexpr int listInset = 28;
constexpr int listTop = 66;
constexpr int bottomGap = 20; // above the 36 px footer
constexpr int footerInset = 86;
constexpr int footerHeight = 24;
constexpr int closeWidth = 46;
constexpr int previewMs = 500;

inline int footerEdge(int width, int index) {
    return footerInset + (width - 2 * footerInset) * index / 3;
}

// eigen 13d: bottom navigation of the tile menus (< home >). Drawn as one
// capsule as wide as the tile grid. The hit zones are larger than the drawing:
// the full panel width without gaps, from just under the tiles (which end at
// height-50) down to the bottom edge, because the finger lands lower than aimed.
constexpr int navPad = 34;
constexpr int navHeight = 54;
constexpr int navHitAbove = 48; // hit zone starts at height-48
inline int navTop(int height) { return height - 44; }
inline int navEdge(int width, int index) { return navPad + (width - 2 * navPad) * index / 3; }
// -1 outside, 0 previous page, 1 home/back, 2 next page.
inline int navSlot(int width, int height, int x, int y) {
    if (y < height - navHitAbove) return -1;
    return x < navEdge(width, 1) ? 0 : (x < navEdge(width, 2) ? 1 : 2);
}

struct KeyPreview {
    char glyph = 0;
    int key = -1;
    uint32_t since = 0;
    constexpr void clear() {
        glyph = 0;
        key = -1;
    }
    constexpr void show(char c, int index, uint32_t now) {
        glyph = c == ' ' ? '_' : c;
        key = index;
        since = now;
    }
    constexpr bool expire(uint32_t now) {
        if (key < 0 || uint32_t(now - since) < previewMs) return false;
        clear();
        return true;
    }
};
} // namespace UltraUI
