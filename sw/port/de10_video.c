/* de10_video.c - shared video back end (see de10_video.h). libc only. */
#include <string.h>
#include "de10_video.h"

void de10_palette_from_doom(const void *doom_colors, uint8_t palette_rgb[768])
{
    const uint8_t *doom_bytes = (const uint8_t *)doom_colors;   /* B,G,R,A per entry (little endian) */
    int i;
    for (i = 0; i < 256; i++) {
        palette_rgb[i * 3 + 0] = doom_bytes[i * 4 + 2];
        palette_rgb[i * 3 + 1] = doom_bytes[i * 4 + 1];
        palette_rgb[i * 3 + 2] = doom_bytes[i * 4 + 0];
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

void de10_video_render(const uint8_t *index_frame, const uint8_t palette_rgb[768], uint16_t *screen)
{
    uint16_t rgb565_palette[256];
    int i, x, y;

    for (i = 0; i < 256; i++)
        rgb565_palette[i] = de10_rgb565_from_rgb8(palette_rgb[i * 3], palette_rgb[i * 3 + 1], palette_rgb[i * 3 + 2]);

    memset(screen, 0, (size_t)DE10_SCREEN_WIDTH * DE10_SCREEN_TOP_BORDER * sizeof(uint16_t));
    memset(screen + (size_t)DE10_SCREEN_WIDTH * (DE10_SCREEN_TOP_BORDER + 2 * DE10_SOURCE_HEIGHT), 0,
           (size_t)DE10_SCREEN_WIDTH * DE10_SCREEN_TOP_BORDER * sizeof(uint16_t));

    for (y = 0; y < DE10_SOURCE_HEIGHT; y++) {
        uint16_t *upper_row = screen + (size_t)DE10_SCREEN_WIDTH * (DE10_SCREEN_TOP_BORDER + 2 * y);
        uint16_t *lower_row = upper_row + DE10_SCREEN_WIDTH;
        const uint8_t *source_row = index_frame + (size_t)DE10_SOURCE_WIDTH * y;
        for (x = 0; x < DE10_SOURCE_WIDTH; x++) {
            uint16_t pixel = rgb565_palette[source_row[x]];
            upper_row[2 * x] = upper_row[2 * x + 1] = pixel;
        }
        memcpy(lower_row, upper_row, (size_t)DE10_SCREEN_WIDTH * sizeof(uint16_t));
    }
}
