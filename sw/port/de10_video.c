/* de10_video.c - shared video back end (see de10_video.h). libc only. */
#include <string.h>
#include "de10_video.h"

void de10_palette_from_doom(const void *doom_colors, uint8_t pal_rgb[768])
{
    const uint8_t *c = (const uint8_t *)doom_colors;   /* B,G,R,A per entry (little endian) */
    int i;
    for (i = 0; i < 256; i++) {
        pal_rgb[i * 3 + 0] = c[i * 4 + 2];
        pal_rgb[i * 3 + 1] = c[i * 4 + 1];
        pal_rgb[i * 3 + 2] = c[i * 4 + 0];
    }
}

uint16_t de10_rgb565_from_rgb8(uint8_t r, uint8_t g, uint8_t b)
{
    unsigned r4 = r >> 4, g4 = g >> 4, b4 = b >> 4;
    unsigned r5 = (r4 << 1) | (r4 >> 3);
    unsigned g6 = (g4 << 2) | (g4 >> 2);
    unsigned b5 = (b4 << 1) | (b4 >> 3);
    return (uint16_t)((r5 << 11) | (g6 << 5) | b5);
}

void de10_video_render(const uint8_t *idx, const uint8_t pal_rgb[768], uint16_t *fb)
{
    uint16_t lut[256];
    int i, x, y;

    for (i = 0; i < 256; i++)
        lut[i] = de10_rgb565_from_rgb8(pal_rgb[i * 3], pal_rgb[i * 3 + 1], pal_rgb[i * 3 + 2]);

    memset(fb, 0, (size_t)DE10_FB_W * DE10_FB_YOFF * sizeof(uint16_t));
    memset(fb + (size_t)DE10_FB_W * (DE10_FB_YOFF + 2 * DE10_SRC_H), 0,
           (size_t)DE10_FB_W * DE10_FB_YOFF * sizeof(uint16_t));

    for (y = 0; y < DE10_SRC_H; y++) {
        uint16_t *row0 = fb + (size_t)DE10_FB_W * (DE10_FB_YOFF + 2 * y);
        uint16_t *row1 = row0 + DE10_FB_W;
        const uint8_t *src = idx + (size_t)DE10_SRC_W * y;
        for (x = 0; x < DE10_SRC_W; x++) {
            uint16_t p = lut[src[x]];
            row0[2 * x] = row0[2 * x + 1] = p;
        }
        memcpy(row1, row0, (size_t)DE10_FB_W * sizeof(uint16_t));
    }
}
