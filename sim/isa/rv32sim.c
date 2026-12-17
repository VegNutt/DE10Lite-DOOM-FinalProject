/* rv32sim.c - minimal rv32im + Zicsr instruction-set simulator for the DE10-Lite DOOM firmware (L2).
 *
 * Single hart, no interrupts, no traps (any unsupported instruction ends the run with exit status 3).
 * Loads build/l2/image.bin (see tools/mkimage.py) into 64 MiB of main_ram, PC starts at fw_base.
 * Counts instructions, loads/stores, branches and models direct-mapped I$/D$ to produce a cycle estimate:
 *     cycles = instr * CPI_base + (I_miss + D_miss) * miss_penalty
 * MMIO (LiteX CSR layout, addresses from sw/include/memmap.h): UART tx -> stdout, timer0 uptime = model cycles,
 * ctrl_scratch write = frame event / exit.  Protocol: sw/fw/de10_fw.h, usage: sim/isa/README.md.
 *
 * Build: make -C sim/isa   (gcc -O2)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <inttypes.h>
#include <time.h>

#include "memmap.h"
#include "de10_video.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

/* ---- protocol constants (must match sw/fw/de10_fw.h) --------------------------------------- */
#define EXIT_BASE      0xD0E00000u
#define FRAME_INFO_MAGIC  0x4D303144u
#define FRAME_INFO_ADDR   (FW_BASE + 0x10u)

#define RAM_BASE ((uint32_t)MAIN_RAM_BASE)
#define RAM_SIZE ((uint32_t)MAIN_RAM_SIZE)

#define MMIO_BASE 0xF0000000u   /* LiteX CSR region (everything at or above this address is MMIO) */
/* CSR addresses: CSR_* from memmap.h (generated from config/memmap.json / LiteX csr.json) */
#define REG_CTRL_RESET    ((uint32_t)CSR_CTRL_RESET)
#define REG_CTRL_SCRATCH  ((uint32_t)CSR_CTRL_SCRATCH)
#define REG_CTRL_BUSERR   ((uint32_t)CSR_CTRL_BUS_ERRORS)
#define REG_UART_RXTX     ((uint32_t)CSR_UART_RXTX)
#define REG_UART_TXFULL   ((uint32_t)CSR_UART_TXFULL)
#define REG_UART_RXEMPTY  ((uint32_t)CSR_UART_RXEMPTY)
#define REG_UART_TXEMPTY  ((uint32_t)CSR_UART_TXEMPTY)
#define REG_T0_LATCH      ((uint32_t)CSR_TIMER0_UPTIME_LATCH)
#define REG_T0_HI         ((uint32_t)CSR_TIMER0_UPTIME_CYCLES_HI)
#define REG_T0_LO         ((uint32_t)CSR_TIMER0_UPTIME_CYCLES_LO)

/* ---- cache model --------------------------------------------------------------------------- */
typedef struct {
    uint32_t *tag;          /* tag+1 (0 = invalid) */
    uint32_t line_count, line_shift, index_mask;
} cache_t;

static void cache_init(cache_t *cache, uint32_t bytes, uint32_t line)
{
    uint32_t shift = 0;
    while ((1u << shift) < line) shift++;
    cache->line_shift = shift;
    cache->line_count = bytes / line;
    cache->index_mask = cache->line_count - 1u;
    if ((cache->line_count & cache->index_mask) != 0 || cache->line_count == 0 || (1u << shift) != line) {
        fprintf(stderr, "rv32sim: cache size and line size must be powers of two\n"); exit(1);
    }
    cache->tag = (uint32_t *)calloc(cache->line_count, sizeof(uint32_t));
}

/* returns 1 on miss (and fills the line) */
static inline int cache_access(cache_t *cache, uint32_t addr, int allocate)
{
    uint32_t line = addr >> cache->line_shift;
    uint32_t index = line & cache->index_mask;
    uint32_t tag = (line >> 0) + 1u;           /* full line address as tag: simple and exact */
    if (cache->tag[index] == tag) return 0;
    if (allocate) cache->tag[index] = tag;
    return 1;
}

