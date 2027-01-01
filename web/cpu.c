// Procesor ARM64 w przeglądarce: wykonuje to samo jądro i te same paczki co maszyna na Macu. Umie tylko to, czego potrzebują programy z clanga i z kompilatora Rusta.
// Nieznana instrukcja to wyjątek, jak w prawdziwym procesorze, więc błąd zatrzymuje program, a nie daje złego wyniku.
// web/cpu_test.c porównuje go z prawdziwym procesorem.
#include "cpu.h"

typedef unsigned short u16;
typedef signed char i8;
typedef short i16;
typedef int i32;
// Adresy w programach nie muszą być wyrównane.
typedef u16 __attribute__((aligned(1))) U16;
typedef u32 __attribute__((aligned(1))) U32;
typedef u64 __attribute__((aligned(1))) U64;

typedef struct { u64 tag; u8 *page; } Entry;     // page + adres w programie = miejsce w pamięci przeglądarki
typedef struct {
    u64 x[34];                  // 31 to zawsze zero, 32 to SP, a do 33 trafia to, czego nikt nie czyta
    V v[32];
    u64 pc, mode, sp_el0, sp_el1, elr, spsr, esr, far, par, vbar, ttbr, tcr, sctlr, mair, cpacr, tpidr, tpidr_el0, fpcr, fpsr, cval, ctl;
    u32 nzcv, daif, code;
    u64 got;                    // wartość, którą niesie wolniejsza droga do pamięci
    Entry r[256], w[256], f[256];
    u8 *blocks[BLOCKS];
    u8 op[2048];
    u64 masks[8192];
    u8 bytes[64];               // to, co niosą ld1…ld4 i st1…st4
    u8 zeros[4096 + 4096];
} State;
#ifdef __wasm__
#define S ((State *)65536)      // poza plikiem, bo zera też by w nim zajmowały miejsce
#else
static State state;
#define S (&state)
#endif
#define EL0 (1ull << 60)        // mode: 0 w jądrze, EL0 w programie
#define BAD (~0ull)

// ---------- pamięć ----------
static void flush(Entry *t) { for (u32 i = 0; i < 256; i++) t[i].tag = BAD; }
static void flush_all(void) { flush(S->r); flush(S->w); flush(S->f); }
static i32 block_of(u64 pa) { return pa - RAM < RAM_SIZE ? (i32)((pa - RAM) >> 21) : pa - CODE < CODE_SIZE ? (i32)(RAM_SIZE >> 21) + (i32)((pa - CODE) >> 21) : -1; }
// Pamięć maszyny powstaje po 2 MB, gdy ktoś wpisze tam coś innego niż zero.
static u8 *host(u64 pa, int write) {
    i32 k = block_of(pa);
    if (k < 0) return 0;
    if (!S->blocks[k]) {
        if (!write) return (u8 *)(((uptr)S->zeros + 4095) & ~(uptr)4095) + (pa & 4095);
        if (!(S->blocks[k] = new_block((u32)k))) return 0;
        flush(S->r); flush(S->f);
    }
    return S->blocks[k] + (pa & 0x1fffff);
}
// Adres fizyczny albo BAD, a wtedy w got jest kod błędu. need: 0 czyta, 1 pisze, 2 wykonuje.
static u64 walk(u64 va, u32 need, u64 mode) {
    if (!(S->sctlr & 1)) return va;
    u64 table = S->ttbr & 0xfffffffff000ull, d = 0;
    u32 level = 1, shift = 30;
    if (va >> 39) { S->got = 4; return BAD; }
    for (;; level++, shift -= 9) {
        const u8 *p = host(table + (va >> shift & 511) * 8, 0);
        if (!p) { S->got = 0x14 + level; return BAD; }
        d = *(const u64 *)p;
        if (!(d & 1) || (level == 3 && !(d & 2))) { S->got = 4 + level; return BAD; }
        if (level == 3 || !(d & 2)) break;
        table = d & 0xfffffffff000ull;
    }
    if (!(d >> 10 & 1)) { S->got = 8 + level; return BAD; }
    int ok = (!mode || d >> 6 & 1) && (need != 1 || !(d >> 7 & 1)) && (need != 2 || !(d >> (mode ? 54 : 53) & 1)) && !(need == 2 && !mode && (d >> 6 & 3) == 1);
    if (!ok) { S->got = 12 + level; return BAD; }
    return (d & 0xfffffffff000ull & ~((1ull << shift) - 1)) | (va & ((1ull << shift) - 1));
}
static void keep(Entry *t, u64 va, u64 mode, u8 *at) { Entry *e = &t[va >> 12 & 255]; e->tag = va >> 12 | mode; e->page = (u8 *)((uptr)at - (uptr)va); }
static __attribute__((noinline)) int slow_read(u64 va, u32 n, u64 mode) {
    if ((va & 4095) + n > 4096) {
        u64 v = 0;
        for (u32 i = 0; i < n; i++) { if (!slow_read(va + i, 1, mode)) return 0; v |= S->got << 8 * i; }
        S->got = v;
        return 1;
    }
    u64 pa = walk(va, 0, mode);
    if (pa == BAD) { S->far = va; return 0; }
    if (pa < RAM) { S->got = device_read((u32)pa); return 1; }
    u8 *p = host(pa, 0);
    if (!p) { S->far = va; S->got = 0x10; return 0; }
    keep(S->r, va, mode, p);
    S->got = n == 1 ? *p : n == 2 ? *(U16 *)p : n == 4 ? *(U32 *)p : *(U64 *)p;
    return 1;
}
static __attribute__((noinline)) int slow_write(u64 va, u32 n, u64 mode) {
    u64 v = S->got;
    if ((va & 4095) + n > 4096) {
        for (u32 i = 0; i < n; i++) { S->got = v >> 8 * i & 255; if (!slow_write(va + i, 1, mode)) return 0; }
        return 1;
    }
    u64 pa = walk(va, 1, mode);
    if (pa == BAD) { S->far = va; S->got |= 64; return 0; }
    if (pa < RAM) { device_write((u32)pa, (u32)v); return 1; }
    i32 k = block_of(pa);
    if (k >= 0 && !S->blocks[k] && !v) return 1;    // zera już tam są
    u8 *p = host(pa, 1);
    if (!p) { S->far = va; S->got = 0x50; return 0; }
    keep(S->w, va, mode, p);
    if (n == 1) *p = (u8)v; else if (n == 2) *(U16 *)p = (u16)v; else if (n == 4) *(U32 *)p = (u32)v; else *(U64 *)p = v;
    return 1;
}

