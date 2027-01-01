// Porównuje cpu.c z prawdziwym procesorem tego Maca: ta sama instrukcja, te same rejestry i ta sama pamięć muszą dać to samo.
// Instrukcje z prawdziwych programów dostaje szesnastkowo na wejściu, a potem losuje jeszcze takie, których nikt nie użył.
// Argumenty: ile prób na instrukcję, ile losowych na rodzaj, ziarno. Z tym samym ziarnem losuje to samo.
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/mman.h>
#include <libkern/OSCacheControl.h>
#define _XOPEN_SOURCE 700
#include <ucontext.h>

#define RAM 0x300000000ull      // wolne miejsce w zwykłym programie, żeby adresy były takie same w obu procesorach
#define CODE 0x340000000ull
#include "cpu.c"

static u8 *memory[BLOCKS];
static u64 now(void) { return 0; }
static u8 *new_block(u32 k) { return memory[k] = calloc(1, 1 << 21); }
static u32 device_read(u32 at) { return at; }
static void device_write(u32 at, u32 v) { (void)at; (void)v; }

typedef struct { u64 x[31], sp; V v[32]; u64 nzcv, slot, host, end, fpsr; } Native;
Native native;
void native_run(void), native_miss(void), native_hit(void), native_fault(void);
__asm__(
"_native_run:\n"
"    stp x19, x20, [sp, #-160]!\n stp x21, x22, [sp, #16]\n stp x23, x24, [sp, #32]\n stp x25, x26, [sp, #48]\n stp x27, x28, [sp, #64]\n stp x29, x30, [sp, #80]\n"
"    stp d8, d9, [sp, #96]\n stp d10, d11, [sp, #112]\n stp d12, d13, [sp, #128]\n stp d14, d15, [sp, #144]\n"
"    adrp x18, _native@PAGE\n add x18, x18, _native@PAGEOFF\n mov x9, sp\n str x9, [x18, #784]\n"
"    add x10, x18, #256\n"
".irp n, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31\n ldr q\\n, [x10], #16\n .endr\n"
"    msr fpsr, xzr\n ldr x9, [x18, #768]\n msr nzcv, x9\n ldr x9, [x18, #248]\n mov sp, x9\n"
"    ldp x0, x1, [x18]\n ldp x2, x3, [x18, #16]\n ldp x4, x5, [x18, #32]\n ldp x6, x7, [x18, #48]\n ldp x8, x9, [x18, #64]\n ldp x10, x11, [x18, #80]\n ldp x12, x13, [x18, #96]\n ldp x14, x15, [x18, #112]\n ldp x16, x17, [x18, #128]\n"
"    ldr x19, [x18, #152]\n ldp x20, x21, [x18, #160]\n ldp x22, x23, [x18, #176]\n ldp x24, x25, [x18, #192]\n ldp x26, x27, [x18, #208]\n ldp x28, x29, [x18, #224]\n ldr x30, [x18, #240]\n"
"    ldr x18, [x18, #776]\n br x18\n"
".macro save end\n"
"    adrp x18, _native@PAGE\n add x18, x18, _native@PAGEOFF\n"
"    stp x0, x1, [x18]\n stp x2, x3, [x18, #16]\n stp x4, x5, [x18, #32]\n stp x6, x7, [x18, #48]\n stp x8, x9, [x18, #64]\n stp x10, x11, [x18, #80]\n stp x12, x13, [x18, #96]\n stp x14, x15, [x18, #112]\n stp x16, x17, [x18, #128]\n"
"    str x19, [x18, #152]\n stp x20, x21, [x18, #160]\n stp x22, x23, [x18, #176]\n stp x24, x25, [x18, #192]\n stp x26, x27, [x18, #208]\n stp x28, x29, [x18, #224]\n str x30, [x18, #240]\n"
"    mov x9, sp\n str x9, [x18, #248]\n mrs x9, nzcv\n str x9, [x18, #768]\n mrs x9, fpsr\n str x9, [x18, #800]\n mov x9, #\\end\n str x9, [x18, #792]\n"
"    add x10, x18, #256\n"
".irp n, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31\n str q\\n, [x10], #16\n .endr\n"
"    b leave\n"
".endm\n"
"_native_miss:\n save 0\n"
"_native_hit:\n save 1\n"
"_native_fault:\n"
"leave:\n"
"    adrp x18, _native@PAGE\n add x18, x18, _native@PAGEOFF\n ldr x9, [x18, #784]\n mov sp, x9\n"
"    ldp x21, x22, [sp, #16]\n ldp x23, x24, [sp, #32]\n ldp x25, x26, [sp, #48]\n ldp x27, x28, [sp, #64]\n ldp x29, x30, [sp, #80]\n"
"    ldp d8, d9, [sp, #96]\n ldp d10, d11, [sp, #112]\n ldp d12, d13, [sp, #128]\n ldp d14, d15, [sp, #144]\n ldp x19, x20, [sp], #160\n ret\n"
".globl _native_run, _native_miss, _native_hit, _native_fault\n");