/* ---- simulator state ----------------------------------------------------------------------- */
typedef struct {
    uint32_t frame, gametic;
    uint64_t instr, loads, stores, branches, imiss, dmiss;
} frame_record_t;

static uint8_t *ram;
static uint32_t x[32];
static uint32_t pc;

static uint64_t instruction_count, load_count, store_count, branch_count, taken_branch_count, mul_count, div_count, jump_count;
static uint64_t imiss_count, dmiss_count, dstore_miss_count, mmio_count, misaligned_count;
static cache_t icache, dcache;
static double cpi_base = 1.3;
static uint32_t cpi_milli = 1300;
static uint32_t miss_penalty = 20;
static int store_alloc;
static uint32_t sys_clk_hz = 50000000u;

static uint32_t scratch = 0x12345678u;
static uint64_t latched_uptime;
static uint32_t frame_no;
static frame_record_t *frames;
static size_t frame_count, frame_capacity;
static uint64_t last_instr, last_load, last_store, last_branch, last_imiss, last_dmiss;

static const char *out_dir = ".";
static uint32_t dump_frames[256]; static int dump_done[256]; static int dump_count;
typedef struct { uint32_t frame; char path[512]; int done; } png_request_t;
static png_request_t pngs[64]; static int png_count;
static uint32_t stop_frame;          /* 0 = none */
static int run_to_end;
static int quiet;
static uint32_t warned_csr[64]; static int warned_csr_count;
static int exit_requested; static int exit_code;

static inline uint64_t model_cycles(void)
{
    return (instruction_count * cpi_milli) / 1000u + (imiss_count + dmiss_count) * (uint64_t)miss_penalty;
}

/* ---- MMIO ----------------------------------------------------------------------------------- */
static void warn_csr_once(uint32_t addr, int write)
{
    int i;
    for (i = 0; i < warned_csr_count; i++) if (warned_csr[i] == addr) return;
    if (warned_csr_count < 64) warned_csr[warned_csr_count++] = addr;
    fprintf(stderr, "rv32sim: warning: first %s of unmodelled CSR 0x%08" PRIx32 " at pc=0x%08" PRIx32 " (reads 0, writes ignored)\n",
            write ? "write" : "read", addr, pc);
}

static void write_file(const char *path, const void *d, size_t n)
{
    FILE *f = fopen(path, "wb");
    if (!f || fwrite(d, 1, n, f) != n) { fprintf(stderr, "rv32sim: cannot write %s\n", path); exit(1); }
    fclose(f);
}

static int all_dumps_done(void)
{
    int i;
    if (dump_count + png_count == 0) return 0;
    for (i = 0; i < dump_count; i++) if (!dump_done[i]) return 0;
    for (i = 0; i < png_count; i++) if (!pngs[i].done) return 0;
    return 1;
}

static inline const uint8_t *ram_ptr(uint32_t addr, uint32_t len)
{
    uint32_t off = addr - RAM_BASE;
    if (off >= RAM_SIZE || off + len > RAM_SIZE) return NULL;
    return ram + off;
}

