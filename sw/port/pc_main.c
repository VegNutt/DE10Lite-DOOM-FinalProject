/* pc_main.c - L1 PC back end for doomgeneric (headless).
 *
 * Platform-specific parts only: command line, timing, scripted keys, file/PNG dumps.
 * Video conversion lives in the shared de10_video.c; the firmware (fw_main.c) replaces this file.
 *
 * Build flags: -DCMAP256 -DDOOMGENERIC_RESX=320 -DDOOMGENERIC_RESY=200 [-DDE10_DETERMINISTIC=1]
 *   -Wl,--wrap=I_Error   (lets us turn the timedemo "error" exit into exit code 0)
 *
 * Own options (removed from argv before DOOM sees it):
 *   --keys FILE          key script, lines "<frame> <down|up> <key>"
 *   --dump-index N[,M..] write frame_N.idx (64000 B) and frame_N.pal (768 B)
 *   --png N:PATH         write the 640x480 RGB565 frame as PNG (repeatable)
 *   --out-dir DIR        directory for frame_N.* (default ".")
 *   --frames N           stop after N frames
 *   --window             accepted, ignored (headless only)
 * Frame numbering: frame N = the N-th DG_DrawFrame() call (1-based). A key line with
 * frame F is delivered to the game once F frames have been drawn (F=0: before the first).
 * With no outputs and no --frames the program runs until DOOM exits.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <stdint.h>
#include <time.h>

#include "doomgeneric.h"
#include "doomkeys.h"
#include "i_video.h"
#include "de10_video.h"
#include "de10_time.h"
#include "keymap.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#define MAX_KEYS   4096
#define MAX_DUMPS  64
#define MAX_PNGS   64

typedef struct { uint32_t frame; int pressed; unsigned char key; } key_event_t;
typedef struct { uint32_t frame; char path[512]; int done; } png_request_t;

static key_event_t g_keys[MAX_KEYS];
static int g_key_event_count, g_next_key_event;
static uint32_t g_dump_frames[MAX_DUMPS];
static int g_dump_done[MAX_DUMPS];
static int g_dump_count;
static png_request_t g_png_requests[MAX_PNGS];
static int g_png_count;
static const char *g_outdir = ".";
static uint32_t g_maxframes;           /* 0 = unlimited */
static uint32_t g_frames_drawn;               /* DG_DrawFrame calls completed */
static de10_clock_t g_fixed_clock;           /* deterministic clock (shared formula, de10_time.h) */
static uint32_t g_sleeps_without_frame;               /* consecutive idle sleeps without a frame (hang guard) */

static uint16_t g_screen[DE10_SCREEN_WIDTH * DE10_SCREEN_HEIGHT];
static uint8_t  g_palette[768];

/* ---- timing ---------------------------------------------------------------------- */

uint32_t DG_GetTicksMs(void)
{
#if defined(DE10_DETERMINISTIC) && DE10_DETERMINISTIC
    return de10_clock_ms(&g_fixed_clock);
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint32_t)(ts.tv_sec * 1000u + ts.tv_nsec / 1000000u);
#endif
}

void DG_SleepMs(uint32_t ms)
{
#if defined(DE10_DETERMINISTIC) && DE10_DETERMINISTIC
    (void)ms;
    de10_clock_on_sleep(&g_fixed_clock);
    if (++g_sleeps_without_frame > 1000000u) {
        fprintf(stderr, "pc_main: deterministic clock stalled (1e6 sleeps without a frame)\n");
        exit(2);
    }
#else
    struct timespec ts;
    ts.tv_sec = ms / 1000u;
    ts.tv_nsec = (long)(ms % 1000u) * 1000000L;
    nanosleep(&ts, NULL);
#endif
}

void DG_Init(void) {}
void DG_SetWindowTitle(const char *title) { (void)title; }

/* ---- keys ------------------------------------------------------------------------ */

