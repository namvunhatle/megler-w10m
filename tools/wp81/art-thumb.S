@ ART's functions in ARM state, once more in Thumb-2, for Windows Phone 8.1, which runs Thumb code only (a thread interrupted
@ in ARM state comes back in Thumb state). art-thumb.py puts each where the ARM one lies. The code is Android 9's own
@ (art/runtime/arch/arm/quick_entrypoints_arm.S and memcmp16_arm.S, Apache License 2.0), but for what Thumb-2 has not:
@ sp in a list of registers to load, and an operand shifted by a register.
    .syntax unified
    .thumb

    .section long_jump, "ax"        @ r0: gprs_, r1: fprs_
    vldm    r1, {s0-s31}
    ldr     r2, [r0, #60]
    ldr     lr, [r0, #56]
    adds    r0, r0, #12
    ldm.w   r0, {r3-r12}
    ldr     sp, [r0, #40]
    ldr     r0, [r0, #-12]
    movs    r1, #0
    bx      r2

    .section shl, "ax"              @ r0, r1: the number, r2: the shift
    and     r2, r2, #63
    lsls    r1, r2
    rsb     r3, r2, #32
    lsr     ip, r0, r3
    orr     r1, r1, ip
    subs    ip, r2, #32
    it      pl
    lslpl   r1, r0, ip
    lsls    r0, r2
    bx      lr

    .section shr, "ax"
    and     r2, r2, #63
    lsrs    r0, r2
    rsb     r3, r2, #32
    lsl     ip, r1, r3
    orr     r0, r0, ip
    subs    ip, r2, #32
    it      pl
    asrpl   r0, r1, ip
    asrs    r1, r2
    bx      lr

    .section ushr, "ax"
    and     r2, r2, #63
    lsrs    r0, r2
    rsb     r3, r2, #32
    lsl     ip, r1, r3
    orr     r0, r0, ip
    subs    ip, r2, #32
    it      pl
    lsrpl   r0, r1, ip
    lsrs    r1, r2
    bx      lr

    .section memcmp16, "ax"         @ r0, r1: the two, r2: how many; the first difference, or 0
    cmp     r0, r1
    beq     3f
    mov     r3, r0
    subs    r2, #2
    blo     2f
1:  ldr     r0, [r3], #4            @ (Unaligned reads are the processor's own on ARMv7.)
    ldr     ip, [r1], #4
    cmp     r0, ip
    bne     4f
    subs    r2, #2
    bhs     1b
2:  adds    r2, #2                  @ 0 or 1 left
    beq     3f
    ldrh    r0, [r3]
    ldrh    ip, [r1]
    subs    r0, r0, ip
    bx      lr
3:  movs    r0, #0
    bx      lr
4:  ldrh    r0, [r3, #-4]
    ldrh    ip, [r1, #-4]
    subs    r0, r0, ip
    it      ne
    bxne    lr
    ldrh    r0, [r3, #-2]
    ldrh    ip, [r1, #-2]
    subs    r0, r0, ip
    bx      lr