// ---------- liczby ----------
static u64 mulh(u64 a, u64 b) {
    u64 al = (u32)a, ah = a >> 32, bl = (u32)b, bh = b >> 32, m = ah * bl + (al * bl >> 32), k = al * bh + (u32)m;
    __asm__("" : "+r"(k));       // inaczej clang złoży z tego mnożenie 128-bitowe, a na nie w Wasm potrzeba biblioteki
    return ah * bh + (m >> 32) + (k >> 32);
}
static u64 reverse_bits(u64 v) {
    v = (v >> 1 & 0x5555555555555555ull) | (v & 0x5555555555555555ull) << 1;
    v = (v >> 2 & 0x3333333333333333ull) | (v & 0x3333333333333333ull) << 2;
    v = (v >> 4 & 0x0f0f0f0f0f0f0f0full) | (v & 0x0f0f0f0f0f0f0f0full) << 4;
    return __builtin_bswap64(v);
}
static u64 low(u32 n) { return n > 63 ? ~0ull : (1ull << n) - 1; }
static u64 expand(u32 imm) {    // maska z instrukcji logicznej: N, obrót i długość jedynek
    u32 s = imm & 63, r = imm >> 6 & 63, len = 31 - (u32)__builtin_clz(((imm >> 12 & 1) << 6 | (~s & 63)) | 1), size = 1u << len;
    if (len < 1 || (s & (size - 1)) == size - 1) return 0;
    u64 e = low((s & (size - 1)) + 1);
    r &= size - 1;
    if (r) e = (e >> r | e << (size - r)) & low(size);
    for (; size < 64; size *= 2) e |= e << size;
    return e;
}
// Warunek nr c jest spełniony, gdy świeci bit o numerze NZCV.
static const u16 holds[16] = { 0xf0f0, 0x0f0f, 0xcccc, 0x3333, 0xff00, 0x00ff, 0xaaaa, 0x5555, 0x0c0c, 0xf3f3, 0xaa55, 0x55aa, 0x0a05, 0xf5fa, 0xffff, 0xffff };

#include "simd.c"

// ---------- instrukcje ----------
enum { NONE, ADR, ADDI, ADDIW, SUBI, SUBIW, ADDSI, SUBSI, SUBSIW, ANDI, ORRI, EORI, ANDSI, MOVN, MOVZ, MOVK, BITS, EXTR, JUMP, CALL, WHEN, ZERO, ZEROW, TEST0, TEST1, TRAP, HALT, WRITE_SYS, READ_SYS, GOTO,
    LOGIC, ADD, ADDW, SUB, SUBW, CMP, CMPW, SUM, SUMX, CARRY, COMPARE, SELECT, TWO, ONE, THREE, LDRX, LDRW, LDRB, LDRH, STRX, STRW, STRB, STRH, FAR, NEAR, LDPX, STPX, PAIR, LITERAL, ORDERED, SHARED, MANY, SIMD };

static u8 classify(u32 i) {
    u32 k = i >> 21, sf = i >> 31, top = i >> 24 & 31, s = i >> 29 & 1, sub = i >> 30 & 1;
    if ((i >> 25 & 7) == 7) return SIMD;
    if (top == 16) return ADR;
    if (top == 17 && !(i >> 23 & 1)) return s ? sub ? sf ? SUBSI : SUBSIW : ADDSI : sub ? sf ? SUBI : SUBIW : sf ? ADDI : ADDIW;
    if (top == 18 && !(i >> 23 & 1)) return sf || !(i >> 22 & 1) ? (u8)(ANDI + (i >> 29 & 3)) : NONE;
    if (top == 18) { u32 o = i >> 29 & 3; return o == 1 || (!sf && i >> 22 & 1) ? NONE : o == 0 ? MOVN : o == 2 ? MOVZ : MOVK; }
    if (top == 19) return i >> 23 & 1 ? EXTR : BITS;
    if ((i >> 26 & 31) == 5) return sf ? CALL : JUMP;
    if (k >> 3 == 0x54) return WHEN;
    if ((i >> 25 & 63) == 26) return sf ? ZERO : ZEROW;
    if ((i >> 25 & 63) == 27) return i >> 24 & 1 ? TEST1 : TEST0;
    if (k == 0x6a0) return TRAP;
    if (k == 0x6a1) return HALT;
    if (k == 0x6a8) return WRITE_SYS;
    if (k == 0x6a9) return READ_SYS;
    if (k >> 4 == 0x6b) return GOTO;
    if (top == 10) return LOGIC;
    if (top == 11 && i >> 21 & 1) return SUMX;
    if (top == 11) return i >> 22 & 3 ? SUM : s ? sub ? sf ? CMP : CMPW : SUM : sub ? sf ? SUB : SUBW : sf ? ADD : ADDW;
    if (top == 26) { u32 o = i >> 21 & 7; return o == 0 ? CARRY : o == 2 ? s ? COMPARE : NONE : o == 4 ? s ? NONE : SELECT : o == 6 ? s ? NONE : sub ? ONE : TWO : NONE; }
    if (top == 27) return THREE;
    if ((i >> 27 & 7) == 7 && (i >> 24 & 3) == 1) {
        static const u8 fast[16] = { STRB, LDRB, FAR, FAR, STRH, LDRH, FAR, FAR, STRW, LDRW, FAR, FAR, STRX, LDRX, FAR, FAR };
        return i >> 26 & 1 ? FAR : fast[(i >> 30) << 2 | (i >> 22 & 3)];
    }
    if ((i >> 27 & 7) == 7 && !(i >> 24 & 3)) return i >> 21 & 1 ? SHARED : NEAR;
    if ((i >> 27 & 7) == 5) return i >> 26 & 1 || i >> 30 != 2 ? PAIR : i >> 22 & 1 ? LDPX : STPX;
    if ((i >> 27 & 7) == 3 && !(i >> 24 & 3)) return LITERAL;
    if ((i >> 24 & 63) == 8) return ORDERED;
    if ((i >> 24 & 63) == 25 && !(i >> 21 & 1)) return NEAR;
    if ((i >> 24 & 0xbe) == 12) return MANY;
    return NONE;
}