int DG_GetKey(int *pressed, unsigned char *key)
{
    if (g_next_key_event < g_key_event_count && g_keys[g_next_key_event].frame <= g_frames_drawn) {
        *pressed = g_keys[g_next_key_event].pressed;
        *key = g_keys[g_next_key_event].key;
        g_next_key_event++;
        return 1;
    }
    return 0;
}

static void load_keys(const char *path)
{
    char line[256];
    int lineno = 0;
    FILE *f = fopen(path, "r");
    if (!f) { fprintf(stderr, "pc_main: cannot open key script %s\n", path); exit(1); }
    while (fgets(line, sizeof line, f)) {
        unsigned fr; char act[16], name[64];
        char *hash = strchr(line, '#');
        lineno++;
        if (hash) *hash = 0;
        if (sscanf(line, "%u %15s %63s", &fr, act, name) != 3) {
            if (strspn(line, " \t\r\n") != strlen(line))
                fprintf(stderr, "pc_main: %s:%d: bad line ignored\n", path, lineno);
            continue;
        }
        {
            int down = de10_ascii_lower_eq(act, "down");
            unsigned char k = de10_key_from_name(name);
            if (!down && !de10_ascii_lower_eq(act, "up")) {
                fprintf(stderr, "pc_main: %s:%d: action must be down|up\n", path, lineno); exit(1);
            }
            if (!k) { fprintf(stderr, "pc_main: %s:%d: unknown key %s\n", path, lineno, name); exit(1); }
            if (g_key_event_count >= MAX_KEYS) { fprintf(stderr, "pc_main: too many key events\n"); exit(1); }
            if (g_key_event_count && fr < g_keys[g_key_event_count - 1].frame) {
                fprintf(stderr, "pc_main: %s:%d: frames must be non-decreasing\n", path, lineno); exit(1);
            }
            g_keys[g_key_event_count].frame = fr; g_keys[g_key_event_count].pressed = down; g_keys[g_key_event_count].key = k;
            g_key_event_count++;
        }
    }
    fclose(f);
}

/* ---- output ---------------------------------------------------------------------- */

static void write_file(const char *path, const void *data, size_t n)
{
    FILE *f = fopen(path, "wb");
    if (!f || fwrite(data, 1, n, f) != n) {
        fprintf(stderr, "pc_main: cannot write %s\n", path); exit(1);
    }
    fclose(f);
}

static void write_png(const char *path)
{
    static uint8_t rgb[DE10_SCREEN_WIDTH * DE10_SCREEN_HEIGHT * 3];
    int i;
    for (i = 0; i < DE10_SCREEN_WIDTH * DE10_SCREEN_HEIGHT; i++)
        de10_rgb565_to_rgb8(g_screen[i], &rgb[i * 3], &rgb[i * 3 + 1], &rgb[i * 3 + 2]);
    if (!stbi_write_png(path, DE10_SCREEN_WIDTH, DE10_SCREEN_HEIGHT, 3, rgb, DE10_SCREEN_WIDTH * 3)) {
        fprintf(stderr, "pc_main: cannot write %s\n", path); exit(1);
    }
    printf("pc_main: frame %u -> %s\n", (unsigned)g_frames_drawn, path);
}

static int all_done(void)
{
    int i;
    if (g_dump_count + g_png_count == 0) return 0;
    for (i = 0; i < g_dump_count; i++) if (!g_dump_done[i]) return 0;
    for (i = 0; i < g_png_count; i++) if (!g_png_requests[i].done) return 0;
    return 1;
}

