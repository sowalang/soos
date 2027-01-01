// Rozwijanie stosu: błąd w jednym żądaniu kończy to żądanie odpowiedzią 500, a nie cały serwer.
// Tablice napisał kompilator i linker programu: __unwind_info to krótki zapis, a __eh_frame to DWARF dla reszty funkcji.
#include "library.h"

typedef struct { u64 x[31], sp, pc, d[8]; } Regs;             // kolejność zna app.s
typedef struct { u64 start, end, lsda, personality, fde; u32 how; } Function;
typedef struct { Regs r; Function f; } Frame;
typedef struct { u64 kind; void (*cleanup)(int, void *); u64 stop, mark; } Exception;
typedef int (*Personality)(int, int, u64, Exception *, Frame *);
__attribute__((noreturn)) void unwind_install(Regs *r);   // w app.s

const u8 *program_section(const char *name, u64 *size) {
    const u8 *p = (const u8 *)0x100000000UL + 32;
    u64 n = strlen(name);
    for (u32 left = *(const u32 *)(0x100000000UL + 16); left; left--, p += *(const u32 *)(p + 4)) {
        if (*(const u32 *)p != 25) continue;
        for (u32 i = 0; i < *(const u32 *)(p + 64); i++) {
            const u8 *s = p + 72 + i * 80;
            if (memcmp(s, name, n) || (n < 16 && s[n])) continue;
            *size = *(const u64 *)(s + 40);
            return (const u8 *)*(const u64 *)(s + 32);
        }
    }
    *size = 0;
    return 0;
}

static u32 at32(const u8 *p) { u32 v; memcpy(&v, p, 4); return v; }
static u64 at64(const u8 *p) { u64 v; memcpy(&v, p, 8); return v; }
static u32 at16(const u8 *p) { return (u32)p[0] | (u32)p[1] << 8; }
static u64 uleb(const u8 **p) { u64 v = 0; for (int s = 0;; s += 7) { u8 b = *(*p)++; if (s < 64) v |= (u64)(b & 127) << s; if (b < 128) return v; } }
static i64 sleb(const u8 **p) { u64 v = 0; for (int s = 0;;) { u8 b = *(*p)++; if (s < 64) v |= (u64)(b & 127) << s; s += 7; if (b < 128) return s < 64 && b & 64 ? (i64)(v | ~0UL << s) : (i64)v; } }
// Adres zapisany według bajtu `how`: format, względem czego i czy pod nim leży dopiero właściwy adres.
static u64 pointer(const u8 **p, u8 how) {
    u64 from = (u64)*p, v;
    if (how == 255) return 0;
    switch (how & 15) {
        case 0: case 4: case 12: v = at64(*p); *p += 8; break;
        case 3: v = at32(*p); *p += 4; break;
        case 11: v = (u64)(i64)(int)at32(*p); *p += 4; break;
        default: return 0;
    }
    if (v && (how & 0x70) == 0x10) v += from;
    return v && how & 128 ? at64((const u8 *)v) : v;
}

