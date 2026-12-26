ENTRY(ar_entry)
SECTIONS {
 . = 0x023fb000;
 .text : { *(.entry) *(.text*) *(.rodata*) }
 . = ALIGN(4);
 ASSERT(. <= 0x023fb800, "AR runtime exceeds reserved space")
 /DISCARD/ : { *(.ARM.exidx*) *(.comment*) }
}