void DG_DrawFrame(void)
{
    int i;
    g_frames_drawn++;
    de10_clock_on_frame(&g_fixed_clock);
    g_sleeps_without_frame = 0;

    de10_palette_from_doom(colors, g_palette);
    de10_video_render((const uint8_t *)DG_ScreenBuffer, g_palette, g_screen);

    for (i = 0; i < g_dump_count; i++) {
        if (!g_dump_done[i] && g_dump_frames[i] == g_frames_drawn) {
            char p[600];
            snprintf(p, sizeof p, "%s/frame_%u.idx", g_outdir, (unsigned)g_frames_drawn);
            write_file(p, DG_ScreenBuffer, DE10_SOURCE_WIDTH * DE10_SOURCE_HEIGHT);
            snprintf(p, sizeof p, "%s/frame_%u.pal", g_outdir, (unsigned)g_frames_drawn);
            write_file(p, g_palette, sizeof g_palette);
            g_dump_done[i] = 1;
        }
    }
    for (i = 0; i < g_png_count; i++) {
        if (!g_png_requests[i].done && g_png_requests[i].frame == g_frames_drawn) {
            write_png(g_png_requests[i].path);
            g_png_requests[i].done = 1;
        }
    }
    if (all_done() || (g_maxframes && g_frames_drawn >= g_maxframes)) {
        fflush(stdout);
        exit(0);
    }
}

/* ---- timedemo exit code ------------------------------------------------------------ */
/* DOOM ends a timedemo by calling I_Error("timed %i gametics in %i realtics (%f fps)").
 * Intercept it (linker --wrap) so a finished timedemo prints its result and exits 0. */
void __real_I_Error(char *error, ...);

void __wrap_I_Error(char *error, ...)
{
    char buf[512];
    va_list ap;
    va_start(ap, error);
    vsnprintf(buf, sizeof buf, error, ap);
    va_end(ap);
    if (strncmp(buf, "timed ", 6) == 0) {
        printf("TIMEDEMO RESULT: %s (frames drawn: %u)\n", buf, (unsigned)g_frames_drawn);
        fflush(stdout);
        exit(0);
    }
    __real_I_Error("%s", buf);
}

/* ---- main ------------------------------------------------------------------------ */

static void add_dump_list(char *list)
{
    char *tok = strtok(list, ",");
    while (tok) {
        if (g_dump_count >= MAX_DUMPS) { fprintf(stderr, "pc_main: too many --dump-index\n"); exit(1); }
        g_dump_frames[g_dump_count++] = (uint32_t)strtoul(tok, NULL, 10);
        tok = strtok(NULL, ",");
    }
}

int main(int argc, char **argv)
{
    char **doom_argv = (char **)malloc(sizeof(char *) * (size_t)(argc + 1));
    int doom_argc = 0, i;

    for (i = 0; i < argc; i++) {
        const char *a = argv[i];
        if (i > 0 && !strcmp(a, "--keys") && i + 1 < argc) load_keys(argv[++i]);
        else if (i > 0 && !strcmp(a, "--dump-index") && i + 1 < argc) {
            char *copy = strdup(argv[++i]);
            add_dump_list(copy);
            free(copy);
        } else if (i > 0 && !strcmp(a, "--png") && i + 1 < argc) {
            const char *spec = argv[++i];
            const char *colon = strchr(spec, ':');
            if (!colon || g_png_count >= MAX_PNGS) { fprintf(stderr, "pc_main: --png N:PATH\n"); return 1; }
            g_png_requests[g_png_count].frame = (uint32_t)strtoul(spec, NULL, 10);
            snprintf(g_png_requests[g_png_count].path, sizeof g_png_requests[g_png_count].path, "%s", colon + 1);
            g_png_count++;
        } else if (i > 0 && !strcmp(a, "--out-dir") && i + 1 < argc) g_outdir = argv[++i];
        else if (i > 0 && !strcmp(a, "--frames") && i + 1 < argc) g_maxframes = (uint32_t)strtoul(argv[++i], NULL, 10);
        else if (i > 0 && !strcmp(a, "--window")) fprintf(stderr, "pc_main: --window not implemented, running headless\n");
        else doom_argv[doom_argc++] = argv[i];
    }
    doom_argv[doom_argc] = NULL;

    doomgeneric_Create(doom_argc, doom_argv);
    for (;;) doomgeneric_Tick();
    return 0;
}
