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

static uint32_t g_frame;               /* DG_DrawFrame calls completed */
static de10_clock_t g_clock;           /* shared deterministic clock formula */
static uint32_t g_stall;               /* consecutive sleeps without a frame (hang guard) */
static uint8_t  g_pal[768];

#define MAILBOX ((volatile uint32_t *)(uintptr_t)DE10_FW_MAILBOX_ADDR)

/* ---- timing ---------------------------------------------------------------------- */

static uint64_t uptime_cycles(void) __attribute__((unused));
static uint64_t uptime_cycles(void)
{
    uint32_t hi, lo;
    REG32(CSR_TIMER0_UPTIME_LATCH) = 1;
    hi = REG32(CSR_TIMER0_UPTIME_CYCLES_HI);
    lo = REG32(CSR_TIMER0_UPTIME_CYCLES_LO);
    return ((uint64_t)hi << 32) | lo;
}

uint32_t DG_GetTicksMs(void)
{
#if defined(DE10_DETERMINISTIC) && DE10_DETERMINISTIC
    return de10_clock_ms(&g_clock);
#else
    return (uint32_t)(uptime_cycles() / (DE10_SYS_CLK_HZ / 1000u));
#endif
}

void DG_SleepMs(uint32_t ms)
{
#if defined(DE10_DETERMINISTIC) && DE10_DETERMINISTIC
    (void)ms;
    de10_clock_on_sleep(&g_clock);
    if (++g_stall > 1000000u) {
        printf("fw_main: deterministic clock stalled\n");
        fflush(stdout);
        de10_fw_exit(2);
    }
#else
    uint64_t end = uptime_cycles() + (uint64_t)ms * (DE10_SYS_CLK_HZ / 1000u);
    while (uptime_cycles() < end) { }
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
    g_frame++;
    de10_clock_on_frame(&g_clock);
    g_stall = 0;

    de10_palette_from_doom(colors, g_pal);
    MAILBOX[0] = DE10_FW_MAILBOX_MAGIC;
    MAILBOX[1] = (uint32_t)(uintptr_t)DG_ScreenBuffer;
    MAILBOX[2] = (uint32_t)(uintptr_t)g_pal;
    MAILBOX[3] = (uint32_t)gametic;
    de10_video_render((const uint8_t *)DG_ScreenBuffer, g_pal, (uint16_t *)(uintptr_t)FB_BASE);
    flush_l2_cache();                       /* push the write-back L2 out to SDRAM before the marker */
    REG32(CSR_CTRL_SCRATCH) = g_frame;          /* frame boundary marker */
}

/* ---- timedemo exit ------------------------------------------------------------------ */
void __real_I_Error(char *error, ...);

void __wrap_I_Error(char *error, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, error);
    vsnprintf(buf, sizeof buf, error, ap);
    va_end(ap);
    if (strncmp(buf, "timed ", 6) == 0) {
        printf("TIMEDEMO RESULT: %s (frames drawn: %u)\n", buf, (unsigned)g_frame);
        fflush(stdout);
        de10_fw_exit(0);
    }
    __real_I_Error("%s", buf);
}

void fw_run_init_array(void);

int main(void)
{
    static char *dargv[] = { "doom", "-iwad", "doom1.wad" FW_ARGS, NULL };
    int dargc = (int)(sizeof dargv / sizeof dargv[0]) - 1;
    doomgeneric_Create(dargc, dargv);
    for (;;) doomgeneric_Tick();
    return 0;
}
