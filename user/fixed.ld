OUTPUT_ARCH(riscv)
ENTRY(start)
PHDRS {
  code PT_LOAD FLAGS(5);
  data PT_LOAD FLAGS(6);
}
SECTIONS {
  . = 0x10000;
  .text : { *(.text .text.*) } :code
  .rodata : { *(.srodata* .rodata*) } :code
  . = ALIGN(4096);
  .data : { *(.got .got.* .sdata* .data*) } :data
  .bss : { *(.sbss* .bss* COMMON) } :data
  PROVIDE(end = .);
}
