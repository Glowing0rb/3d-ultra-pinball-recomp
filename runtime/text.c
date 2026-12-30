/* Text with the built-in 8 x 8 font */
#include "port.h"
#include "../third_party/font8x8_basic.h"
#include "../third_party/font8x8_ext_latin.h"

void overlay_text(Uint32 *px, int pw, int ph, int x, int y, const char *s, Uint32 c)
{
    for (const Uint8 *p = (const Uint8 *)s; *p; p++, x += 8) {
        Uint32 ch = *p;
        if ((ch == 0xC2 || ch == 0xC3) && (p[1] & 0xC0) == 0x80) ch = (ch & 3) << 6 | (*++p & 0x3f);
        const Uint8 *g = ch < 128 ? (const Uint8 *)font8x8_basic[ch] : ch >= 0xA0 ? (const Uint8 *)font8x8_ext_latin[ch - 0xA0] : NULL;
        if (!g) continue;
        for (int j = 0; j < 16; j++) /* double height */
            for (int i = 0; i < 8; i++)
                if (g[j / 2] >> i & 1) {
                    int X = x + i, Y = y + j;
                    if (X >= 0 && Y >= 0 && X < pw && Y < ph) px[Y * pw + X] = c;
                }
    }
}
