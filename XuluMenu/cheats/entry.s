.syntax unified
.cpu arm7tdmi
.arm
.section .entry,"ax"
.global ar_entry
ar_entry:
    stmdb sp!, {r0-r3,r12,lr}
    mrs r0,cpsr
    mov r1,sp
    ldr sp,=ar_entry+0xff0
    stmdb sp!,{r0,r1}
    ldr r0,=0x04000210
    ldr r1,[r0]
    ldr r2,[r0,#4]
    and r1,r1,r2
    tst r1,#1
    beq 1f
    ldr r0,=ar_entry+0x800
    ldr r1,=ar_tick
    mov lr,pc
    bx r1
1:
    ldmia sp!,{r0,r1}
    mov sp,r1
    msr cpsr_f,r0
    ldmia sp!,{r0-r3,r12,lr}
    ldr pc,[pc,#(0x800 - (. - ar_entry) - 8)]
.ltorg
.ifdef TWL_ENGINE
@ Runs from bank D only during the first SDK5 arena setup. The ARM7
@ heap clear precedes this call. Do not replace the IRQ until the copy
@ and checksum match and the original handler is still installed.
.org 0x100
    b publish
    .word 0x06038100
publish:
    stmdb sp!, {r0-r7,lr}
    ldr r0,=0x02ffc000
    cmp r2,r0
    cmpeq r3,#1
    bne resume
    ldr r0,=0x0380fffc
    ldr r1,[r0]
    ldr r0,=0x06038800
    ldr r0,[r0]
    cmp r0,r1
    bne resume
    ldr r0,=0x06038000
    ldr r1,=ar_entry
    ldr r2,=0xc0c
    ldr r4,=0x811c9dc5
    ldr r5,=0x01000193
copy:
    ldr r3,[r0],#4
    str r3,[r1],#4
    subs r2,r2,#4
    bne copy
    ldr r1,=ar_entry
    ldr r2,=0xc0c
verify:
    ldr r3,[r1],#4
    eor r4,r4,r3
    mul r4,r5,r4
    subs r2,r2,#4
    bne verify
    ldr r3,[r0]
    cmp r3,r4
    bne resume
    ldr r0,=0x0380fffc
    ldr r1,=ar_entry
    ldr r2,[r1,#0x800]
    ldr r3,[r0]
    cmp r2,r3
    streq r1,[r0]
resume:
    ldmia sp!, {r0-r7,lr}
    bx r7
.ltorg
.endif
