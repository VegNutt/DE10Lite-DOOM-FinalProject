/* syscalls.c - newlib stubs for the bare-metal DOOM firmware.
 *   _sbrk   : HEAP_BASE .. HEAP_END (new memory is zeroed on first use)
 *   files   : read-only "doom1.wad" from WAD_BASE (word 0 = length, content from WAD_BASE+4)
 *   _write  : fd 1/2 -> UART CSR
 * Busy-wait loops here never call DG_SleepMs (the clock in de10_time.h only moves with frames/sleeps from DOOM).
 */
#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/time.h>
#include <stdint.h>
#include "de10_fw.h"

extern void (*__init_array_start[])(void);
extern void (*__init_array_end[])(void);

void fw_run_init_array(void)
{
    void (**f)(void);
    for (f = __init_array_start; f < __init_array_end; f++) (*f)();
}

void *_sbrk(ptrdiff_t incr)
{
    static char *heap_break;
    char *previous_break;
    char *const heap_start = (char *)(uintptr_t)HEAP_BASE, *const heap_end = (char *)(uintptr_t)HEAP_END;
    if (!heap_break) heap_break = heap_start;
    previous_break = heap_break;
    if (incr > 0) {
        if ((size_t)incr > (size_t)(heap_end - heap_break)) { errno = ENOMEM; return (void *)-1; }
        memset(previous_break, 0, (size_t)incr);       /* zone/heap memory starts zeroed (hardware RAM contents are undefined) */
    } else if (heap_break + incr < heap_start) { errno = ENOMEM; return (void *)-1; }
    heap_break += incr;
    return previous_break;
}

/* ---- UART ---- */
static void uart_putc(char c)
{
    while (REG32(CSR_UART_TXFULL)) { }
    REG32(CSR_UART_RXTX) = (uint8_t)c;
}

/* ---- WAD file ---- */
#define WAD_FD 3
static int wad_open;
static uint32_t wad_pos;
#define WAD_LEN (*(volatile uint32_t *)(uintptr_t)WAD_BASE)
#define WAD_DATA ((const uint8_t *)(uintptr_t)(WAD_BASE + 4u))

static int is_wad_name(const char *p)
{
    const char *base = p, *q;
    for (q = p; *q; q++) if (*q == '/' || *q == '\\') base = q + 1;
    for (q = "doom1.wad"; *base && *q; base++, q++) {
        char c = *base;
        if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
        if (c != *q) return 0;
    }
    return *base == 0 && *q == 0;
}

int _open(const char *name, int flags, int mode)
{
    (void)mode;
    if (((flags & 3) == 0) && is_wad_name(name) && !wad_open && WAD_LEN != 0 && WAD_LEN <= WAD_MAX) {
        wad_open = 1; wad_pos = 0;
        return WAD_FD;
    }
    errno = ENOENT;
    return -1;
}

int _close(int fd)
{
    if (fd == WAD_FD && wad_open) { wad_open = 0; return 0; }
    if (fd >= 0 && fd <= 2) return 0;
    errno = EBADF;
    return -1;
}

int _read(int fd, char *buf, int n)
{
    if (fd == WAD_FD && wad_open) {
        uint32_t remaining = WAD_LEN - wad_pos;
        if (n < 0) { errno = EINVAL; return -1; }
        if ((uint32_t)n > remaining) n = (int)remaining;
        memcpy(buf, WAD_DATA + wad_pos, (size_t)n);
        wad_pos += (uint32_t)n;
        return n;
    }
    if (fd == 0) return 0;
    errno = EBADF;
    return -1;
}

int _write(int fd, const char *buf, int n)
{
    int i;
    if (fd != 1 && fd != 2) { errno = EBADF; return -1; }
    for (i = 0; i < n; i++) uart_putc(buf[i]);
    return n;
}

off_t _lseek(int fd, off_t off, int whence)
{
    if (fd == WAD_FD && wad_open) {
        int64_t new_position;
        switch (whence) {
        case 0: new_position = off; break;
        case 1: new_position = (int64_t)wad_pos + off; break;
        case 2: new_position = (int64_t)WAD_LEN + off; break;
        default: errno = EINVAL; return -1;
        }
        if (new_position < 0) { errno = EINVAL; return -1; }
        wad_pos = (uint32_t)new_position;
        return (off_t)new_position;
    }
    errno = ESPIPE;
    return -1;
}

int _fstat(int fd, struct stat *st)
{
    memset(st, 0, sizeof *st);
    if (fd == WAD_FD && wad_open) { st->st_mode = S_IFREG | 0444; st->st_size = (off_t)WAD_LEN; return 0; }
    if (fd >= 0 && fd <= 2) { st->st_mode = S_IFCHR | 0666; return 0; }
    errno = EBADF;
    return -1;
}

int _stat(const char *name, struct stat *st)
{
    memset(st, 0, sizeof *st);
    if (is_wad_name(name) && WAD_LEN != 0) { st->st_mode = S_IFREG | 0444; st->st_size = (off_t)WAD_LEN; return 0; }
    errno = ENOENT;
    return -1;
}

int _isatty(int fd) { return fd >= 0 && fd <= 2; }
int _getpid(void) { return 1; }
int _kill(int pid, int sig) { (void)pid; (void)sig; errno = EINVAL; return -1; }
int _link(const char *a, const char *b) { (void)a; (void)b; errno = EMLINK; return -1; }
int _unlink(const char *a) { (void)a; errno = ENOENT; return -1; }
int mkdir(const char *p, mode_t m) { (void)p; (void)m; errno = EACCES; return -1; }
int _gettimeofday(struct timeval *tv, void *tz) { (void)tz; if (tv) { tv->tv_sec = 0; tv->tv_usec = 0; } return 0; }

void _exit(int code)
{
    de10_fw_exit((uint32_t)code);
}