static volatile int trouble, inside;
static u32 now_testing;
static void on_signal(int n, siginfo_t *info, void *context) {
    if (!inside) { fprintf(stderr, "cpu.c się wywrócił na %08x, adres %p\n", now_testing, info->si_addr); _exit(3); }
    trouble = n;
    ((ucontext_t *)context)->uc_mcontext->__ss.__pc = (u64)native_fault;
}

static u64 seed = 88172645463325252ull;
static u64 any(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return seed * 0x2545f4914f6cdd1dull; }
static u64 value(void) {
    static const u64 edge[] = { 0, 1, ~0ull, 1ull << 63, ~0ull >> 1, 0x80000000, 0x7fffffff, 0xffffffff, 0x3ff0000000000000ull, 0xbff8000000000000ull, 0x7ff0000000000000ull, 0xfff0000000000000ull, 0x7ff8000000000001ull, 0x7ff0000000000001ull, 0x43e0000000000000ull, 0x3f8000003f800000ull };
    u64 k = any(), v = any();
    switch (k & 7) {
    case 0: return edge[k >> 8 & 15];
    case 1: return v & 255;
    case 2: return 0 - (v & 65535);
    case 3: { double d = (double)(i64)v / (double)(1ull << (k >> 8 & 63)); return as_bits(d); }
    case 4: return v >> (k >> 8 & 63);
    case 5: return edge[k >> 8 & 15] ^ (1ull << (v & 63));
    }
    return v;
}

#define MEMORY 0x40000u         // tyle pamięci mają obie strony do porównania
#define MIDDLE (RAM + MEMORY / 2)
#define ROOM 0x100000u
#define SLOTS 60000u
static u32 *const code = (u32 *)CODE;
static u32 words[SLOTS], origin[SLOTS], filled;
static long tried, same_count, refused, missing, wrong, ignored;
static u8 reported[2048];

static int touches_memory(u32 c) { return (c >= LDRX && c <= PAIR) || (c >= ORDERED && c <= MANY); }
// Zmienia instrukcję tak, żeby dało się ją bezpiecznie wykonać w tym programie. 0: nie da się.
static u32 safe(u32 i, u32 slot) {
    u32 c = classify(i);
    if ((i >> 25 & 15) == 0 || (i >> 26 & 63) == 0x35) { if ((i >> 25 & 127) != 0x6b) return 0; }   // rozkazy systemowe i niczyje
    if (c == JUMP || c == CALL) return (i & 0xfc000000) | 2;
    if (c == WHEN || c == ZERO || c == ZEROW) i = (i & 0xff00001f) | 2 << 5;
    else if (c == TEST0 || c == TEST1) i = (i & 0xfff8001f) | 2 << 5;
    else if (c == LITERAL) i = (i & 0xff00001f) | (((ROOM - 1024 + (i >> 5 & 31) * 16) - slot * 12) / 4 & 0x7ffff) << 5;
    if (c != JUMP) for (u32 at = 0; at < 21; at += at == 10 ? 6 : 5) if ((i >> at & 31) == 18 && !(at == 5 && (c == WHEN || c == ZERO || c == ZEROW || c == TEST0 || c == TEST1 || c == LITERAL)) && !(at > 5 && (c == LITERAL || c == WHEN))) i ^= 1u << at;    // x18 należy do systemu
    if ((c == ADDI || c == ADDIW || c == SUBI || c == SUBIW || c == ANDI || c == ORRI || c == EORI || (c == SUMX && !(i >> 29 & 1))) && (i & 31) == 31) i ^= 2;
    if (touches_memory(c) || (i >> 27 & 1 && !(i >> 25 & 1))) {
        u32 n = i >> 5 & 31;
        if (n == (i & 31) || n == (i >> 10 & 31) || n == (i >> 16 & 31)) return 0;
        if (c == PAIR || c == LDPX) if (i >> 22 & 1 && (i & 31) == (i >> 10 & 31)) return 0;
        if (c == ORDERED && !(i >> 23 & 1)) return 0;     // stxr bez ldxr może się nie udać
    }
    if (c == GOTO && (i >> 21 & 15) > 2) return 0;
    return i;
}
static void complain(const char *what, u32 slot, const char *detail) {
    u32 i = words[slot];
    if (reported[i >> 21]++ < 2) printf("  %s %08x (z %08x) %s\n", what, i, origin[slot], detail);
}
static void try(u32 slot, int real) {
    u32 i = words[slot], c = S->op[i >> 21], n = i >> 5 & 31, m = i >> 16 & 31;
    static u8 *emulated;
    if (!emulated) emulated = host(RAM, 1);
    int uses_memory = touches_memory(c) || (i >> 27 & 1 && !(i >> 25 & 1));
    for (u32 k = 0; k < 31; k++) native.x[k] = value();
    for (u32 k = 0; k < 32; k++) { native.v[k].d[0] = value(); native.v[k].d[1] = value(); }
    native.x[18] = 0;
    native.sp = MIDDLE + 4096;
    native.nzcv = any() & 0xf0000000;
    native.slot = CODE + slot * 12;
    if (uses_memory) {
        if (n < 31) native.x[n] = MIDDLE;
        if (m < 31 && m != n && c == SHARED && (i >> 10 & 3) == 2) native.x[m] = (any() & 4095) - 2048;
    }
    if (c == GOTO && n < 31) native.x[n] = native.slot + 8;
    if (c == GOTO && n == 31) return;
    memcpy(S->x, native.x, sizeof native.x);
    memcpy(S->v, native.v, sizeof native.v);
    S->x[31] = 0; S->x[32] = native.sp; S->nzcv = (u32)(native.nzcv >> 28); S->pc = native.slot; S->mode = 0; S->daif = 0x3c0; S->fpsr = 0; S->vbar = CODE + ROOM; S->elr = 0;
    Native before = native;
    now_testing = i;
    u32 how = run(~0ull);
    int undefined = S->pc >= CODE + ROOM, taken = S->pc == native.slot + 12;
    u64 esr = S->esr;
    for (int again = 0; again < 5; again++) {
        native = before;
        trouble = 0;
        inside = 1;
        native_run();
        inside = 0;
        if (!trouble || trouble == SIGILL) break;
    }
    tried++;
    if (trouble == SIGILL) {
        if (undefined) { refused++; return; }
        wrong++; complain("prawdziwy odmawia", slot, "");
    } else if (trouble) ignored++;
    else if (undefined) {
        if (esr >> 26) { wrong++; complain("błąd pamięci tylko tutaj", slot, ""); }
        else if (real) { missing++; complain("nie umiem", slot, ""); }
        else refused++;
    } else {
        char text[200] = "";
        before.x[18] = S->x[18] = native.x[18] = 0;
        for (u32 k = 0; k < 31; k++) if (S->x[k] != native.x[k]) snprintf(text, sizeof text, "x%u: jest %llx, ma być %llx", k, S->x[k], native.x[k]);
        for (u32 k = 0; k < 32; k++) if (memcmp(&S->v[k], &native.v[k], 16)) snprintf(text, sizeof text, "v%u: jest %016llx%016llx, ma być %016llx%016llx (n %016llx%016llx, m %016llx%016llx)", k, S->v[k].d[1], S->v[k].d[0], native.v[k].d[1], native.v[k].d[0], before.v[n].d[1], before.v[n].d[0], before.v[m].d[1], before.v[m].d[0]);
        if (S->x[32] != native.sp) snprintf(text, sizeof text, "sp");
        if (S->nzcv != native.nzcv >> 28) snprintf(text, sizeof text, "flagi: są %x, mają być %llx", S->nzcv, native.nzcv >> 28);
        if (how != 1 || taken != (int)native.end) snprintf(text, sizeof text, "skok");
        if ((S->fpsr ^ native.fpsr) >> 27 & 1) snprintf(text, sizeof text, "qc");
        if (uses_memory && memcmp(emulated, (void *)RAM, MEMORY)) snprintf(text, sizeof text, "pamięć");
        if (!*text) { same_count++; return; }
        wrong++; complain("inaczej", slot, text);
    }
    if (uses_memory) memcpy(emulated, (void *)RAM, MEMORY);
}
static void batch(int real, u32 times) {
    mprotect(code, ROOM, PROT_READ | PROT_WRITE);
    u8 *copy = host(CODE, 1);
    u32 *other = (u32 *)copy;
    for (u32 k = 0; k < filled; k++) {
        code[3 * k] = other[3 * k] = words[k];
        code[3 * k + 1] = 0x14000000 | (((ROOM - 2048) / 4 - 3 * k - 1) & 0x3ffffff);
        code[3 * k + 2] = 0x14000000 | (((ROOM - 2032) / 4 - 3 * k - 2) & 0x3ffffff);
        other[3 * k + 1] = other[3 * k + 2] = 0xd503207f;
    }
    u32 *out = code + (ROOM - 2048) / 4;
    for (u32 k = 0; k < 2; k++) { out[4 * k] = 0x58000052; out[4 * k + 1] = 0xd61f0240; void (*to)(void) = k ? native_hit : native_miss; memcpy(out + 4 * k + 2, &to, 8); }
    for (u32 k = 0; k < 256; k++) code[(ROOM - 1024) / 4 + k] = other[(ROOM - 1024) / 4 + k] = (u32)any();
    for (u32 k = 0; k < 512; k++) other[ROOM / 4 + k] = 0xd503207f;
    mprotect(code, ROOM, PROT_READ | PROT_EXEC);
    sys_icache_invalidate(code, ROOM);
    flush_all();
    for (u32 t = 0; t < times; t++) for (u32 k = 0; k < filled; k++) try(k, real);
    filled = 0;
}
static void add(u32 i, int real, u32 times) {
    u32 w = safe(i, filled);
    if (!w) return;
    origin[filled] = i;
    words[filled++] = w;
    if (filled == SLOTS) batch(real, times);
}
static void report(const char *what) {
    printf("%s: %ld prób, %ld zgodnych, %ld odrzuconych, %ld pominiętych, %ld nieznanych, %ld błędnych\n", what, tried, same_count, refused, ignored, missing, wrong);
}