static u64 ticks(void) { return now(); }
static int due(u64 t) { return (S->ctl & 3) == 1 && t >= S->cval; }

#define KEY(a, b, c, d, e) ((a) << 14 | (b) << 11 | (c) << 7 | (d) << 3 | (e))
static u64 *plain(u32 key, u64 mode) {
    switch (key) {
    case KEY(3, 3, 13, 0, 2): return &S->tpidr_el0;
    case KEY(3, 3, 4, 4, 0): return &S->fpcr;
    case KEY(3, 3, 4, 4, 1): return &S->fpsr;
    }
    if (mode) return 0;
    switch (key) {
    case KEY(3, 0, 1, 0, 2): return &S->cpacr;
    case KEY(3, 0, 12, 0, 0): return &S->vbar;
    case KEY(3, 0, 2, 0, 0): return &S->ttbr;
    case KEY(3, 0, 2, 0, 2): return &S->tcr;
    case KEY(3, 0, 10, 2, 0): return &S->mair;
    case KEY(3, 0, 1, 0, 0): return &S->sctlr;
    case KEY(3, 0, 13, 0, 4): return &S->tpidr;
    case KEY(3, 0, 4, 1, 0): return &S->sp_el0;
    case KEY(3, 0, 4, 0, 1): return &S->elr;
    case KEY(3, 0, 4, 0, 0): return &S->spsr;
    case KEY(3, 0, 5, 2, 0): return &S->esr;
    case KEY(3, 0, 6, 0, 0): return &S->far;
    case KEY(3, 0, 7, 4, 0): return &S->par;
    case KEY(3, 0, 14, 1, 0): return &S->x[33];    // CNTKCTL: soos zawsze zabrania programom zegara
    case KEY(3, 3, 14, 3, 1): return &S->ctl;
    case KEY(3, 3, 14, 3, 2): return &S->cval;
    }
    return 0;
}
static int write_sys(u32 key, u64 v, u64 mode) {
    if (key < KEY(1, 0, 0, 0, 0)) return key >> 7 == (3 << 4 | 3) || key >> 7 == (3 << 4 | 2);    // bariery i podpowiedzi nic tu nie zmieniają
    u64 *r = plain(key, mode);
    if (r == &S->fpcr && v) return 0;       // innego zaokrąglania tu nie ma
    if (r) { *r = v; if (r == &S->sctlr || r == &S->ttbr) flush_all(); return 1; }
    if (mode) return 0;
    switch (key) {
    case KEY(3, 3, 14, 3, 0): S->cval = ticks() + (u64)(i64)(i32)v; return 1;
    case KEY(1, 0, 8, 7, 0): flush_all(); return 1;
    case KEY(1, 0, 8, 3, 0): flush_all(); return 1;
    case KEY(1, 0, 7, 5, 0): case KEY(1, 3, 7, 11, 1): return 1;
    case KEY(1, 0, 7, 8, 2): case KEY(1, 0, 7, 8, 3): {
        u64 pa = walk(v, key & 1, EL0);
        S->par = pa == BAD ? S->got << 1 | 1 : pa & ~4095ull;
        return 1;
    }
    }
    return 0;
}
static int read_sys(u32 key, u64 *to, u64 mode) {
    u64 *r = plain(key, mode);
    if (r) { *to = *r; return 1; }
    if (mode) return 0;
    if (key == KEY(3, 3, 14, 0, 0)) { *to = FREQUENCY; return 1; }
    if (key == KEY(3, 3, 14, 0, 2)) { *to = ticks(); return 1; }
    return 0;
}

// Wyjątek: zapamiętuje, skąd przyszedł, i przechodzi do jądra.
static void interrupt(u64 pc, u32 kind, u64 esr) {
    S->spsr = (u64)S->nzcv << 28 | S->daif | (S->mode ? 0 : 5);
    S->elr = pc;
    if (kind != 0x80) S->esr = esr;
    S->pc = S->vbar + (S->mode ? 0x400 : 0x200) + kind;
    if (S->mode) { S->sp_el0 = S->x[32]; S->x[32] = S->sp_el1; }
    S->mode = 0; S->daif = 0x3c0;
}

#define D (i & 31)
#define N (i >> 5 & 31)
#define M (i >> 16 & 31)
#define A (i >> 10 & 31)
#define SP(r) ((r) + (((r) + 1) >> 5))      // tu 31 to SP
#define PC (page | ((uptr)ip & 4095))
#define SET(r, v) do { x[r] = (v); x[31] = 0; } while (0)
#define HIT(t, a, n) (e = &S->t[(u32)((a) >> 12) & 255], e->tag == ((a) >> 12 | mode) && ((u32)(a) & 4095) <= 4096 - (n))
#define LOAD(type, a, to) do { u64 a_ = (a); Entry *e; if (HIT(r, a_, sizeof(type))) to = *(type *)(e->page + (uptr)a_); else { if (!slow_read(a_, sizeof(type), mode)) goto data; to = (type)S->got; } } while (0)
#define STORE(type, a, v) do { u64 a_ = (a); type v_ = (type)(v); Entry *e; if (HIT(w, a_, sizeof(type))) *(type *)(e->page + (uptr)a_) = v_; else { S->got = v_; if (!slow_write(a_, sizeof(type), mode)) goto data; } } while (0)
#define ADD_FLAGS(T, I, a, b, r) (nzcv = ((I)(r) < 0) << 3 | ((r) == 0) << 2 | ((r) < (a)) << 1 | (u32)((I)(~((a) ^ (b)) & ((a) ^ (r))) < 0))
#define SUB_FLAGS(T, I, a, b, r) (nzcv = ((I)(r) < 0) << 3 | ((r) == 0) << 2 | ((a) >= (b)) << 1 | (u32)((I)(((a) ^ (b)) & ((a) ^ (r))) < 0))
#define GO(to) do { target = (to); goto jump; } while (0)

