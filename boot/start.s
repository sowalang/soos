// Pierwsze instrukcje na gołym ARM64: koprocesor liczb, tablice stron, stos i skok do C.
.globl _start
.p2align 2
_start:
    mov x19, x0
    mov x20, x1
    mov x0, #(3 << 20)
    msr cpacr_el1, x0
    adrp x0, _vectors@PAGE
    add x0, x0, _vectors@PAGEOFF
    msr vbar_el1, x0
    isb
    adrp x0, _stack_top@PAGE
    ldr x0, [x0, _stack_top@PAGEOFF]
    mov sp, x0
    bl _hw_start
    mov x0, x19
    mov x1, x20
    bl _kmain
1:  wfi
    b 1b

// enter_app(Context *c): wchodzi do programu i wraca, gdy program coś woła (0) albo zegar go przerwał (1).
.p2align 2
.globl _enter_app
_enter_app:
    sub sp, sp, #160
    stp x19, x20, [sp, #0]
    stp x21, x22, [sp, #16]
    stp x23, x24, [sp, #32]
    stp x25, x26, [sp, #48]
    stp x27, x28, [sp, #64]
    stp x29, x30, [sp, #80]
    stp d8, d9, [sp, #96]
    stp d10, d11, [sp, #112]
    stp d12, d13, [sp, #128]
    stp d14, d15, [sp, #144]
    msr tpidr_el1, x0
    ldp x1, x2, [x0, #248]
    ldr x3, [x0, #264]
    msr sp_el0, x1
    msr elr_el1, x2
    msr spsr_el1, x3
    add x1, x0, #272
    ldp q0, q1, [x1, #0]
    ldp q2, q3, [x1, #32]
    ldp q4, q5, [x1, #64]
    ldp q6, q7, [x1, #96]
    ldp q8, q9, [x1, #128]
    ldp q10, q11, [x1, #160]
    ldp q12, q13, [x1, #192]
    ldp q14, q15, [x1, #224]
    ldp q16, q17, [x1, #256]
    ldp q18, q19, [x1, #288]
    ldp q20, q21, [x1, #320]
    ldp q22, q23, [x1, #352]
    ldp q24, q25, [x1, #384]
    ldp q26, q27, [x1, #416]
    ldp q28, q29, [x1, #448]
    ldp q30, q31, [x1, #480]
    ldr x2, [x0, #784]
    ldr x3, [x0, #792]
    msr fpcr, x2
    msr fpsr, x3
    ldp x2, x3, [x0, #16]
    ldp x4, x5, [x0, #32]
    ldp x6, x7, [x0, #48]
    ldp x8, x9, [x0, #64]
    ldp x10, x11, [x0, #80]
    ldp x12, x13, [x0, #96]
    ldp x14, x15, [x0, #112]
    ldp x16, x17, [x0, #128]
    ldp x18, x19, [x0, #144]
    ldp x20, x21, [x0, #160]
    ldp x22, x23, [x0, #176]
    ldp x24, x25, [x0, #192]
    ldp x26, x27, [x0, #208]
    ldp x28, x29, [x0, #224]
    ldr x30, [x0, #240]
    ldp x0, x1, [x0]
    eret

app_exit:
    mrs x0, tpidr_el1
    stp x2, x3, [x0, #16]
    stp x4, x5, [x0, #32]
    stp x6, x7, [x0, #48]
    stp x8, x9, [x0, #64]
    stp x10, x11, [x0, #80]
    stp x12, x13, [x0, #96]
    stp x14, x15, [x0, #112]
    stp x16, x17, [x0, #128]
    stp x18, x19, [x0, #144]
    stp x20, x21, [x0, #160]
    stp x22, x23, [x0, #176]
    stp x24, x25, [x0, #192]
    stp x26, x27, [x0, #208]
    stp x28, x29, [x0, #224]
    str x30, [x0, #240]
    mov x19, x1
    ldp x2, x3, [sp], #16
    stp x2, x3, [x0]
    mrs x1, sp_el0
    mrs x2, elr_el1
    mrs x3, spsr_el1
    stp x1, x2, [x0, #248]
    str x3, [x0, #264]
    add x1, x0, #272
    stp q0, q1, [x1, #0]
    stp q2, q3, [x1, #32]
    stp q4, q5, [x1, #64]
    stp q6, q7, [x1, #96]
    stp q8, q9, [x1, #128]
    stp q10, q11, [x1, #160]
    stp q12, q13, [x1, #192]
    stp q14, q15, [x1, #224]
    stp q16, q17, [x1, #256]
    stp q18, q19, [x1, #288]
    stp q20, q21, [x1, #320]
    stp q22, q23, [x1, #352]
    stp q24, q25, [x1, #384]
    stp q26, q27, [x1, #416]
    stp q28, q29, [x1, #448]
    stp q30, q31, [x1, #480]
    mrs x2, fpcr
    mrs x3, fpsr
    str x2, [x0, #784]
    str x3, [x0, #792]
    mov x0, x19
    ldp x19, x20, [sp, #0]
    ldp x21, x22, [sp, #16]
    ldp x23, x24, [sp, #32]
    ldp x25, x26, [sp, #48]
    ldp x27, x28, [sp, #64]
    ldp x29, x30, [sp, #80]
    ldp d8, d9, [sp, #96]
    ldp d10, d11, [sp, #112]
    ldp d12, d13, [sp, #128]
    ldp d14, d15, [sp, #144]
    add sp, sp, #160
    ret

// Wyjątek w jądrze albo w soos to błąd: wypisuje rejestry i wyłącza maszynę.
.macro kernel_error
    .p2align 7
    mrs x0, esr_el1
    mrs x1, elr_el1
    mrs x2, far_el1
    b _fault
.endm
.macro from_app
    .p2align 7
    stp x0, x1, [sp, #-16]!
    mov x1, #$0
    b app_exit
.endm

.p2align 11
.globl _vectors
_vectors:
.rept 8
    kernel_error
.endr
    from_app 0
    from_app 1
.rept 6
    kernel_error
.endr
