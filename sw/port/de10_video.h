/* de10_video.h - shared video back end: DOOM 320x200 index frame -> 640x480 RGB565.
 * Used unchanged by the L1 PC build (pc_main.c) and the L2 firmware (fw_main.c).
 * libc + stdint only.
 */
#ifndef DE10_VIDEO_H
#define DE10_VIDEO_H

#include <stdint.h>

#define DE10_SOURCE_WIDTH   320
#define DE10_SOURCE_HEIGHT   200
#define DE10_SCREEN_WIDTH    640
#define DE10_SCREEN_HEIGHT    480
#define DE10_SCREEN_TOP_BORDER ((DE10_SCREEN_HEIGHT - 2 * DE10_SOURCE_HEIGHT) / 2)   /* 40 black rows above and below */

/* Copy DOOM's `colors[256]` (struct color, 4 bytes per entry in memory order B,G,R,A,
 * as in third_party/doomgeneric/i_video.h) into a plain 768-byte R,G,B palette
 * (8-bit values, as DOOM produced them after gamma). */
void de10_palette_from_doom(const void *doom_colors, uint8_t palette_rgb[768]);

/* Quantize an 8-bit channel to 4 bits (v >> 4) and expand to RGB565 by bit replication:
 * R4->R5, G4->G6, B4->B5. */
uint16_t de10_rgb565_from_rgb8(uint8_t r, uint8_t g, uint8_t b);

/* Render one frame: quantize palette, 2x nearest-neighbour upscale to 640x400,
 * place at rows 40..439 of the 640x480 RGB565 buffer `fb` (row-major, stride 640 pixels);
 * rows 0..39 and 440..479 are 0 (black). */
void de10_video_render(const uint8_t *index_frame /* 320*200 */, const uint8_t palette_rgb[768],
                       uint16_t *screen /* 640*480 */);

/* RGB565 -> 8-bit channels by bit replication (used for PNG output and comparisons). */
static inline void de10_rgb565_to_rgb8(uint16_t pixel, uint8_t *r, uint8_t *g, uint8_t *b)
{
    unsigned r5 = (pixel >> 11) & 31u, g6 = (pixel >> 5) & 63u, b5 = pixel & 31u;
    *r = (uint8_t)((r5 << 3) | (r5 >> 2));
    *g = (uint8_t)((g6 << 2) | (g6 >> 4));
    *b = (uint8_t)((b5 << 3) | (b5 >> 2));
}

#endif /* DE10_VIDEO_H */
