@ Readback on the tested 4 Mbit variants. YC2P offsets shown here.
@ with r0=flash offset, r1=source, r2=count, r3=SDK command descriptor.
@ Entry 0 at WRAM + 0xaaac takes (flash offset, destination, count).
@ Erase calls were redirected to the range veneer. Their old code at
@ +0xad70..0xaf03 holds the write wrapper and a private 256-byte buffer.
@ No SDK status-register handlers at +0xaf04 or above are touched.
.syntax unified
.cpu arm7tdmi
.arm
read_entry:
.space 8
write_entry:
.org 0x234
verify:
    push {r3-r9,lr}
    mov r4,r1
    mov r5,r0
    mov r6,r2
    mov r7,r3
    adr r8,buffer
loop:
    cmp r6,#0
    beq done
    cmp r6,#256
    movhi r9,#256
    movls r9,r6
    mov r0,r5
    mov r1,r8
    mov r2,r9
    bl read_entry
    mov r0,#0
compare:
    ldrb r1,[r4],#1
    ldrb r2,[r8,r0]
    cmp r1,r2
    bne mismatch
    add r0,r0,#1
    cmp r0,r9
    blo compare
    add r5,r5,r9
    sub r6,r6,r9
    b loop
mismatch:
    mov r0,#1
    str r0,[r7]
done:
    pop {r3-r9,lr}
    bx lr
.org 0x2c4
checked_write:
    push {r4-r8,lr}
    mov r4,r0
    mov r5,r1
    mov r6,r2
    mov r7,r3
    mov r8,#3
retry:
    mov r0,#0
    str r0,[r7]
    mov r0,r4
    mov r1,r5
    mov r2,r6
    bl write_entry
    mov r0,r4
    mov r1,r5
    mov r2,r6
    mov r3,r7
    bl verify
    ldr r0,[r7]
    cmp r0,#0
    subsne r8,r8,#1
    bne retry
    pop {r4-r8,lr}
    bx lr
.org 0x320
buffer:
