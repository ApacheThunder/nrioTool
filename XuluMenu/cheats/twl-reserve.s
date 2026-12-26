@ After SDK5 clears its heap, reserve the save worker and AR page.
@ Leave the original IRQ handler alone unless bank D still contains
@ the staged installer. The game prologue saves r3-r7 and lr.
.syntax unified
.cpu arm7tdmi
.arm
    push {r3-r7,lr}
    add ip,pc,#1
    bx ip
.thumb
    ldr r7,return_pc
    cmp r0,#1
    bne done
    ldr r4,=0x02fd3d00
    cmp r1,r4
halt:
    bhi halt
    movs r5,#0
    str r5,[r4]
    ldr r1,=0x02fd7000
    ldr r4,=0x04000240
    ldrb r4,[r4]
    lsls r4,#30
    bpl done
    ldr r4,=0x06038100
    ldr r5,[r4,#4]
    cmp r5,r4
    bne done
    bx r4
done:
    bx r7
.balign 4
.org 0x34
return_pc: .word 0x037fde8c
.ltorg