// ---------- DWARF ----------
typedef struct { const u8 *code, *code_end, *more, *more_end; u64 code_align; i64 data_align; u32 back; } Cfi;
static int read_fde(const u8 *fde, Cfi *c, Function *f) {
    u32 n = at32(fde), to_cie = at32(fde + 4);
    if (!n || n == ~0u || !to_cie) return 0;
    const u8 *cie = fde + 4 - to_cie, *p = cie + 8, *names;
    if (at32(cie + 4)) return 0;
    u8 version = *p++, where = 0, lsda = 255;
    names = p; p += strlen((const char *)names) + 1;
    c->code_align = uleb(&p); c->data_align = sleb(&p);
    c->back = version == 1 ? *p++ : (u32)uleb(&p);
    f->personality = f->lsda = 0;
    c->code = p;
    if (*names == 'z') {
        u64 k = uleb(&p);
        c->code = p + k;
        for (names++; *names; names++) {
            if (*names == 'P') { u8 how = *p++; f->personality = pointer(&p, how); }
            else if (*names == 'L') lsda = *p++;
            else if (*names == 'R') where = *p++;
            else return 0;
        }
    }
    c->code_end = cie + 4 + at32(cie);
    p = fde + 8;
    f->start = pointer(&p, where);
    f->end = f->start + pointer(&p, where & 15);
    u64 k = uleb(&p);
    c->more = p + k;
    c->more_end = fde + 4 + n;
    if (lsda != 255 && k) f->lsda = pointer(&p, lsda);
    return 1;
}
typedef struct { i64 at[80]; u8 saved[80]; u32 base; i64 offset; } Rules;
static int run_cfi(const u8 *p, const u8 *end, const Cfi *c, u64 left, Rules *r, const Rules *first) {
    static Rules kept[4];
    int depth = 0;
    while (p < end) {
        u8 op = *p++, low = op & 63;
        u64 reg = 0, step = 0;
        i64 value = 0;
        int set = 0;
        switch (op >> 6 ? op & 0xc0 : op) {
            case 0x40: step = low; break;
            case 0x80: reg = low; value = (i64)uleb(&p) * c->data_align; set = 1; break;
            case 0xc0: reg = low; set = 2; break;
            case 0: case 0x2d: break;
            case 2: step = *p++; break;
            case 3: step = at16(p); p += 2; break;
            case 4: step = at32(p); p += 4; break;
            case 5: reg = uleb(&p); value = (i64)uleb(&p) * c->data_align; set = 1; break;
            case 6: reg = uleb(&p); set = 2; break;
            case 7: case 8: reg = uleb(&p); set = 3; break;
            case 10: if (depth == 4) return 0; kept[depth++] = *r; break;
            case 11: if (!depth) return 0; *r = kept[--depth]; break;
            case 12: r->base = (u32)uleb(&p); r->offset = (i64)uleb(&p); break;
            case 13: r->base = (u32)uleb(&p); break;
            case 14: r->offset = (i64)uleb(&p); break;
            case 0x2e: uleb(&p); break;
            default: return 0;
        }
        step *= c->code_align;
        if (step > left) return 1;   // dalsze zasady dotyczą późniejszych instrukcji
        left -= step;
        if (set && reg >= 80) return 0;
        if (set == 1) { r->at[reg] = value; r->saved[reg] = 1; }
        if (set == 2) { r->at[reg] = first->at[reg]; r->saved[reg] = first->saved[reg]; }
        if (set == 3) r->saved[reg] = 0;
    }
    return 1;
}
static int step_dwarf(Frame *f) {
    static Rules first, r;
    Cfi c;
    Function info;
    if (!read_fde((const u8 *)f->f.fde, &c, &info)) return 0;
    memset(&first, 0, sizeof first);
    if (!run_cfi(c.code, c.code_end, &c, ~0UL, &first, &first)) return 0;
    r = first;
    if (!run_cfi(c.more, c.more_end, &c, f->r.pc - 1 - info.start, &r, &first)) return 0;
    if (r.base > 31 || c.back != 30) return 0;
    u64 cfa = (r.base == 31 ? f->r.sp : f->r.x[r.base]) + (u64)r.offset;
    for (int i = 0; i < 31; i++) if (r.saved[i]) f->r.x[i] = at64((const u8 *)(cfa + (u64)r.at[i]));
    for (int i = 0; i < 8; i++) if (r.saved[72 + i]) f->r.d[i] = at64((const u8 *)(cfa + (u64)r.at[72 + i]));
    f->r.sp = cfa;
    f->r.pc = f->r.x[30];
    return 1;
}

