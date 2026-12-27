.syntax unified
.cpu arm946e-s
.arm
.section .entry,"ax"
.global dual_start
dual_start:
    stmdb sp!, {r0-r12,lr}
    bl relocate
    ldr r7,=0x023faf00
    ldmia r7,{r5,r6,r8}
    ldr r0,=0x02004940
    str r6,[r0]
    str r8,[r0,#4]
    nop
    nop
    ldr r0,[r5]
    ldr r1,=0x0a0ab4f0
    cmp r0,r1
    ldreq r0,[r5,#4]
    ldreq r1,=0x1c160600
    cmpeq r0,r1
    bne fail
    ldr r0,=0x47184b00
    str r0,[r5]
    ldr r0,=issue
    str r0,[r5,#4]
    mcr p15,0,r5,c7,c10,1
    mov r0,#0
    mcr p15,0,r0,c7,c10,4
    mcr p15,0,r0,c7,c5,0
    nop
    ldmia sp!, {r0-r12,lr}
    ldr pc, [pc,#-4]
target:
    .word 0x0208ecdc
.global target
fail:
    mvn r0,#0
    str r0,[r7,#4]
    b fail
@ The SDK clears the staging area after its first read. Reuse the completed
@ startup routines for state and the sector command handler instead.
relocate:
    ldr r0,=0x02004940
    mov r1,#0
    mov r2,#8
1:  str r1,[r0],#4
    subs r2,r2,#1
    bne 1b
    ldr r0,=0x02004a00
    ldr r1,=0x023fa200
    mov r2,#26
2:  ldmia r1!,{r3-r10}
    stmia r0,{r3-r10}
    mcr p15,0,r0,c7,c10,1
    add r0,r0,#32
    subs r2,r2,#1
    bne 2b
    bx lr
