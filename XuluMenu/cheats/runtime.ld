ENTRY(ar_entry)
SECTIONS {
 . = DEFINED(twl_engine) ? 0x02fd6000 : 0x023fb000;
 .text : { *(.entry) *(.text*) *(.rodata*) }
 . = ALIGN(4);
 ASSERT(. <= ar_entry + 0x800, "AR runtime exceeds reserved space")
 /DISCARD/ : { *(.ARM.exidx*) *(.comment*) }
}
