SECTIONS {
 . = 0x1000;
 .text : { *(.text*) *(.rdata*) *(.xdata*) }
 .pdata ALIGN(0x1000) : { *(.pdata*) }
 .reloc ALIGN(0x1000) : { *(.reloc*) }
 /DISCARD/ : { *(.data*) *(.bss*) *(.eh_frame*) *(.comment*) *(.drectve*) }
}
