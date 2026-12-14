    .arm
    .text
    .balign 4
    .global startDsFromTwl_ARM9, startTwl_ARM9, startTwl_ARM9_end
startDsFromTwl_ARM9:
    // Drain the menu's outgoing IPC and give ARM7 its legacy shared WRAM
    // before it copies DS executables that may load into that region.
    ldr     r2, =0x04000180
    mov     r0, #0
    strh    r0, [r2]
    ldr     r1, =0x8008
    strh    r1, [r2, #4]
    strh    r0, [r2, #4]
    ldr     r2, =0x04000247
    mov     r1, #3
    strb    r1, [r2]

startTwl_ARM9:
    // The menu flushed its staged images. Use uncached boot RAM while
    // ARM7 replaces the binaries, without installing the NTR MPU layout.
    mov     r0, #0
    mcr     p15, 0, r0, c7, c10, 4
    mrc     p15, 0, r1, c1, c0, 0
    bic     r1, r1, #5
    bic     r1, r1, #0x1000
    mcr     p15, 0, r1, c1, c0, 0
    mcr     p15, 0, r0, c7, c5, 0
    mcr     p15, 0, r0, c7, c6, 0

    ldr     r2, =0x04000000
    str     r0, [r2, #0x208]
    str     r0, [r2, #0x210]
    mvn     r1, #0
    str     r1, [r2, #0x214]
    ldr     r1, =0xe880
    add     r12, r2, #0x200
    strh    r1, [r12, #4]

    ldr     r3, =0x02fffdfb
    strb    r0, [r3]
1:
    ldrb    r0, [r3]
    cmp     r0, #1
    beq     2f
    cmp     r0, #0x25
    beq     4f
    cmp     r0, #0x11
    blo     1b
    cmp     r0, #0x13
    bhi     1b

    mov     r1, #0x10000
    str     r1, [r2]
    add     r12, r2, #0x1000
    str     r1, [r12]
    ldr     r2, =0x05000000
    cmp     r0, #0x11
    moveq   r1, #31
    ldrne   r1, =0x7c1f
    cmp     r0, #0x12
    ldreq   r1, =0x03ff
    strh    r1, [r2]
    add     r12, r2, #0x400
    strh    r1, [r12]
3:
    b       3b

2:
    add     r0, r3, #0x29 @ ARM9 entry at header + 0x24
    ldr     r0, [r0]
    bx      r0

4:
    // This request is issued only when the stub is already executing
    // inside the first 4 MiB. Locked SCFG keeps the existing RAM map.
    ldr     r12, =0x04004008
    ldr     r1, [r12]
    tst     r1, #0x80000000
    bicne   r1, r1, #0xc000
    strne   r1, [r12]
    ldr     r3, =0x023ffdfb
    mov     r0, #0
    strb    r0, [r3]
    b       1b
    .ltorg
startTwl_ARM9_end:
