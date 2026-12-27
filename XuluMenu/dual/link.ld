ENTRY(dual_start)
SECTIONS {
 . = 0x023fa000;
 .init : { *(.entry) }
 ASSERT(. <= 0x023fa200, "entry too big")
 .text 0x02004a00 : AT(0x023fa200) { *(.text*) *(.rodata*) }
 ASSERT(. <= 0x02004d40, "runtime too big")
 /DISCARD/ : { *(.ARM.exidx*) *(.comment*) }
}
