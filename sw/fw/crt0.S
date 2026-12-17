/* crt0.S - rv32im bare-metal start.  Entry at FW_BASE.
 * Layout: +0x00 jump, +0x10..0x1f frame info block (see de10_fw.h), +0x20 code. */
    .section .text.init, "ax"
    .globl _start
_start:
    j 1f
    .balign 16
    .globl fw_frame_info
fw_frame_info:
    .space 16
1:
    .option push
    .option norelax
    la gp, __global_pointer$
    .option pop
    la sp, _stack_top
    /* clear .bss */
    la t0, _bss_start
    la t1, _bss_end
2:  bgeu t0, t1, 3f
    sw zero, 0(t0)
    addi t0, t0, 4
    j 2b
3:
    call fw_run_init_array
    li a0, 0
    li a1, 0
    call main
    call exit
4:  j 4b
