/* Bare-metal framebuffer test pattern for the litex_sim SoC.
 * Paints 640x480 RGB565 colour bars + grey ramp at FB_BASE, flushes the LiteDRAM L2 cache
 * so the video DMA sees the data, prints "FBTEST DONE" on the UART and reports uptime.
 * Addresses come from sw/include/memmap.h (generated from config/memmap.json). */
#include <stdint.h>
#include "memmap.h"

#define REG(a) (*(volatile uint32_t *)(a))
#define UART_RXTX   (CSR_UART_BASE + 0x00)
#define UART_TXFULL (CSR_UART_BASE + 0x04)

static void putc_(char c) { while (REG(UART_TXFULL)) ; REG(UART_RXTX) = (uint32_t)c; }
static void puts_(const char *s) { while (*s) putc_(*s++); }
static void puthex(uint32_t v) { for (int i = 28; i >= 0; i -= 4) putc_("0123456789abcdef"[(v >> i) & 15]); }

static uint16_t rgb565(int r, int g, int b) { return (uint16_t)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)); }

int main(void)
{
    static const uint8_t bars[8][3] = {
        {255,255,255},{255,255,0},{0,255,255},{0,255,0},{255,0,255},{255,0,0},{0,0,255},{0,0,0}};
    volatile uint32_t *fb = (volatile uint32_t *)FB_BASE;
    puts_("FBTEST start fb=0x"); puthex(FB_BASE); putc_('\n');
    for (int y = 0; y < 480; y++) {
        for (int x = 0; x < 640; x += 2) {
            uint16_t px[2];
            for (int k = 0; k < 2; k++) {
                int xx = x + k;
                if (y < 320) {
                    const uint8_t *c = bars[xx / 80];
                    px[k] = rgb565(c[0], c[1], c[2]);
                } else {
                    int g = xx * 255 / 639;
                    px[k] = rgb565(g, g, g);
                }
                if (y == 0 || y == 479 || xx == 0 || xx == 639)
                    px[k] = 0xFFFF;
            }
            fb[(y * 640 + x) / 2] = px[0] | ((uint32_t)px[1] << 16);
        }
    }
    /* Flush the write-back L2 (8 KiB) by touching 32 KiB elsewhere in main RAM. */
    volatile uint32_t *flush = (volatile uint32_t *)(HEAP_BASE);
    uint32_t sink = 0;
    for (int i = 0; i < 32 * 1024 / 4; i++) sink += flush[i];
    (void)sink;
    puts_("FBTEST DONE\n");
    for (;;) ;
}
