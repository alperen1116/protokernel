/* Kernel image: flat binary linked at 0x10800 (right after the 2 KB stage 2).
 * .bss lives at a fixed address (1 MB) and is not part of the file; the
 * initrd archive is appended right after the file, at __image_end. */
OUTPUT_FORMAT(binary)
ENTRY(_start)

SECTIONS
{
    . = 0x10800;

    .text   : { *(.text.entry) *(.text .text.*) }
    .rodata : { *(.rodata .rodata.*) }
    .data   : { *(.data .data.*) . = ALIGN(16); __image_end = .; }

    .bss 0x100000 (NOLOAD) : {
        __bss_start = .;
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(16);
        __bss_end = .;
    }

    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
