ENTRY(_start)
SECTIONS {
  . = 0x09000000;
  .text : { *(.text.start) *(.text*) *(.rodata*) }
  .data : { *(.data*) }
  .bss : { __bss_start = .; *(.bss*) *(COMMON) . = ALIGN(4); __bss_end = .; }
  . = ALIGN(8);
  __heap_start = .;
  . = 0x0A000000;
  __stack_top = .;
}
