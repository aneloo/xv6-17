OUTPUT_ARCH(riscv)
ENTRY(start)
PHDRS {
  code PT_LOAD FLAGS(5);
  data PT_LOAD FLAGS(6);
  dyn PT_DYNAMIC FLAGS(6);
}
SECTIONS {
  . = DEFINED(LINK_BASE) ? LINK_BASE : 0;
  .text : { *(.text .text.*) } :code
  .rodata : { *(.srodata* .rodata*) } :code
  .dynsym : { *(.dynsym) } :code
  .dynstr : { *(.dynstr) } :code
  .hash : { *(.hash) } :code
  .gnu.hash : { *(.gnu.hash) } :code
  .rela.dyn : { *(.rela.dyn .rela.data* .rela.got*) } :code
  . = ALIGN(4096);
  .dynamic : { *(.dynamic) } :data :dyn
  .data : { *(.got .got.* .sdata* .data*) } :data
  .bss : { *(.sbss* .bss* COMMON) } :data
  PROVIDE(end = .);
}
