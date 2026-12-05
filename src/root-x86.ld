OUTPUT_FORMAT(pei-i386)
SECTIONS {
 . = __image_base__ + 0x1000;
 .text : { *(.text*) }
 .rdata ALIGN(__section_alignment__) : { *(.rdata*) }
 .data ALIGN(__section_alignment__) : { *(.data*) }
 .bss ALIGN(__section_alignment__) : { *(.bss*) *(COMMON) }
 .idata ALIGN(__section_alignment__) : {
 KEEP (SORT(*)(.idata$2)) KEEP (SORT(*)(.idata$3))
 LONG(0); LONG(0); LONG(0); LONG(0); LONG(0);
 KEEP (SORT(*)(.idata$4)) __IAT_start__ = .;
 SORT(*)(.idata$5) __IAT_end__ = .;
 KEEP (SORT(*)(.idata$6)) KEEP (SORT(*)(.idata$7))
 }
 .rsrc ALIGN(__section_alignment__) : { *(.rsrc*) }
 .reloc ALIGN(__section_alignment__) : { *(.reloc*) }
 /DISCARD/ : { *(.eh_frame*) *(.comment*) *(.drectve*) *(.note*) }
}