static void on_frame(uint32_t n)
{
    uint32_t info_magic = 0, index_addr = 0, palette_addr = 0, gametic = 0;
    const uint8_t *frame_info = ram_ptr(FRAME_INFO_ADDR, 16);
    int i;
    if (frame_info) {
        memcpy(&info_magic, frame_info, 4); memcpy(&index_addr, frame_info + 4, 4);
        memcpy(&palette_addr, frame_info + 8, 4); memcpy(&gametic, frame_info + 12, 4);
    }
    frame_no = n;
    if (frame_count == frame_capacity) {
        frame_capacity = frame_capacity ? frame_capacity * 2 : 8192;
        frames = (frame_record_t *)realloc(frames, frame_capacity * sizeof(frame_record_t));
    }
    frames[frame_count].frame = n;
    frames[frame_count].gametic = (info_magic == FRAME_INFO_MAGIC) ? gametic : 0;
    frames[frame_count].instr = instruction_count - last_instr;
    frames[frame_count].loads = load_count - last_load;
    frames[frame_count].stores = store_count - last_store;
    frames[frame_count].branches = branch_count - last_branch;
    frames[frame_count].imiss = imiss_count - last_imiss;
    frames[frame_count].dmiss = dmiss_count - last_dmiss;
    frame_count++;
    last_instr = instruction_count; last_load = load_count; last_store = store_count; last_branch = branch_count;
    last_imiss = imiss_count; last_dmiss = dmiss_count;

    for (i = 0; i < dump_count; i++) {
        if (!dump_done[i] && dump_frames[i] == n) {
            char p[600];
            const uint8_t *index_frame = ram_ptr(index_addr, DE10_SOURCE_WIDTH * DE10_SOURCE_HEIGHT);
            const uint8_t *palette = ram_ptr(palette_addr, 768);
            if (info_magic != FRAME_INFO_MAGIC || !index_frame || !palette) {
                fprintf(stderr, "rv32sim: frame %u: frame info invalid, cannot dump index buffer\n", n); exit(4);
            }
            snprintf(p, sizeof p, "%s/frame_%u.idx", out_dir, n);
            write_file(p, index_frame, DE10_SOURCE_WIDTH * DE10_SOURCE_HEIGHT);
            snprintf(p, sizeof p, "%s/frame_%u.pal", out_dir, n);
            write_file(p, palette, 768);
            dump_done[i] = 1;
        }
    }
    for (i = 0; i < png_count; i++) {
        if (!pngs[i].done && pngs[i].frame == n) {
            static uint8_t rgb[DE10_SCREEN_WIDTH * DE10_SCREEN_HEIGHT * 3];
            const uint8_t *fb = ram_ptr((uint32_t)FB_BASE, DE10_SCREEN_WIDTH * DE10_SCREEN_HEIGHT * 2);
            int k;
            if (!fb) { fprintf(stderr, "rv32sim: fb_base outside RAM\n"); exit(4); }
            for (k = 0; k < DE10_SCREEN_WIDTH * DE10_SCREEN_HEIGHT; k++) {
                uint16_t x_pos = (uint16_t)(fb[2 * k] | (fb[2 * k + 1] << 8));
                de10_rgb565_to_rgb8(x_pos, &rgb[3 * k], &rgb[3 * k + 1], &rgb[3 * k + 2]);
            }
            if (!stbi_write_png(pngs[i].path, DE10_SCREEN_WIDTH, DE10_SCREEN_HEIGHT, 3, rgb, DE10_SCREEN_WIDTH * 3)) {
                fprintf(stderr, "rv32sim: cannot write %s\n", pngs[i].path); exit(1);
            }
            pngs[i].done = 1;
        }
    }
    if (!run_to_end && all_dumps_done()) { exit_requested = 1; exit_code = 0; }
    if (stop_frame && n >= stop_frame) { exit_requested = 1; exit_code = 0; }
}

static uint32_t mmio_read(uint32_t addr)
{
    uint32_t a = addr & ~3u;
    mmio_count++;
    if (a == REG_CTRL_SCRATCH) return scratch;
    if (a == REG_CTRL_RESET || a == REG_CTRL_BUSERR) return 0;
    if (a == REG_UART_TXFULL) return 0;
    if (a == REG_UART_RXEMPTY || a == REG_UART_TXEMPTY) return 1;
    if (a == REG_T0_HI) return (uint32_t)(latched_uptime >> 32);
    if (a == REG_T0_LO) return (uint32_t)latched_uptime;
    warn_csr_once(a, 0);
    return 0;
}

