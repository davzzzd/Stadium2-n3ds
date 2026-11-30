/* Cooperative stack switch for the ARM AAPCS hard-float ABI.
 * Frame: FPSCR+padding, d8-d15, padding, r4-r11 and return PC = 112 bytes. */
.syntax unified
.arch armv6k
.fpu vfp
.arm
.text
.align 2
.global ps2_fiber_swap
.type ps2_fiber_swap,%function
ps2_fiber_swap:
    push {r4-r11,lr}
    sub sp,sp,#4
    vpush {d8-d15}
    vmrs r2,fpscr
    push {r2,r3}
    str sp,[r0]
    ldr sp,[r1]
    pop {r2,r3}
    vmsr fpscr,r2
    vpop {d8-d15}
    add sp,sp,#4
    pop {r4-r11,pc}
.size ps2_fiber_swap,.-ps2_fiber_swap
.section .note.GNU-stack,"",%progbits