int main(int argc, char **argv) {
    u32 times = argc > 1 ? (u32)atoi(argv[1]) : 4, random = argc > 2 ? (u32)atoi(argv[2]) : 200;
    if (argc > 3) { seed += (u64)atoi(argv[3]) << 32; printf("ziarno: %s\n", argv[3]); }
    if (mmap((void *)RAM, MEMORY, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0) == MAP_FAILED || mmap(code, ROOM, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANON | MAP_FIXED, -1, 0) == MAP_FAILED) { perror("mmap"); return 2; }
    static u8 stack[65536];
    stack_t s = { .ss_sp = stack, .ss_size = sizeof stack };
    sigaltstack(&s, 0);
    struct sigaction a = { .sa_sigaction = on_signal, .sa_flags = SA_SIGINFO | SA_ONSTACK };
    sigaction(SIGILL, &a, 0); sigaction(SIGSEGV, &a, 0); sigaction(SIGBUS, &a, 0); sigaction(SIGTRAP, &a, 0);
    reset(0, 0, 0);
    u64 *fill = (u64 *)RAM;
    for (u32 k = 0; k < MEMORY / 8; k++) fill[k] = any();
    memcpy(host(RAM, 1), fill, MEMORY);
    u32 i;
    while (scanf("%x", &i) == 1) add(i, 1, times);
    if (filled) batch(1, times);
    report("prawdziwe programy");
    long bad = wrong + missing;
    tried = same_count = refused = ignored = missing = wrong = 0;
    for (u32 k = 0; k < 2048; k++) {
        u8 c = classify(k << 21);
        if (c == NONE) continue;
        for (u32 r = 0; r < (c == SIMD ? random * 8 : random); r++) add(k << 21 | (u32)(any() & 0x1fffff), 0, 2);
    }
    if (filled) batch(0, 2);
    report("losowe instrukcje");
    return bad + wrong != 0;
}