// Wykonuje program do chwili until. 0: czas minął, 1: procesor śpi, 2: koniec pracy z kodem w code.
static u32 run(u64 until) {
    u64 *x = S->x, mode = S->mode, page = BAD, target = S->pc;
    const u32 *ip = 0, *base = 0;
    u32 nzcv = S->nzcv, left = SLICE, i = 0;
    Entry *f;
    goto fetch;

jump:
    if (!--left) {
        u64 t = ticks();
        left = SLICE;
        if (mode && !(S->daif & 0x80) && due(t)) { S->nzcv = nzcv; interrupt(target, 0x80, 0); mode = 0; target = S->pc; goto fetch; }
        if (t >= until) { S->pc = target; S->nzcv = nzcv; return 0; }
    }
    if (!((target ^ page) & ~4092ull)) { ip = base + ((u32)target >> 2 & 1023); goto loop; }
fetch:
    f = &S->f[target >> 12 & 255];
    if (f->tag != (target >> 12 | mode) || target & 3) {
        u64 pa = target & 3 ? BAD : walk(target, 2, mode);
        u8 *p = pa == BAD || pa < RAM ? 0 : host(pa, 0);
        if (!p) {
            S->far = target; S->nzcv = nzcv;
            if (!mode && target == S->pc && target >= S->vbar && target < S->vbar + 0x800) { S->code = 71; return 2; }   // jądro bez obsługi wyjątków
            u64 esr = target & 3 ? 0x22ull << 26 | 1 << 25 : (mode ? 0x20ull : 0x21ull) << 26 | 1 << 25 | (pa == BAD ? S->got : 0x10);
            interrupt(target, 0, esr);
            mode = 0; target = S->pc;
            goto fetch;
        }
        keep(S->f, target, mode, p);
    }
    page = target & ~4095ull;
    base = (const u32 *)(f->page + (uptr)page);
    ip = base + ((u32)target >> 2 & 1023);

loop:
    for (;;) {
        i = *ip;
        switch (S->op[i >> 21]) {
        case ADR: {
            u64 v = (u64)(i64)((i32)(i << 8) >> 13 << 2 | (i32)(i >> 29 & 3));
            SET(D, i >> 31 ? page + (v << 12) : PC + v);
            break;
        }
#define IMM ((u64)(i >> 10 & 4095) << (i >> 22 & 1) * 12)
        case ADDI: x[SP(D)] = x[SP(N)] + IMM; break;
        case ADDIW: x[SP(D)] = (u32)(x[SP(N)] + IMM); break;
        case SUBI: x[SP(D)] = x[SP(N)] - IMM; break;
        case SUBIW: x[SP(D)] = (u32)(x[SP(N)] - IMM); break;
        case ADDSI:
            if (i >> 31) { u64 a = x[SP(N)], b = IMM, r = a + b; ADD_FLAGS(u64, i64, a, b, r); SET(D, r); }
            else { u32 a = (u32)x[SP(N)], b = (u32)IMM, r = a + b; ADD_FLAGS(u32, i32, a, b, r); SET(D, r); }
            break;
        case SUBSI: { u64 a = x[SP(N)], b = IMM, r = a - b; SUB_FLAGS(u64, i64, a, b, r); SET(D, r); break; }
        case SUBSIW: { u32 a = (u32)x[SP(N)], b = (u32)IMM, r = a - b; SUB_FLAGS(u32, i32, a, b, r); SET(D, r); break; }
#define MASK S->masks[i >> 10 & 8191]
#define CUT(v) (i >> 31 ? (v) : (u32)(v))
        case ANDI: case ORRI: case EORI: case ANDSI: {
            u64 m = MASK, a = x[N], r;
            if (!m) goto undefined;
            u32 o = i >> 29 & 3;
            r = o == 1 ? a | m : o == 2 ? a ^ m : a & m;
            r = CUT(r);
            if (o == 3) { nzcv = (u32)(i >> 31 ? r >> 63 : r >> 31) << 3 | (r == 0) << 2; SET(D, r); }
            else x[SP(D)] = r;
            break;
        }
#define WIDE ((u64)(i >> 5 & 65535) << (i >> 21 & 3) * 16)
        case MOVN: SET(D, CUT(~WIDE)); break;
        case MOVZ: SET(D, WIDE); break;
        case MOVK: SET(D, CUT((x[D] & ~(65535ull << (i >> 21 & 3) * 16)) | WIDE)); break;
        case BITS: {
            u32 sf = i >> 31, bits = sf ? 64 : 32, r = i >> 16 & 63, s = i >> 10 & 63, o = i >> 29 & 3;
            if (o == 3 || (i >> 22 & 1) != sf || (!sf && (r | s) > 31)) goto undefined;
            u64 v = CUT(x[N]), field, mask;
            if (s >= r) { mask = low(s - r + 1); field = v >> r & mask; }
            else { mask = low(s + 1) << (bits - r); field = v << (bits - r) & mask; }
            if (o == 1) field |= x[D] & ~mask;
            if (o == 0 && v >> s & 1) field |= ~(s >= r ? mask : mask | low(bits - r));
            SET(D, CUT(field));
            break;
        }
        case EXTR: {
            u32 sf = i >> 31, n = i >> 10 & 63;
            if ((i >> 29 & 3) || (i >> 21 & 1) || (i >> 22 & 1) != sf || (!sf && n > 31)) goto undefined;
            if (sf) SET(D, n ? x[M] >> n | x[N] << (64 - n) : x[M]);
            else SET(D, (u32)((x[N] << 32 | (u32)x[M]) >> n));
            break;
        }
#define NEAR_TO(bits, at) (PC + (u64)(i64)((i32)(i << (32 - (bits) - (at))) >> (32 - (bits)) << 2))
        case CALL: x[30] = PC + 4; GO(NEAR_TO(26, 0));
        case JUMP: GO(NEAR_TO(26, 0));
        case WHEN: if (i >> 4 & 1) goto undefined; if (holds[i & 15] >> nzcv & 1) GO(NEAR_TO(19, 5)); break;
        case ZERO: if ((x[D] != 0) == (i >> 24 & 1)) GO(NEAR_TO(19, 5)); break;
        case ZEROW: if (((u32)x[D] != 0) == (i >> 24 & 1)) GO(NEAR_TO(19, 5)); break;
        case TEST0: if (!(x[D] >> ((i >> 31) << 5 | (i >> 19 & 31)) & 1)) GO(NEAR_TO(14, 5)); break;
        case TEST1: if (x[D] >> ((i >> 31) << 5 | (i >> 19 & 31)) & 1) GO(NEAR_TO(14, 5)); break;
        case GOTO: {
            u32 o = i >> 21 & 15;
            if ((i & 0xfffc1f) != (o == 4 ? 0x9f0000 : 0x1f0000 | (o & 3) << 21)) goto undefined;
            if (o < 3) { u64 to = x[N]; if (o == 1) x[30] = PC + 4; GO(to); }
            if (o != 4 || mode || N != 31) goto undefined;
            nzcv = (u32)(S->spsr >> 28) & 15; S->daif = (u32)S->spsr & 0x3c0;
            if (!(S->spsr & 15)) { mode = S->mode = EL0; S->sp_el1 = x[32]; x[32] = S->sp_el0; }
            else if ((S->spsr & 15) != 5) goto undefined;
            target = S->elr;
            goto fetch;
        }
        case TRAP: {
            u32 o = i & 31;
            if (o == 1) { S->nzcv = nzcv; interrupt(PC + 4, 0, 0x15ull << 26 | 1 << 25 | (i >> 5 & 65535)); mode = 0; target = S->pc; goto fetch; }
            if (o != 2 || mode) goto undefined;
            if (x[0] == 0x84000008) { S->code = (u32)x[1]; return 2; }
            x[0] = BAD;
            break;
        }
        case HALT: if (D) goto undefined; S->nzcv = nzcv; interrupt(PC, 0, 0x3cull << 26 | 1 << 25 | (i >> 5 & 65535)); mode = 0; target = S->pc; goto fetch;
        case WRITE_SYS: {
            u32 key = i >> 5 & 65535;
            if (key == KEY(0, 3, 2, 0, 3)) {    // wfi
                if (mode) goto undefined;
                if (due(ticks())) break;
                S->pc = PC + 4; S->nzcv = nzcv;
                return 1;
            }
            if (key == KEY(3, 3, 4, 2, 0)) { nzcv = (u32)(x[D] >> 28) & 15; break; }
            if (!write_sys(key, x[D], mode)) goto undefined;
            break;
        }
        case READ_SYS: {
            u64 v;
            if ((i >> 5 & 65535) == KEY(3, 3, 4, 2, 0)) v = (u64)nzcv << 28;
            else if (!read_sys(i >> 5 & 65535, &v, mode)) goto undefined;
            SET(D, v);
            break;
        }
#define ROTATE(T, v, n) ((n) ? (v) >> (n) | (v) << (sizeof(T) * 8 - (n)) : (v))
#define SHIFT(T, I, v, kind, n) ((kind) == 0 ? (T)((v) << (n)) : (kind) == 1 ? (v) >> (n) : (kind) == 2 ? (T)((I)(v) >> (n)) : ROTATE(T, v, n))
        case LOGIC: {
            u32 kind = i >> 22 & 3, n = i >> 10 & 63;
            u64 a = x[N], b = x[M];
            if (i >> 31) { if (n) b = SHIFT(u64, i64, b, kind, n); }
            else { if (n > 31) goto undefined; u32 w = (u32)b; b = SHIFT(u32, i32, w, kind, n); }
            if (i >> 21 & 1) b = ~b;
            u32 o = i >> 29 & 3;
            u64 r = o == 1 ? a | b : o == 2 ? a ^ b : a & b;
            r = CUT(r);
            if (o == 3) nzcv = (u32)(i >> 31 ? r >> 63 : r >> 31) << 3 | (r == 0) << 2;
            SET(D, r);
            break;
        }
        case ADD: SET(D, x[N] + (x[M] << (i >> 10 & 63))); break;
        case SUB: SET(D, x[N] - (x[M] << (i >> 10 & 63))); break;
        case ADDW: if (i >> 15 & 1) goto undefined; SET(D, (u32)(x[N] + (x[M] << (i >> 10 & 31)))); break;
        case SUBW: if (i >> 15 & 1) goto undefined; SET(D, (u32)(x[N] - (x[M] << (i >> 10 & 31)))); break;
        case CMP: { u64 a = x[N], b = x[M] << (i >> 10 & 63), r = a - b; SUB_FLAGS(u64, i64, a, b, r); SET(D, r); break; }
        case CMPW: { if (i >> 15 & 1) goto undefined; u32 a = (u32)x[N], b = (u32)x[M] << (i >> 10 & 31), r = a - b; SUB_FLAGS(u32, i32, a, b, r); SET(D, r); break; }
        case SUM: {
            u32 kind = i >> 22 & 3, n = i >> 10 & 63;
            if (kind == 3) goto undefined;
            if (i >> 31) {
                u64 a = x[N], b = x[M], r; b = SHIFT(u64, i64, b, kind, n);
                if (i >> 30 & 1) { r = a - b; if (i >> 29 & 1) SUB_FLAGS(u64, i64, a, b, r); } else { r = a + b; if (i >> 29 & 1) ADD_FLAGS(u64, i64, a, b, r); }
                SET(D, r);
            } else {
                if (n > 31) goto undefined;
                u32 a = (u32)x[N], b = (u32)x[M], r; b = SHIFT(u32, i32, b, kind, n);
                if (i >> 30 & 1) { r = a - b; if (i >> 29 & 1) SUB_FLAGS(u32, i32, a, b, r); } else { r = a + b; if (i >> 29 & 1) ADD_FLAGS(u32, i32, a, b, r); }
                SET(D, r);
            }
            break;
        }
#define EXTEND(v, kind) ((kind) == 0 ? (u8)(v) : (kind) == 1 ? (u16)(v) : (kind) == 2 ? (u32)(v) : (kind) == 4 ? (u64)(i64)(i8)(v) : (kind) == 5 ? (u64)(i64)(i16)(v) : (kind) == 6 ? (u64)(i64)(i32)(v) : (v))
        case SUMX: {
            u32 kind = i >> 13 & 7, n = i >> 10 & 7;
            if (n > 4 || i >> 22 & 3) goto undefined;
            u64 a = x[SP(N)], b = x[M], r; b = EXTEND(b, kind) << n;
            if (i >> 31) {
                if (i >> 30 & 1) { r = a - b; if (i >> 29 & 1) SUB_FLAGS(u64, i64, a, b, r); } else { r = a + b; if (i >> 29 & 1) ADD_FLAGS(u64, i64, a, b, r); }
            } else {
                u32 p = (u32)a, q = (u32)b, s;
                if (i >> 30 & 1) { s = p - q; if (i >> 29 & 1) SUB_FLAGS(u32, i32, p, q, s); } else { s = p + q; if (i >> 29 & 1) ADD_FLAGS(u32, i32, p, q, s); }
                r = s;
            }
            if (i >> 29 & 1) SET(D, r); else x[SP(D)] = r;
            break;
        }
        case CARRY: {
            if (i >> 10 & 63) goto undefined;
            u32 c = nzcv >> 1 & 1;
            if (i >> 31) {
                u64 a = x[N], b = i >> 30 & 1 ? ~x[M] : x[M], r = a + b + c;
                if (i >> 29 & 1) nzcv = (u32)(r >> 63) << 3 | (r == 0) << 2 | (c ? r <= a : r < a) << 1 | (u32)((~(a ^ b) & (a ^ r)) >> 63);
                SET(D, r);
            } else {
                u32 a = (u32)x[N], b = (u32)(i >> 30 & 1 ? ~x[M] : x[M]), r = a + b + c;
                if (i >> 29 & 1) nzcv = (r >> 31) << 3 | (r == 0) << 2 | (c ? r <= a : r < a) << 1 | ((~(a ^ b) & (a ^ r)) >> 31);
                SET(D, r);
            }
            break;
        }
        case COMPARE: {
            if (i >> 10 & 1 || i >> 4 & 1) goto undefined;
            if (!(holds[i >> 12 & 15] >> nzcv & 1)) { nzcv = i & 15; break; }
            u64 b = i >> 11 & 1 ? M : x[M];
            if (i >> 31) { u64 a = x[N], r; if (i >> 30 & 1) { r = a - b; SUB_FLAGS(u64, i64, a, b, r); } else { r = a + b; ADD_FLAGS(u64, i64, a, b, r); } }
            else { u32 a = (u32)x[N], c = (u32)b, r; if (i >> 30 & 1) { r = a - c; SUB_FLAGS(u32, i32, a, c, r); } else { r = a + c; ADD_FLAGS(u32, i32, a, c, r); } }
            break;
        }
        case SELECT: {
            if (i >> 11 & 1) goto undefined;
            u64 v;
            if (holds[i >> 12 & 15] >> nzcv & 1) v = x[N];
            else { v = x[M]; if (i >> 30 & 1) v = ~v; v += i >> 10 & 1; }
            SET(D, CUT(v));
            break;
        }
        case TWO: {
            u64 a = x[N], b = x[M], r;
            u32 o = i >> 10 & 63;
            if (!(i >> 31)) { a = (u32)a; b = (u32)b; }
            u32 n = (u32)b & (i >> 31 ? 63 : 31);
            switch (o) {
            case 2: r = b ? a / b : 0; break;
            case 3:
                if (!(i >> 31)) { a = (u64)(i64)(i32)a; b = (u64)(i64)(i32)b; }
                r = !b ? 0 : b == BAD ? 0 - a : (u64)((i64)a / (i64)b);
                break;
            case 8: r = a << n; break;
            case 9: r = a >> n; break;
            case 10: r = i >> 31 ? (u64)((i64)a >> n) : (u64)((i32)a >> n); break;
            case 11: if (i >> 31) r = ROTATE(u64, a, n); else { u32 w = (u32)a; r = ROTATE(u32, w, n); } break;
            default: goto undefined;
            }
            SET(D, CUT(r));
            break;
        }
        case ONE: {
            u64 a = CUT(x[N]), r;
            u32 sf = i >> 31, o = i >> 10 & 63;
            if (M) goto undefined;
            switch (o) {
            case 0: r = reverse_bits(a); if (!sf) r >>= 32; break;
            case 1: r = (a >> 8 & 0x00ff00ff00ff00ffull) | (a & 0x00ff00ff00ff00ffull) << 8; break;
            case 2: r = __builtin_bswap64(a); r = r >> 32 | (sf ? r << 32 : 0); break;
            case 3: if (!sf) goto undefined; r = __builtin_bswap64(a); break;
            case 4: r = (a ? (u64)__builtin_clzll(a) : 64) - (sf ? 0 : 32); break;
            case 5: if (!sf) a = (u64)(i64)(i32)a; a ^= (u64)((i64)a >> 63); r = (a ? (u64)__builtin_clzll(a) : 64) - 1 - (sf ? 0 : 32); break;
            default: goto undefined;
            }
            SET(D, r);
            break;
        }
        case THREE: {
            u32 o = i >> 21 & 7, minus = i >> 15 & 1;
            u64 a = x[N], b = x[M], c = x[A], r;
            if (i >> 29 & 3 || (o && !(i >> 31))) goto undefined;
            if (o == 2 || o == 6) {
                if (minus) goto undefined;
                r = mulh(a, b);
                if (o == 2) r -= ((i64)a < 0 ? b : 0) + ((i64)b < 0 ? a : 0);
                SET(D, r);
                break;
            }
            if (o == 1) { a = (u64)(i64)(i32)a; b = (u64)(i64)(i32)b; } else if (o == 5) { a = (u32)a; b = (u32)b; } else if (o) goto undefined;
            r = minus ? c - a * b : c + a * b;
            SET(D, CUT(r));
            break;
        }
#define FAR_AT(n) (x[SP(N)] + ((u64)(i >> 10 & 4095) << (n)))
        case LDRX: { u64 v; LOAD(U64, FAR_AT(3), v); SET(D, v); break; }
        case LDRW: { u32 v; LOAD(U32, FAR_AT(2), v); SET(D, v); break; }
        case LDRH: { u16 v; LOAD(U16, FAR_AT(1), v); SET(D, v); break; }
        case LDRB: { u8 v; LOAD(u8, FAR_AT(0), v); SET(D, v); break; }
        case STRX: STORE(U64, FAR_AT(3), x[D]); break;
        case STRW: STORE(U32, FAR_AT(2), x[D]); break;
        case STRH: STORE(U16, FAR_AT(1), x[D]); break;
        case STRB: STORE(u8, FAR_AT(0), x[D]); break;
        case LDPX: case STPX: {
            u64 b = x[SP(N)], off = (u64)(i64)((i32)(i << 10) >> 25 << 3), a = (i >> 23 & 3) == 1 ? b : b + off;
            Entry *e;
            if (S->op[i >> 21] == LDPX) {
                u64 p, q;
                if (HIT(r, a, 16)) { U64 *m = (U64 *)(e->page + (uptr)a); p = m[0]; q = m[1]; }
                else { LOAD(U64, a, p); LOAD(U64, a + 8, q); }
                if (i >> 23 & 1) x[SP(N)] = b + off;
                x[D] = p; x[A] = q; x[31] = 0;
            } else {
                u64 p = x[D], q = x[A];
                if (HIT(w, a, 16)) { U64 *m = (U64 *)(e->page + (uptr)a); m[0] = p; m[1] = q; }
                else { STORE(U64, a, p); STORE(U64, a + 8, q); }
                if (i >> 23 & 1) x[SP(N)] = b + off;
            }
            break;
        }
        case PAIR: {
            u32 v = i >> 26 & 1, o = i >> 30, size = v ? 2 + o : 2 + (o >> 1), mode3 = i >> 23 & 3;
            if (o == 3 || (!v && o == 1 && (!(i >> 22 & 1) || !mode3))) goto undefined;
            u64 b = x[SP(N)], off = (u64)((i64)((i32)(i << 10) >> 25) * (1 << size)), a = mode3 == 1 ? b : b + off;
            if (v) {
                V p = { .d = { 0, 0 } }, q = { .d = { 0, 0 } };
                if (i >> 22 & 1) {
                    if (size == 2) { LOAD(U32, a, p.d[0]); LOAD(U32, a + 4, q.d[0]); }
                    else if (size == 3) { LOAD(U64, a, p.d[0]); LOAD(U64, a + 8, q.d[0]); }
                    else { LOAD(U64, a, p.d[0]); LOAD(U64, a + 8, p.d[1]); LOAD(U64, a + 16, q.d[0]); LOAD(U64, a + 24, q.d[1]); }
                    S->v[D] = p; S->v[A] = q;
                } else {
                    p = S->v[D]; q = S->v[A];
                    if (size == 2) { STORE(U32, a, p.s[0]); STORE(U32, a + 4, q.s[0]); }
                    else if (size == 3) { STORE(U64, a, p.d[0]); STORE(U64, a + 8, q.d[0]); }
                    else { STORE(U64, a, p.d[0]); STORE(U64, a + 8, p.d[1]); STORE(U64, a + 16, q.d[0]); STORE(U64, a + 24, q.d[1]); }
                }
            } else if (i >> 22 & 1) {
                u32 p, q;
                LOAD(U32, a, p); LOAD(U32, a + 4, q);
                x[D] = o ? (u64)(i64)(i32)p : p; x[A] = o ? (u64)(i64)(i32)q : q; x[31] = 0;
            } else { STORE(U32, a, x[D]); STORE(U32, a + 4, x[A]); }
            if (mode3 & 1) x[SP(N)] = b + off;
            break;
        }
        // Reszta odczytów i zapisów: najpierw adres, potem wspólny kawałek niżej.
        u64 a, after; u32 to;
        case FAR: {
            u32 v = i >> 26 & 1, size = i >> 30;
            if (v && i >> 23 & 1) { if (size) goto undefined; size = 4; }
            a = FAR_AT(size); to = 33; after = 0;
            goto access;
        }
        case NEAR: {
            u64 b = x[SP(N)], off = (u64)(i64)((i32)(i << 11) >> 23);
            u32 how = i >> 10 & 3;
            if (how == 2 || ((i >> 24 & 63) == 25 && how)) goto undefined;
            a = how == 1 ? b : b + off; after = b + off; to = how ? SP(N) : 33;
            goto access;
        }
        case SHARED: {
            u32 size = i >> 30, how = i >> 10 & 3;
            if (how == 2) {
                u32 v = i >> 26 & 1, kind = i >> 13 & 7;
                if (!(kind & 2)) goto undefined;
                if (v && i >> 23 & 1) { if (size) goto undefined; size = 4; }
                u64 b = x[M];
                a = x[SP(N)] + (EXTEND(b, kind) << (i >> 12 & 1 ? size : 0)); to = 33; after = 0;
                goto access;
            }
            if (how || i >> 26 & 1) goto undefined;
            a = x[SP(N)];
            u64 old, b = x[M], r;
            if (size == 3) LOAD(U64, a, old); else if (size == 2) LOAD(U32, a, old); else if (size == 1) LOAD(U16, a, old); else LOAD(u8, a, old);
            u32 o = i >> 12 & 15, bits = 64 - (8u << size);
            if (o == 12) { if (M != 31 || (i >> 22 & 3) != 2) goto undefined; SET(D, old); break; }    // ldapr
            switch (o) {
            case 0: r = old + b; break;
            case 1: r = old & ~b; break;
            case 2: r = old ^ b; break;
            case 3: r = old | b; break;
            case 4: r = (i64)(old << bits) > (i64)(b << bits) ? old : b; break;
            case 5: r = (i64)(old << bits) < (i64)(b << bits) ? old : b; break;
            case 6: r = old << bits > b << bits ? old : b; break;
            case 7: r = old << bits < b << bits ? old : b; break;
            case 8: r = b; break;
            default: goto undefined;
            }
            if (size == 3) STORE(U64, a, r); else if (size == 2) STORE(U32, a, r); else if (size == 1) STORE(U16, a, r); else STORE(u8, a, r);
            SET(D, old);
            break;
        }
        access:
            switch (((i >> 24 & 63) != 25 ? i >> 26 & 1 : 0) << 4 | (i >> 30) << 2 | (i >> 22 & 3)) {
#define READ(type, wide) { type v; LOAD(type, a, v); x[to] = after; SET(D, wide); break; }
#define WRITE(type) { STORE(type, a, x[D]); x[to] = after; break; }
            case 0: WRITE(u8)
            case 1: READ(u8, v)
            case 2: READ(u8, (u64)(i64)(i8)v)
            case 3: READ(u8, (u32)(i32)(i8)v)
            case 4: WRITE(U16)
            case 5: READ(U16, v)
            case 6: READ(U16, (u64)(i64)(i16)v)
            case 7: READ(U16, (u32)(i32)(i16)v)
            case 8: WRITE(U32)
            case 9: READ(U32, v)
            case 10: READ(U32, (u64)(i64)(i32)v)
            case 12: WRITE(U64)
            case 13: READ(U64, v)
            case 14: if (to != 33 || (i >> 24 & 63) == 25) goto undefined; break;     // podpowiedź, że te dane się przydadzą
#define READ_V(type) { type v; LOAD(type, a, v); S->v[D].d[0] = v; S->v[D].d[1] = 0; x[to] = after; break; }
#define WRITE_V(type) { STORE(type, a, S->v[D].d[0]); x[to] = after; break; }
            case 16: WRITE_V(u8)
            case 17: READ_V(u8)
            case 18: STORE(U64, a, S->v[D].d[0]); STORE(U64, a + 8, S->v[D].d[1]); x[to] = after; break;
            case 19: { u64 p, q; LOAD(U64, a, p); LOAD(U64, a + 8, q); S->v[D].d[0] = p; S->v[D].d[1] = q; x[to] = after; break; }
            case 20: WRITE_V(U16)
            case 21: READ_V(U16)
            case 24: WRITE_V(U32)
            case 25: READ_V(U32)
            case 28: WRITE_V(U64)
            case 29: READ_V(U64)
            default: goto undefined;
            }
            break;
        case LITERAL: {
            u64 at = NEAR_TO(19, 5);
            switch (i >> 26 & 1 ? 4 + (i >> 30) : i >> 30) {
            case 0: { u32 v; LOAD(U32, at, v); SET(D, v); break; }
            case 1: { u64 v; LOAD(U64, at, v); SET(D, v); break; }
            case 2: { u32 v; LOAD(U32, at, v); SET(D, (u64)(i64)(i32)v); break; }
            case 3: break;
            case 4: { u32 v; LOAD(U32, at, v); S->v[D].d[0] = v; S->v[D].d[1] = 0; break; }
            case 5: { u64 v; LOAD(U64, at, v); S->v[D].d[0] = v; S->v[D].d[1] = 0; break; }
            case 6: { u64 p, q; LOAD(U64, at, p); LOAD(U64, at + 8, q); S->v[D].d[0] = p; S->v[D].d[1] = q; break; }
            default: goto undefined;
            }
            break;
        }
        // Jest jeden procesor, a przerwanie zawsze przechodzi przez jądro. Dlatego zwykły odczyt i zapis wystarczą, a stxr zawsze się udaje.
        case ORDERED: {
            u32 size = i >> 30, o = i >> 21 & 7, load = o >> 1 & 1;
            u64 at = x[SP(N)], old;
            if (o & 1 && !(o & 4)) goto undefined;      // casp, ldxp i stxp: nic ich tu nie używa
            if (o == 5 || o == 7 || load) { if (size == 3) LOAD(U64, at, old); else if (size == 2) LOAD(U32, at, old); else if (size == 1) LOAD(U16, at, old); else LOAD(u8, at, old); }
            if (o == 5 || o == 7) {             // cas
                u64 want = x[M], v = x[D];
                if (A != 31) goto undefined;
                if (size < 3) want &= low(8u << size);
                if (old == want) { if (size == 3) STORE(U64, at, v); else if (size == 2) STORE(U32, at, v); else if (size == 1) STORE(U16, at, v); else STORE(u8, at, v); }
                SET(M, old);
            } else if (load) SET(D, old);
            else {
                u64 v = x[D];
                if (size == 3) STORE(U64, at, v); else if (size == 2) STORE(U32, at, v); else if (size == 1) STORE(U16, at, v); else STORE(u8, at, v);
                if (!(o & 4)) SET(M, 0);
            }
            break;
        }
        case MANY: {
            u64 at = x[SP(N)];
            u32 n = simd_plan(i);
            if (!n) goto undefined;
            if (i >> 22 & 1) {
                for (u32 k = 0; k < n; k++) { u8 v; LOAD(u8, at + k, v); S->bytes[k] = v; }
                simd_loaded(i);
            } else {
                simd_stored(i);
                for (u32 k = 0; k < n; k++) STORE(u8, at + k, S->bytes[k]);
            }
            if (i >> 23 & 1) x[SP(N)] = at + (M == 31 ? n : x[M]);
            break;
        }
        case SIMD: if (!simd(i, &nzcv)) goto undefined; break;
        default: goto undefined;
        }
        ip++;
        if (!((uptr)ip & 4095)) { target = page + 4096; goto fetch; }
        continue;
    data:
        S->nzcv = nzcv;
        interrupt(PC, 0, (mode ? 0x24ull : 0x25ull) << 26 | 1 << 25 | S->got);
        mode = 0; target = S->pc;
        goto fetch;
    undefined:
        S->nzcv = nzcv;
        interrupt(PC, 0, 1 << 25);
        mode = 0; target = S->pc;
        goto fetch;
    }
}

// ---------- dla strony ----------
static void reset(u64 pc, u64 x0, u64 x1) {
    for (u32 i = 0; i < 2048; i++) S->op[i] = classify(i << 21);
    for (u32 i = 0; i < 8192; i++) S->masks[i] = expand(i);
    S->pc = pc; S->x[0] = x0; S->x[1] = x1;
    S->mode = 0; S->daif = 0x3c0;
    flush_all();
}
