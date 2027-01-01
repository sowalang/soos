// Adres zmiennej wątku. Wołający zakłada, że poza x0, x16 i x17 nic się nie zmieni.
.p2align 2
.globl __tlv_bootstrap
__tlv_bootstrap:
    ldr x16, [x0, #16]
    adrp x17, _tlv_block@PAGE
    ldr x17, [x17, _tlv_block@PAGEOFF]
    add x0, x16, x17
    ret

// Rust rzuca błąd: zapisuje rejestry wołającego i oddaje je do unwind.c. Wraca tylko wtedy, gdy nikt nie chce go złapać.
.macro with_registers
    sub sp, sp, #336
    stp x19, x20, [sp, #152]
    stp x21, x22, [sp, #168]
    stp x23, x24, [sp, #184]
    stp x25, x26, [sp, #200]
    stp x27, x28, [sp, #216]
    stp x29, x30, [sp, #232]
    add x9, sp, #336
    stp x9, x30, [sp, #248]
    stp d8, d9, [sp, #264]
    stp d10, d11, [sp, #280]
    stp d12, d13, [sp, #296]
    stp d14, d15, [sp, #312]
    mov x1, sp
    bl $0
    ldp x29, x30, [sp, #232]
    add sp, sp, #336
    ret
.endm
.p2align 2
.globl __Unwind_RaiseException
__Unwind_RaiseException:
    with_registers _unwind_raise
.globl __Unwind_Resume
__Unwind_Resume:
    with_registers _unwind_resume

// Przechodzi do miejsca, które złapało błąd albo po nim sprząta.
.globl _unwind_install
_unwind_install:
    ldp x19, x20, [x0, #152]
    ldp x21, x22, [x0, #168]
    ldp x23, x24, [x0, #184]
    ldp x25, x26, [x0, #200]
    ldp x27, x28, [x0, #216]
    ldp x29, x30, [x0, #232]
    ldp x9, x16, [x0, #248]
    ldp d8, d9, [x0, #264]
    ldp d10, d11, [x0, #280]
    ldp d12, d13, [x0, #296]
    ldp d14, d15, [x0, #312]
    ldp x2, x3, [x0, #16]
    ldp x0, x1, [x0]
    mov sp, x9
    br x16