// ---------- __unwind_info ----------
static int find_function(Frame *frame) {
    static const u8 *info, *eh;
    static u64 info_size, eh_size;
    if (!info) { info = program_section("__unwind_info", &info_size); eh = program_section("__eh_frame", &eh_size); }
    u64 pc = frame->r.pc - 1;   // adres powrotu może już należeć do następnej funkcji
    if (!info || pc < 0x100000000UL || pc - 0x100000000UL > 0xffffffffUL) return 0;
    u32 at = (u32)(pc - 0x100000000UL), common = at32(info + 4), commons = at32(info + 8), people = at32(info + 12), index = at32(info + 20), count = at32(info + 24), i = 0;
    while (i + 1 < count && at32(info + index + 12 * (i + 1)) <= at) i++;
    const u8 *e = info + index + 12 * i;
    if (i + 1 >= count || at < at32(e) || !at32(e + 4)) return 0;
    const u8 *page = info + at32(e + 4);
    u32 kind = at32(page), list = at16(page + 4), n = at16(page + 6), start = 0, end = at32(e + 12), how = 0, found = 0;
    for (u32 k = 0; k < n; k++) {
        const u8 *q = page + list + k * (kind == 2 ? 8 : 4);
        u32 from = kind == 2 ? at32(q) : at32(e) + (at32(q) & 0xffffff);
        if (from > at) { end = from; break; }
        u32 code = at32(q) >> 24;
        start = from; found = 1;
        how = kind == 2 ? at32(q + 4) : code < commons ? at32(info + common + 4 * code) : at32(page + at16(page + 8) + 4 * (code - commons));
    }
    Function *f = &frame->f;
    *f = (Function){ .start = 0x100000000UL + start, .end = 0x100000000UL + end, .how = how };
    if (!found || !(how & 0x0f000000)) return 0;
    if ((how & 0x0f000000) == 0x03000000) {
        Cfi c;
        if (!eh || (how & 0xffffff) >= eh_size) return 0;
        f->fde = (u64)eh + (how & 0xffffff);
        return read_fde((const u8 *)f->fde, &c, f);
    }
    u32 who = how >> 28 & 3;
    if (who) f->personality = at64((const u8 *)0x100000000UL + at32(info + people + 4 * (who - 1)));
    if (how & 0x40000000)
        for (const u8 *l = info + at32(e + 8); l < info + at32(e + 20); l += 8) if (at32(l) == start) f->lsda = 0x100000000UL + at32(l + 4);
    return 1;
}
// Z funkcji do tej, która ją wywołała.
static int step(Frame *frame) {
    Regs *r = &frame->r;
    u32 how = frame->f.how, kind = how & 0x0f000000;
    if (kind == 0x03000000) return step_dwarf(frame);
    if (kind != 0x04000000 && kind != 0x02000000) return 0;
    u64 at = kind == 0x04000000 ? r->x[29] - 8 : r->sp + (how >> 12 & 0xfff) * 16 - 8;
    for (int i = 0; i < 9; i++) {
        static const u32 bits[9] = { 1, 2, 4, 8, 16, 0x100, 0x200, 0x400, 0x800 };
        if (!(how & bits[i])) continue;
        u64 *to = i < 5 ? &r->x[19 + 2 * i] : &r->d[2 * (i - 5)];
        to[0] = at64((const u8 *)at); to[1] = at64((const u8 *)(at - 8));
        at -= 16;
    }
    if (kind == 0x04000000) { u64 fp = r->x[29]; r->sp = fp + 16; r->x[30] = at64((const u8 *)(fp + 8)); r->x[29] = at64((const u8 *)fp); }
    else r->sp += (how >> 12 & 0xfff) * 16;
    r->pc = r->x[30];
    return 1;
}

// ---------- to, co woła Rust ----------
// Najpierw szuka, kto złapie błąd, a potem idzie drugi raz i po drodze sprząta.
static void clean(Exception *e, Regs *r) {
    Frame f = { .r = *r };
    while (find_function(&f)) {
        if (f.f.personality) {
            int last = f.r.sp == e->mark;
            if (((Personality)f.f.personality)(1, last ? 6 : 2, e->kind, e, &f) == 7) unwind_install(&f.r);
            if (last) break;
        }
        if (!step(&f)) break;
    }
}
int unwind_raise(Exception *e, Regs *r) {
    Frame f = { .r = *r };
    while (find_function(&f)) {
        if (f.f.personality && ((Personality)f.f.personality)(1, 1, e->kind, e, &f) == 6) { e->stop = 0; e->mark = f.r.sp; clean(e, r); return 2; }
        if (!step(&f)) return 3;
    }
    return 5;
}
__attribute__((noreturn)) void unwind_resume(Exception *e, Regs *r) { clean(e, r); sys_exit(134); }
void _Unwind_DeleteException(Exception *e) { if (e->cleanup) e->cleanup(1, e); }
u64 _Unwind_GetIP(Frame *f) { return f->r.pc; }
u64 _Unwind_GetIPInfo(Frame *f, int *before) { *before = 0; return f->r.pc; }
u64 _Unwind_GetLanguageSpecificData(Frame *f) { return f->f.lsda; }
u64 _Unwind_GetRegionStart(Frame *f) { return f->f.start; }
u64 _Unwind_GetDataRelBase(Frame *f) { return 0; }
u64 _Unwind_GetTextRelBase(Frame *f) { return 0; }
void _Unwind_SetGR(Frame *f, int i, u64 v) { if (i < 31) f->r.x[i] = v; }
void _Unwind_SetIP(Frame *f, u64 v) { f->r.pc = v; }
int _Unwind_Backtrace(void *f, void *x) { return 5; }
