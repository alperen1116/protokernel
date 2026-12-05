/* User programs: static ELF64, loaded at USER_BASE + 1 MB */
ENTRY(_start)
SECTIONS
{
    . = 0x8000100000 + SIZEOF_HEADERS;
    .text   : { *(.text.start) *(.text .text.*) }
    .rodata : { *(.rodata .rodata.*) }
    .data   : { *(.data .data.*) }
    .bss    : { *(.bss .bss.*) *(COMMON) }
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
