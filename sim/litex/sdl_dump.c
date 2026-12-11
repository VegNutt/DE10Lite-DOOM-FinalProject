/* LD_PRELOAD shim for litex_sim's SDL video module (headless framebuffer capture).
 *
 * litex_sim's "video" module calls SDL_UpdateTexture() once per VGA frame (with --video-vsync)
 * with the full RGBA frame as seen on the VGA pads.  This shim copies every FB_DUMP_EVERY-th
 * frame to $FB_DUMP_PATH (header "FB1 <w> <h>\n" + w*h*4 bytes RGBA, atomically replaced),
 * so that no display is needed (run with SDL_VIDEODRIVER=dummy).
 * Build: gcc -shared -fPIC -O2 -o libsdldump.so sdl_dump.c -ldl
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>

typedef struct SDL_Texture SDL_Texture;
typedef struct SDL_Rect SDL_Rect;
typedef int (*upd_t)(SDL_Texture *, const SDL_Rect *, const void *, int);
typedef int (*qry_t)(SDL_Texture *, unsigned *, int *, int *, int *);

static unsigned long frame_no;

int SDL_UpdateTexture(SDL_Texture *tex, const SDL_Rect *rect, const void *pixels, int pitch)
{
    static upd_t real_upd;
    static qry_t real_qry;
    if (!real_upd) {
        real_upd = (upd_t)dlsym(RTLD_NEXT, "SDL_UpdateTexture");
        real_qry = (qry_t)dlsym(RTLD_NEXT, "SDL_QueryTexture");
    }
    const char *path = getenv("FB_DUMP_PATH");
    const char *ev = getenv("FB_DUMP_EVERY");
    unsigned long every = ev ? strtoul(ev, NULL, 0) : 1;
    if (every == 0) every = 1;
    frame_no++;
    if (path && rect == NULL && (frame_no % every) == 0) {
        int w = 0, h = 0, acc = 0;
        unsigned fmt = 0;
        if (real_qry) real_qry(tex, &fmt, &acc, &w, &h);
        if (w > 0 && h > 0 && pitch == w * 4) {
            char tmp[4096];
            snprintf(tmp, sizeof tmp, "%s.tmp", path);
            FILE *f = fopen(tmp, "wb");
            if (f) {
                fprintf(f, "FB1 %d %d %lu\n", w, h, frame_no);
                fwrite(pixels, 4, (size_t)w * h, f);
                fclose(f);
                rename(tmp, path);
            }
        }
    }
    return real_upd(tex, rect, pixels, pitch);
}