static void mmio_write(uint32_t addr, uint32_t v)
{
    uint32_t a = addr & ~3u;
    mmio_count++;
    if (a == REG_CTRL_SCRATCH) {
        scratch = v;
        if ((v & 0xFFFFFF00u) == EXIT_BASE) { exit_requested = 1; exit_code = (int)(v & 0xffu); }
        else if (v < EXIT_BASE) on_frame(v);
        return;
    }
    if (a == REG_UART_RXTX) { putchar((int)(v & 0xffu)); return; }
    if (a == REG_T0_LATCH) { if (v & 1u) latched_uptime = model_cycles(); return; }
    if (a == REG_CTRL_RESET) return;
    warn_csr_once(a, 1);
}

/* ---- memory access --------------------------------------------------------------------------- */
static void bad_access(uint32_t addr, const char *what)
{
    fprintf(stderr, "rv32sim: %s of unmapped address 0x%08" PRIx32 " at pc=0x%08" PRIx32 " (instr %" PRIu64 ")\n",
            what, addr, pc, instruction_count);
    exit(3);
}

static inline void note_misaligned(uint32_t addr, uint32_t size)
{
    if (addr & (size - 1u)) {
        if (misaligned_count++ == 0)
            fprintf(stderr, "rv32sim: warning: first misaligned access 0x%08" PRIx32 " (size %u) at pc=0x%08" PRIx32
                    " (VexRiscv without misaligned support would trap)\n", addr, size, pc);
    }
}

static inline uint32_t load_mem(uint32_t addr, uint32_t size, int is_signed)
{
    uint32_t off = addr - RAM_BASE;
    uint32_t v;
    load_count++;
    note_misaligned(addr, size);
    if (off < RAM_SIZE - 3u) {
        if (cache_access(&dcache, addr, 1)) dmiss_count++;
        if (size == 4) { memcpy(&v, ram + off, 4); return v; }
        if (size == 2) { uint16_t h; memcpy(&h, ram + off, 2); return is_signed ? (uint32_t)(int32_t)(int16_t)h : h; }
        { uint8_t b = ram[off]; return is_signed ? (uint32_t)(int32_t)(int8_t)b : b; }
    }
    if (addr >= MMIO_BASE) {
        v = mmio_read(addr);
        if (size == 4) return v;
        v >>= (addr & 3u) * 8u;
        if (size == 2) return is_signed ? (uint32_t)(int32_t)(int16_t)v : (v & 0xffffu);
        return is_signed ? (uint32_t)(int32_t)(int8_t)v : (v & 0xffu);
    }
    bad_access(addr, "load");
    return 0;
}

static inline void store_mem(uint32_t addr, uint32_t size, uint32_t v)
{
    uint32_t off = addr - RAM_BASE;
    store_count++;
    note_misaligned(addr, size);
    if (off < RAM_SIZE - 3u) {
        if (cache_access(&dcache, addr, store_alloc)) { dstore_miss_count++; if (store_alloc) dmiss_count++; }
        if (size == 4) memcpy(ram + off, &v, 4);
        else if (size == 2) { uint16_t h = (uint16_t)v; memcpy(ram + off, &h, 2); }
        else ram[off] = (uint8_t)v;
        return;
    }
    if (addr >= MMIO_BASE) { mmio_write(addr, v); return; }
    bad_access(addr, "store");
}

/* ---- CSR instructions ------------------------------------------------------------------------ */
static uint32_t csr_read(uint32_t csr)
{
    switch (csr) {
    case 0xC00: case 0xB00: return (uint32_t)model_cycles();
    case 0xC80: case 0xB80: return (uint32_t)(model_cycles() >> 32);
    case 0xC01: return (uint32_t)(model_cycles());
    case 0xC81: return (uint32_t)(model_cycles() >> 32);
    case 0xC02: case 0xB02: return (uint32_t)instruction_count;
    case 0xC82: case 0xB82: return (uint32_t)(instruction_count >> 32);
    case 0xF14: return 0;   /* mhartid */
    default: return 0;
    }
}

