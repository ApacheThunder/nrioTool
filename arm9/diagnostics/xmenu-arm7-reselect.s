@ uDisk 1.45 ARM7 map reselect stub. The injection point replaces the BL
@ at ARM7 image offset 0x0af8. This routine lives at offset 0x5460.
@ It preserves the original mode call, then reselects the already verified
@ physical map at 0x200000 before the stock B7 header read.
.syntax unified
.cpu arm7tdmi
.arm
.text
.equ cave, 0x5460
.equ command, 0x032c
probe:
.macro call_command
    .word 0xeb000000 | (((command - cave - (. - probe) - 8) >> 2) & 0x00ffffff)
.endm
.macro select_word word
    mov r0, #0xc1
    ldr r1, =\word
    mov r2, #0
    call_command
.endm
    push {r4, lr}
    call_command
    select_word 0x07000000
    select_word 0x08200000
    select_word 0x09000000
    pop {r4, pc}
    .ltorg
