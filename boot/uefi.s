// Przejście z tablic stron UEFI na tablice jądra. Most to jeden blok pod wysokim adresem, widoczny w obu.
.globl _cross
.p2align 2
_cross:
    ldp x8, x9, [x7]
    ldr x10, [x7, #16]
    msr daifset, #15
    dsb sy
    msr ttbr1_el1, x0
    isb
    msr tcr_el1, x1
    isb
    tlbi vmalle1
    dsb nsh
    isb
    br x2
.globl _over
_over:
    msr spsel, #1
    .inst 0xd500409f    // msr pan, #0: jądro czyta pamięć programów
    orr x11, x1, #0x80
    msr tcr_el1, x11
    isb
    tlbi vmalle1
    dsb nsh
    isb
    msr mair_el1, x5
    msr ttbr0_el1, x4
    isb
    msr tcr_el1, x3
    isb
    msr sctlr_el1, x6
    isb
    tlbi vmalle1
    ic iallu
    dsb nsh
    isb
    mov x0, x9
    mov x1, x10
    br x8
