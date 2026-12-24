/* Code in flash; variables between the translation table and the mode stacks. */
ENTRY(_start)
SECTIONS
{
    . = 0;
    .text : { *(.vectors) *(.text*) *(.rodata*) . = ALIGN(4); __data_from = .; }
    . = 0x0C7A0000;
    __data_start = .;
    .data : AT(__data_from) { *(.data*) . = ALIGN(4); }
    __data_end = .;
    ASSERT(__data_from + SIZEOF(.data) <= 0x80000, "too big for the flash")
    __bss_start = .;
    .bss (NOLOAD) : { *(.bss*) *(COMMON) . = ALIGN(4); }
    __bss_end = .;
    ASSERT(. <= 0x0C7AB800, "variables run into the stacks")
    /DISCARD/ : { *(.ARM.*) *(.comment) *(.note*) }
}
