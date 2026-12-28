// Both native banks and the HD menu use the same Veldin outlines.
#include <host/ui_assets.h>
#include <cstdio>

int main() {
    ui_assets::Face face;
    for (int scale : {2, 3, 4, 6, 8}) {
        for (bool small : {false, true}) {
            const int stride = 18 * scale;
            std::vector<uint32_t> page(stride * stride);
            const int top = small ? 8 : 12;
            auto row = [&](char32_t c, int w, int h, int bearing, int y) {
                if (!face.glyph(c, page.data(), stride, w, h, bearing, scale, small)) return -1;
                int sum = 0;
                for (int x = 0; x < w * scale; ++x) sum += page[y * stride + x] >> 24;
                return sum;
            };
            const int h = row('H', small ? 9 : 13, 11, top, 2 * scale);
            const int i = row('I', small ? 3 : 4, 11, top, 2 * scale);
            // The bowl's top must share the x-height of a and o even
            // though the small bank allocates another row for the tail.
            const int w = small ? 8 : 10;
            const int g = row('g', w, small ? 11 : 10, top + 12, scale);
            const int above = row('g', w, small ? 11 : 10, top + 12, 0);
            const int base = row(U'À', small ? 11 : 15, 14, top - 12, 13 * scale);
            if (i <= 0 || std::abs(h - 2 * i) > h / 10 || g <= 0 || above || base <= 0) {
                std::fprintf(stderr, "Veldin metrics failed at %dx (small %d)\n", scale, small);
                return 1;
            }
        }
    }
}
