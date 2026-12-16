/* Symbols FW_BASE, HEAP_BASE, HEAP_END are supplied by the Makefile (--defsym) from sw/include/memmap.h. */
ENTRY(_start)
MEMORY
{
    RAM (rwx) : ORIGIN = FW_BASE, LENGTH = HEAP_BASE - FW_BASE
}
STACK_SIZE = 0x40000;
SECTIONS
{
    .text : {
        KEEP(*(.text.init))
        *(.text .text.*)
        *(.rodata .rodata.*)
        *(.srodata .srodata.*)
        . = ALIGN(4);
    } > RAM
    .init_array : {
        . = ALIGN(4);
        __init_array_start = .;
        KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*) .init_array))
        __init_array_end = .;
    } > RAM
    .data : {
        . = ALIGN(4);
        *(.data .data.*)
        __global_pointer$ = . + 0x800;
        *(.sdata .sdata.*)
        . = ALIGN(4);
    } > RAM
    _fw_image_end = .;
    .bss (NOLOAD) : {
        . = ALIGN(4);
        _bss_start = .;
        *(.sbss .sbss.*)
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(16);
        _bss_end = .;
    } > RAM
    _stack_top = ORIGIN(RAM) + LENGTH(RAM);
    ASSERT(_bss_end + STACK_SIZE <= _stack_top, "firmware + bss + stack exceed the fw region")
    _heap_start = HEAP_BASE;
    _heap_limit = HEAP_END;
    /DISCARD/ : { *(.comment) *(.riscv.attributes) *(.eh_frame*) }
}
