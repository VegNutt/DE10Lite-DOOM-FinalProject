/* fw_main.c - L2 rv32im bare-metal back end for doomgeneric (replaces pc_main.c).
 *
 * Shares de10_video.c, de10_time.h and keymap.h with the PC build.
 * Build flags: -DCMAP256 -DDOOMGENERIC_RESX=320 -DDOOMGENERIC_RESY=200 [-DDE10_DETERMINISTIC=1]
 *   -DFW_ARGS=',"-timedemo","demo1"'  extra DOOM arguments (compile-time; each preceded by a comma)
 *   -Wl,--wrap=I_Error                the timedemo "error" exit becomes exit status 0
 * Protocol with the simulator / litex_sim: sw/fw/de10_fw.h.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>

#include "doomgeneric.h"
#include "i_video.h"
#include "de10_video.h"
#include "de10_time.h"
#include "keymap.h"
#include "../fw/de10_fw.h"

#ifndef FW_ARGS
#define FW_ARGS
#endif

extern int gametic;

static uint32_t g_frames_drawn;               /* DG_DrawFrame calls completed */
static de10_clock_t g_fixed_clock;           /* shared deterministic clock formula */
static uint32_t g_sleeps_without_frame;               /* consecutive sleeps without a frame (hang guard) */
static uint8_t  g_palette[768];

#define FRAME_INFO ((volatile uint32_t *)(uintptr_t)DE10_FW_FRAME_INFO_ADDR)

/* ---- timing ---------------------------------------------------------------------- */

static uint64_t read_uptime_cycles(void) __attribute__((unused));
static uint64_t read_uptime_cycles(void)
{
    uint32_t high_word, low_word;
    REG32(CSR_TIMER0_UPTIME_LATCH) = 1;
    high_word = REG32(CSR_TIMER0_UPTIME_CYCLES_HI);
    low_word = REG32(CSR_TIMER0_UPTIME_CYCLES_LO);
    return ((uint64_t)high_word << 32) | low_word;
}

uint32_t DG_GetTicksMs(void)
{
#if defined(DE10_DETERMINISTIC) && DE10_DETERMINISTIC
    return de10_clock_ms(&g_fixed_clock);
#else
    return (uint32_t)(read_uptime_cycles() / (DE10_SYS_CLK_HZ / 1000u));
#endif
}

void DG_SleepMs(uint32_t ms)
{
#if defined(DE10_DETERMINISTIC) && DE10_DETERMINISTIC
    (void)ms;
    de10_clock_on_sleep(&g_fixed_clock);
    if (++g_sleeps_without_frame > 1000000u) {
        printf("fw_main: deterministic clock stalled\n");
        fflush(stdout);
        de10_fw_exit(2);
    }
#else
    uint64_t end = read_uptime_cycles() + (uint64_t)ms * (DE10_SYS_CLK_HZ / 1000u);
    while (read_uptime_cycles() < end) { }
#endif
}

void DG_Init(void) {}
void DG_SetWindowTitle(const char *title) { (void)title; }
int DG_GetKey(int *pressed, unsigned char *key) { (void)pressed; (void)key; return 0; }

/* ---- video ----------------------------------------------------------------------- */

/* LiteDRAM has an 8 KiB write-back L2; the VexRiscv D$ is write-through.  Reading a >= 16 KiB region that
 * does not overlap the framebuffer, one word per 32 B (= D$ line, every fill reads whole L2 lines), evicts
 * every L2 line so the framebuffer reaches SDRAM.  Region: l2_flush_base/size from memmap.h (reserved, read-only,
 * outside the heap). */
#define FLUSH_L2_BYTES  ((uint32_t)L2_FLUSH_SIZE)
#define FLUSH_L2_BASE   ((uintptr_t)L2_FLUSH_BASE)

static uint32_t g_flush_sink;
static void flush_l2_cache(void)
{
    const volatile uint32_t *p = (const volatile uint32_t *)FLUSH_L2_BASE;
    uint32_t acc = 0;
    uint32_t i;
    for (i = 0; i < FLUSH_L2_BYTES / 4u; i += 8u) acc += p[i];
    g_flush_sink = acc;
}

void DG_DrawFrame(void)
{
    g_frames_drawn++;
    de10_clock_on_frame(&g_fixed_clock);
    g_sleeps_without_frame = 0;

    de10_palette_from_doom(colors, g_palette);
    FRAME_INFO[0] = DE10_FW_FRAME_INFO_MAGIC;
    FRAME_INFO[1] = (uint32_t)(uintptr_t)DG_ScreenBuffer;
    FRAME_INFO[2] = (uint32_t)(uintptr_t)g_palette;
    FRAME_INFO[3] = (uint32_t)gametic;
    de10_video_render((const uint8_t *)DG_ScreenBuffer, g_palette, (uint16_t *)(uintptr_t)FB_BASE);
    flush_l2_cache();                       /* push the write-back L2 out to SDRAM before the marker */
    REG32(CSR_CTRL_SCRATCH) = g_frames_drawn;          /* frame boundary marker */
}

/* ---- timedemo exit ------------------------------------------------------------------ */
void __real_I_Error(char *error, ...);

void __wrap_I_Error(char *error, ...)
{
    char message[512];
    va_list args;
    va_start(args, error);
    vsnprintf(message, sizeof message, error, args);
    va_end(args);
    if (strncmp(message, "timed ", 6) == 0) {
        printf("TIMEDEMO RESULT: %s (frames drawn: %u)\n", message, (unsigned)g_frames_drawn);
        fflush(stdout);
        de10_fw_exit(0);
    }
    __real_I_Error("%s", message);
}

void fw_run_init_array(void);

int main(void)
{
    static char *doom_argv[] = { "doom", "-iwad", "doom1.wad" FW_ARGS, NULL };
    int doom_argc = (int)(sizeof doom_argv / sizeof doom_argv[0]) - 1;
    doomgeneric_Create(doom_argc, doom_argv);
    for (;;) doomgeneric_Tick();
    return 0;
}