/* ---- main loop -------------------------------------------------------------------------------- */
static int64_t max_instr = -1;

static void run(void)
{
    uint32_t last_iline = 0xFFFFFFFFu;
    const uint32_t line_shift = icache.line_shift;
    for (;;) {
        uint32_t instruction, opcode, rd, f3, rs1, rs2, f7, next_pc, v, a, b;
        uint32_t off = pc - RAM_BASE;
        if (off >= RAM_SIZE || (pc & 3u)) {
            fprintf(stderr, "rv32sim: bad fetch at pc=0x%08" PRIx32 " (instr %" PRIu64 ")\n", pc, instruction_count);
            exit(3);
        }
        if ((pc >> line_shift) != last_iline) {
            last_iline = pc >> line_shift;
            if (cache_access(&icache, pc, 1)) imiss_count++;
        }
        memcpy(&instruction, ram + off, 4);
        instruction_count++;
        opcode = instruction & 0x7f;
        rd = (instruction >> 7) & 31; f3 = (instruction >> 12) & 7; rs1 = (instruction >> 15) & 31; rs2 = (instruction >> 20) & 31; f7 = instruction >> 25;
        next_pc = pc + 4;
        switch (opcode) {
        case 0x37: x[rd] = instruction & 0xfffff000u; break;                         /* LUI */
        case 0x17: x[rd] = pc + (instruction & 0xfffff000u); break;                  /* AUIPC */
        case 0x6f: {                                                          /* JAL */
            uint32_t imm = ((instruction >> 31) ? 0xfff00000u : 0) | (instruction & 0xff000u) | ((instruction >> 9) & 0x800u) | ((instruction >> 20) & 0x7feu);
            x[rd] = pc + 4; next_pc = pc + imm; jump_count++;
            break; }
        case 0x67: {                                                          /* JALR */
            uint32_t imm = (uint32_t)((int32_t)instruction >> 20);
            uint32_t t = (x[rs1] + imm) & ~1u;
            x[rd] = pc + 4; next_pc = t; jump_count++;
            break; }
        case 0x63: {                                                          /* BRANCH */
            uint32_t imm = ((instruction >> 31) ? 0xfffff000u : 0) | ((instruction << 4) & 0x800u) | ((instruction >> 20) & 0x7e0u) | ((instruction >> 7) & 0x1eu);
            int take;
            a = x[rs1]; b = x[rs2];
            switch (f3) {
            case 0: take = a == b; break;
            case 1: take = a != b; break;
            case 4: take = (int32_t)a < (int32_t)b; break;
            case 5: take = (int32_t)a >= (int32_t)b; break;
            case 6: take = a < b; break;
            case 7: take = a >= b; break;
            default: goto illegal;
            }
            branch_count++;
            if (take) { next_pc = pc + imm; taken_branch_count++; }
            break; }
        case 0x03: {                                                          /* LOAD */
            uint32_t addr = x[rs1] + (uint32_t)((int32_t)instruction >> 20);
            switch (f3) {
            case 0: v = load_mem(addr, 1, 1); break;
            case 1: v = load_mem(addr, 2, 1); break;
            case 2: v = load_mem(addr, 4, 0); break;
            case 4: v = load_mem(addr, 1, 0); break;
            case 5: v = load_mem(addr, 2, 0); break;
            default: goto illegal;
            }
            x[rd] = v;
            break; }
        case 0x23: {                                                          /* STORE */
            uint32_t imm = (uint32_t)((int32_t)(instruction & 0xfe000000u) >> 20) | ((instruction >> 7) & 0x1fu);
            uint32_t addr = x[rs1] + imm;
            switch (f3) {
            case 0: store_mem(addr, 1, x[rs2]); break;
            case 1: store_mem(addr, 2, x[rs2]); break;
            case 2: store_mem(addr, 4, x[rs2]); break;
            default: goto illegal;
            }
            break; }
        case 0x13: {                                                          /* OP-IMM */
            uint32_t imm = (uint32_t)((int32_t)instruction >> 20);
            a = x[rs1];
            switch (f3) {
            case 0: v = a + imm; break;
            case 2: v = (int32_t)a < (int32_t)imm; break;
            case 3: v = a < imm; break;
            case 4: v = a ^ imm; break;
            case 6: v = a | imm; break;
            case 7: v = a & imm; break;
            case 1: if (f7 != 0) goto illegal; v = a << (imm & 31); break;
            case 5: if (f7 == 0) v = a >> (imm & 31);
                    else if (f7 == 0x20) v = (uint32_t)((int32_t)a >> (imm & 31));
                    else goto illegal;
                    break;
            default: goto illegal;
            }
            x[rd] = v;
            break; }
        case 0x33: {                                                          /* OP */
            a = x[rs1]; b = x[rs2];
            if (f7 == 1) {                                                    /* M extension */
                switch (f3) {
                case 0: v = a * b; mul_count++; break;
                case 1: v = (uint32_t)(((int64_t)(int32_t)a * (int64_t)(int32_t)b) >> 32); mul_count++; break;
                case 2: v = (uint32_t)(((int64_t)(int32_t)a * (int64_t)b) >> 32); mul_count++; break;
                case 3: v = (uint32_t)(((uint64_t)a * (uint64_t)b) >> 32); mul_count++; break;
                case 4: div_count++;
                    if (b == 0) v = 0xffffffffu;
                    else if (a == 0x80000000u && b == 0xffffffffu) v = a;
                    else v = (uint32_t)((int32_t)a / (int32_t)b);
                    break;
                case 5: div_count++; v = b ? a / b : 0xffffffffu; break;
                case 6: div_count++;
                    if (b == 0) v = a;
                    else if (a == 0x80000000u && b == 0xffffffffu) v = 0;
                    else v = (uint32_t)((int32_t)a % (int32_t)b);
                    break;
                default: div_count++; v = b ? a % b : a; break;
                }
            } else if (f7 == 0 || f7 == 0x20) {
                switch (f3) {
                case 0: v = f7 ? a - b : a + b; break;
                case 1: if (f7) goto illegal; v = a << (b & 31); break;
                case 2: if (f7) goto illegal; v = (int32_t)a < (int32_t)b; break;
                case 3: if (f7) goto illegal; v = a < b; break;
                case 4: if (f7) goto illegal; v = a ^ b; break;
                case 5: v = f7 ? (uint32_t)((int32_t)a >> (b & 31)) : a >> (b & 31); break;
                case 6: if (f7) goto illegal; v = a | b; break;
                default: if (f7) goto illegal; v = a & b; break;
                }
            } else goto illegal;
            x[rd] = v;
            break; }
        case 0x0f: break;                                                     /* FENCE / FENCE.I */
        case 0x73: {                                                          /* SYSTEM / Zicsr */
            uint32_t csr = instruction >> 20;
            if (f3 == 0) goto illegal;                                        /* ecall / ebreak / mret: unsupported */
            {
                uint32_t src = (f3 & 4) ? rs1 : x[rs1];
                uint32_t old = csr_read(csr);
                (void)src;                                                    /* CSR writes are ignored */
                x[rd] = old;
            }
            break; }
        default:
        illegal:
            fprintf(stderr, "rv32sim: illegal/unsupported instruction 0x%08" PRIx32 " at pc=0x%08" PRIx32 " (instr %" PRIu64 ")\n",
                    instruction, pc, instruction_count);
            exit(3);
        }
        x[0] = 0;
        pc = next_pc;
        if (exit_requested) return;
        if (max_instr >= 0 && (int64_t)instruction_count >= max_instr) { exit_code = 5; fprintf(stderr, "rv32sim: --max-instr reached\n"); return; }
    }
}

