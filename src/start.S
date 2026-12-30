    .syntax unified
    .arm
    .fpu neon
    .text
    .global ctrSwitch
ctrSwitch:                      @ from, to
    push {r3-r11, lr}
    vpush {d8-d15}
    str sp, [r0]
    mov sp, r1
    vpop {d8-d15}
    pop {r3-r11, lr}
    bx lr

    .global ctrBegin
ctrBegin:                       @ r4 entry, r5 arg, r6 stack: sp is our own, and the calls run there
    bic sp, r6, #7
    mov r1, #0x03C00000
    vmsr fpscr, r1
    mov r0, r5
    mov r1, #0
    adr lr, 1f
    bx r4
1:  push {r12, lr}              @ a thread that returns: gone
    mov r12, #9
    bl ctrSvcEntry

    .global ctrSvcEntry
ctrSvcEntry:                    @ from a site's stub: r12 the number, lr the way back to it
    push {r4, r5}
    movw r4, #:lower16:ctrStack
    movt r4, #:upper16:ctrStack
    ldr r4, [r4]
    mov r5, sp
    sub sp, r4, #48
    stm sp, {r0-r3}
    ldm r5, {r0, r1}
    add r2, sp, #16
    stm r2, {r0, r1, r6, r7, r12, lr}
    add r0, r5, #16             @ (the program's own stack pointer)
    str r0, [sp, #40]
    mrs r1, cpsr
    vmrs r2, fpscr
    push {r1, r2}
    vpush {d0-d7}
    mov r0, r12
    add r1, sp, #72
    bl ctrSvc
    vpop {d0-d7}
    pop {r1, r2}
    msr cpsr_f, r1
    vmsr fpscr, r2
    mov r12, r5
    ldr lr, [sp, #36]
    ldm sp, {r0-r7}
    mov sp, r12
    add sp, sp, #8
    bx lr
#ifdef __linux__
    .section .note.GNU-stack,"",%progbits
#endif
