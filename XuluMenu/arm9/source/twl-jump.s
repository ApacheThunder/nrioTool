    .arm
    .text
    .balign 4
    .global xulu_twl_enter_passme
    .type xulu_twl_enter_passme, %function
xulu_twl_enter_passme:
    // The ARM7 loader updates the passme address from the other CPU.
    // Keep the polling instruction and address fetch uncached.
    mov r0, #0
    mcr p15, 0, r0, c7, c10, 4
    mrc p15, 0, r1, c1, c0, 0
    bic r1, r1, #5
    bic r1, r1, #0x1000
    mcr p15, 0, r1, c1, c0, 0
    mcr p15, 0, r0, c7, c5, 0
    mcr p15, 0, r0, c7, c6, 0
    ldr r0, =0x02fffe04
    bx r0
    .ltorg
    .size xulu_twl_enter_passme, . - xulu_twl_enter_passme