/* ---- command line ----------------------------------------------------------------------------- */
static void usage(void)
{
    fprintf(stderr,
        "usage: rv32sim [options] image.bin\n"
        "  --cpi X              base CPI (default 1.3)\n"
        "  --penalty N          cache miss penalty in cycles (default 20)\n"
        "  --icache-bytes N     default 4096     --dcache-bytes N  default 4096    --line N  default 32\n"
        "  --store-alloc        D$ allocates on store miss (default: write-through, no write-allocate)\n"
        "  --clk-hz N           system clock for the cycle->time conversion in the report (default 50000000)\n"
        "  --dump-index N[,M..] write frame_N.idx (64000 B) and frame_N.pal (768 B) into --out-dir\n"
        "  --png N:PATH         write the 640x480 RGB565 framebuffer of frame N as PNG (repeatable)\n"
        "  --out-dir DIR        (default .)\n"
        "  --run-to-end         do not stop when all dumps/pngs are written\n"
        "  --stop-frame N       stop (exit 0) after frame N\n"
        "  --max-instr N        stop after N instructions (exit 5)\n"
        "  --fill HEX           fill RAM with this byte before loading (default 0)\n"
        "  --frame-csv FILE     per-frame counters\n"
        "  --stats FILE         summary as key=value lines\n"
        "  --quiet              no summary on stderr\n"
        "exit status: firmware exit code (0 = OK), 3 = simulator fault, 4 = dump error, 5 = --max-instr\n");
}

int main(int argc, char **argv)
{
    const char *image = NULL, *csv_path = NULL, *stats_path = NULL;
    uint32_t icb = 4096, dcb = 4096, line = 32;
    int fill = 0, i;
    FILE *f;
    long sz;
    clock_t t0;
    double secs;

    for (i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--cpi") && i + 1 < argc) { cpi_base = atof(argv[++i]); cpi_milli = (uint32_t)(cpi_base * 1000.0 + 0.5); }
        else if (!strcmp(a, "--penalty") && i + 1 < argc) miss_penalty = (uint32_t)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(a, "--icache-bytes") && i + 1 < argc) icb = (uint32_t)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(a, "--dcache-bytes") && i + 1 < argc) dcb = (uint32_t)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(a, "--line") && i + 1 < argc) line = (uint32_t)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(a, "--store-alloc")) store_alloc = 1;
        else if (!strcmp(a, "--clk-hz") && i + 1 < argc) sys_clk_hz = (uint32_t)strtoul(argv[++i], NULL, 0);
        else if (!strcmp(a, "--dump-index") && i + 1 < argc) {
            char *s = strdup(argv[++i]), *tok = strtok(s, ",");
            while (tok && dump_count < 256) { dump_frames[dump_count++] = (uint32_t)strtoul(tok, NULL, 10); tok = strtok(NULL, ","); }
            free(s);
        } else if (!strcmp(a, "--png") && i + 1 < argc) {
            const char *spec = argv[++i], *colon = strchr(spec, ':');
            if (!colon || png_count >= 64) { usage(); return 1; }
            pngs[png_count].frame = (uint32_t)strtoul(spec, NULL, 10);
            snprintf(pngs[png_count].path, sizeof pngs[png_count].path, "%s", colon + 1);
            png_count++;
        } else if (!strcmp(a, "--out-dir") && i + 1 < argc) out_dir = argv[++i];
        else if (!strcmp(a, "--run-to-end")) run_to_end = 1;
        else if (!strcmp(a, "--stop-frame") && i + 1 < argc) stop_frame = (uint32_t)strtoul(argv[++i], NULL, 10);
        else if (!strcmp(a, "--max-instr") && i + 1 < argc) max_instr = (int64_t)strtoull(argv[++i], NULL, 0);
        else if (!strcmp(a, "--fill") && i + 1 < argc) fill = (int)strtoul(argv[++i], NULL, 16);
        else if (!strcmp(a, "--frame-csv") && i + 1 < argc) csv_path = argv[++i];
        else if (!strcmp(a, "--stats") && i + 1 < argc) stats_path = argv[++i];
        else if (!strcmp(a, "--quiet")) quiet = 1;
        else if (a[0] == '-') { usage(); return 1; }
        else image = a;
    }
    if (!image) { usage(); return 1; }

    ram = (uint8_t *)malloc(RAM_SIZE);
    if (!ram) { fprintf(stderr, "rv32sim: out of memory\n"); return 1; }
    memset(ram, fill, RAM_SIZE);
    f = fopen(image, "rb");
    if (!f) { fprintf(stderr, "rv32sim: cannot open %s\n", image); return 1; }
    fseek(f, 0, SEEK_END); sz = ftell(f); fseek(f, 0, SEEK_SET);
    if (sz < 0 || (uint64_t)sz > RAM_SIZE || fread(ram, 1, (size_t)sz, f) != (size_t)sz) {
        fprintf(stderr, "rv32sim: bad image %s\n", image); return 1;
    }
    fclose(f);

    cache_init(&icache, icb, line);
    cache_init(&dcache, dcb, line);
    pc = (uint32_t)FW_BASE;

    t0 = clock();
    run();
    secs = (double)(clock() - t0) / CLOCKS_PER_SEC;
    fflush(stdout);

    {
        uint64_t cyc = model_cycles();
        double sim_sec = (double)cyc / sys_clk_hz;
        FILE *so[2]; int k;
        so[0] = quiet ? NULL : stderr;
        so[1] = stats_path ? fopen(stats_path, "w") : NULL;
        for (k = 0; k < 2; k++) {
            FILE *o = so[k];
            if (!o) continue;
            fprintf(o, "exit_code=%d\n", exit_code);
            fprintf(o, "frames=%zu\n", frame_count);
            fprintf(o, "instructions=%" PRIu64 "\n", instruction_count);
            fprintf(o, "loads=%" PRIu64 "\nstores=%" PRIu64 "\nbranches=%" PRIu64 "\nbranches_taken=%" PRIu64 "\n", load_count, store_count, branch_count, taken_branch_count);
            fprintf(o, "jumps=%" PRIu64 "\nmul=%" PRIu64 "\ndiv=%" PRIu64 "\nmmio_accesses=%" PRIu64 "\nmisaligned=%" PRIu64 "\n", jump_count, mul_count, div_count, mmio_count, misaligned_count);
            fprintf(o, "icache_bytes=%u\ndcache_bytes=%u\nline_bytes=%u\nstore_alloc=%d\n", icb, dcb, line, store_alloc);
            fprintf(o, "icache_miss=%" PRIu64 "\ndcache_load_miss=%" PRIu64 "\ndcache_store_miss=%" PRIu64 "\n", imiss_count, dmiss_count, dstore_miss_count);
            fprintf(o, "cpi_base=%.3f\nmiss_penalty=%u\nmodel_cycles=%" PRIu64 "\nmodel_seconds_at_clk=%.4f\nclk_hz=%u\n", cpi_base, miss_penalty, cyc, sim_sec, sys_clk_hz);
            fprintf(o, "host_seconds=%.3f\nhost_mips=%.1f\n", secs, secs > 0 ? (double)instruction_count / secs / 1e6 : 0.0);
            if (o == so[1]) fclose(o);
        }
    }
    if (csv_path) {
        FILE *c = fopen(csv_path, "w");
        size_t k;
        if (!c) { fprintf(stderr, "rv32sim: cannot write %s\n", csv_path); return 1; }
        fprintf(c, "frame,gametic,instr,loads,stores,branches,imiss,dmiss\n");
        for (k = 0; k < frame_count; k++)
            fprintf(c, "%u,%u,%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 ",%" PRIu64 "\n",
                    frames[k].frame, frames[k].gametic, frames[k].instr, frames[k].loads, frames[k].stores,
                    frames[k].branches, frames[k].imiss, frames[k].dmiss);
        fclose(c);
    }
    return exit_code;
}
