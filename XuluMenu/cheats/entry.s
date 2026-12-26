.syntax unified
.cpu arm7tdmi
.arm
.section .entry,"ax"
.global ar_entry
ar_entry:
    stmdb sp!, {r0-r3,r12,lr}
    mrs r0,cpsr
    mov r1,sp
    ldr sp,=0x023fbff0
    stmdb sp!,{r0,r1}
    ldr r0,=0x04000210
    ldr r1,[r0]
    ldr r2,[r0,#4]
    and r1,r1,r2
    tst r1,#1
    beq 1f
    ldr r0,=0x023fb800
    ldr r1,=ar_tick
    mov lr,pc
    bx r1
1:
    ldmia sp!,{r0,r1}
    mov sp,r1
    msr cpsr_f,r0
    ldmia sp!,{r0-r3,r12,lr}
    ldr pc,[pc,#(0x800 - (. - ar_entry) - 8)]
