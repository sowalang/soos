// Jądro soos: sprzęt, konsola, skrzynka na paczki i programy w osobnej pamięci.
// W asemblerze Apple średnik zaczyna komentarz, więc instrukcje dzieli \n.
// UART PL011, zegar PL031 i wyłączanie przez PSCI mają te same adresy co w maszynie `virt` z QEMU. Losowości, skrzynki i TIMER tam nie ma.
#include "library.h"

#define UART 0x09000000UL
#define RTC 0x09010000UL
#define ENTROPY 0x09080000UL
#define MAILBOX 0x090A0000UL
#define TIMER 0x090B0000UL
#define RAM 0x40000000UL
#define RAM_END (RAM + 0x20000000UL)
// Pamięć: jądro, paczka, zlecenie od soos, sterta soos, programy, stos soos.
#define MAIL ((u8 *)(RAM + 0x01000000UL))
#define ORDER ((u8 *)(RAM + 0x02000000UL))
#define ORDER_SIZE 0x01400000UL
#define HEAP (RAM + 0x04000000UL)
#define SLOTS (RAM + 0x10000000UL)
#define SLOT_SIZE 0x03000000UL
#define STACK 0x04000000UL
u64 stack_top = RAM_END;
u64 heap = HEAP, heap_start = HEAP, heap_end = SLOTS, stack_end = RAM_END, stack_size = STACK;

static inline u32 in(u64 a) { u32 v; __asm__ volatile("ldr %w0, [%1]" : "=r"(v) : "r"(a)); return v; }
static inline void out(u64 a, u32 v) { __asm__ volatile("str %w0, [%1]" : : "r"(v), "r"(a)); }

static void put_char(u8 c) {
    while (in(UART + 0x18) & 0x20) {}
    out(UART, c);
}
static void put_text(const char *s) { while (*s) { if (*s == '\n') put_char('\r'); put_char((u8)*s++); } }
static void put_hex(u64 x) { for (int i = 60; i >= 0; i -= 4) put_char("0123456789abcdef"[(x >> i) & 15]); }
static void put_number(u64 x) { if (x > 9) put_number(x / 10); put_char((u8)('0' + x % 10)); }

__attribute__((noreturn)) static void power_off(int code) {
    register u64 x0 __asm__("x0") = 0x84000008UL;
    register u64 x1 __asm__("x1") = (u64)code;
    __asm__ volatile("hvc #0" : : "r"(x0), "r"(x1));
    for (;;) __asm__ volatile("wfi");
}

__attribute__((noreturn)) void fault(u64 esr, u64 elr, u64 far) {
    put_text("\nsoos: wyjątek procesora esr="); put_hex(esr);
    put_text(" elr="); put_hex(elr);
    put_text(" far="); put_hex(far); put_text("\n");
    power_off(70);
}

// ---------- pamięć jądra ----------
#define NORMAL ((1UL << 10) | (3UL << 8) | (1UL << 2))
#define NOT_USER (1UL << 54)      // program nie wykona tego kodu
#define NOT_KERNEL (1UL << 53)    // jądro nie wykona tego kodu
// Tablica pierwszego poziomu: każdy wpis to 1 GB pod tym samym adresem. 0 to urządzenia, 1 to pamięć, 4 to soos.
__attribute__((aligned(4096))) static u64 table[512];
static void use_table(const u64 *t) {
    __asm__ volatile("dsb ish\nmsr ttbr0_el1, %0\nisb\ntlbi vmalle1\ndsb nsh\nisb" : : "r"(t) : "memory");
}
void mmu_on(void) {
    table[0] = 0x00000000UL | (1UL << 10) | NOT_USER | NOT_KERNEL | 1;
    table[1] = 0x40000000UL | NORMAL | NOT_USER | 1;
    table[4] = 0x100000000UL | NORMAL | NOT_USER | 1;
    u64 mair = 0xff00UL;
    u64 tcr = 25UL | (1UL << 8) | (1UL << 10) | (3UL << 12) | (1UL << 23) | (1UL << 32);
    __asm__ volatile("msr mair_el1, %0\nmsr tcr_el1, %1\nisb" : : "r"(mair), "r"(tcr));
    use_table(table);
    u64 s;
    __asm__ volatile("mrs %0, sctlr_el1" : "=r"(s));
    s |= (1UL << 0) | (1UL << 2) | (1UL << 12);
    // Program nie może wyłączyć przerwań (9), czyścić pamięci podręcznej (14, 15, 26) ani usypiać procesora (16).
    s &= ~((1UL << 9) | (1UL << 14) | (1UL << 15) | (1UL << 16) | (1UL << 26));
    __asm__ volatile("msr sctlr_el1, %0\nmsr cntkctl_el1, xzr\nisb" : : "r"(s) : "memory");
}

// ---------- programy ----------
// Każdy program ma własną tablicę stron: swój kod tylko do czytania, swoją stertę i stos, a poza tym nic.
#define CODE 0x100000000UL
#define CODE_SIZE 0x400000UL
#define LIBRARY 0x110000000UL
#define LIBRARY_SIZE 0x200000UL
#define APP_HEAP 0x120000000UL
#define APP_STACK 0x130000000UL
#define BLOCK 0x200000UL

typedef struct { u64 x[31], sp, pc, pstate, q[64], fpcr, fpsr; } Context;   // kolejność zna start.s
typedef struct { Context c; char name[32]; int running; u64 wake, base; u8 text[200]; u32 text_len; u8 last; } App;
__attribute__((aligned(16))) static App apps[4];
int enter_app(Context *c);

typedef struct { u64 addr; u32 size, room, exec, zero; } Region;
typedef struct { char magic[4]; u32 count; u64 begin, main; Region regions[8]; } Image;

static void fill_u64(u64 *p, u64 n) { for (u64 i = 0; i < n; i++) { p[i] = 0; __asm__ volatile("" : : : "memory"); } }

// Miejsce w pamięci na kawałek programu albo 0, gdy adres jest zły.
static u64 place(App *a, u64 addr, u64 room) {
    if (addr >= CODE && room <= CODE_SIZE && addr - CODE <= CODE_SIZE - room) return a->base + BLOCK + (addr - CODE);
    if (addr >= LIBRARY && room <= LIBRARY_SIZE && addr - LIBRARY <= LIBRARY_SIZE - room) return a->base + 3 * BLOCK + (addr - LIBRARY);
    return 0;
}

static int image_ok(const Image *m, u64 len) {
    if (len < sizeof *m || memcmp(m->magic, "SOOS", 4) || m->count == 0 || m->count > 8) return 0;
    App probe = { .base = SLOTS };
    u64 at = sizeof *m;
    for (u32 i = 0; i < m->count; i++) {
        Region r = m->regions[i];
        if (r.addr % 4096 || r.room == 0 || r.size > r.room || r.size > len - at || !place(&probe, r.addr, r.room)) return 0;
        for (u32 j = 0; j < i; j++) {
            Region o = m->regions[j];
            if (r.addr < ((o.addr + o.room + 4095) & ~4095UL) && o.addr < ((r.addr + r.room + 4095) & ~4095UL)) return 0;
        }
        at += r.size;
    }
    return at == len;
}

static void load_app(App *a, const Image *m) {
    fill_u64((u64 *)a->base, 21 * BLOCK / 8);
    memset(&a->c, 0, sizeof a->c);
    u64 *top = (u64 *)a->base, *middle = top + 512, *code = top + 1024, *library = top + 2048;
    u64 user = NORMAL | NOT_KERNEL | (1UL << 6);
    top[0] = table[0]; top[1] = table[1]; top[4] = (u64)middle | 3;
    middle[0] = (u64)code | 3; middle[1] = (u64)(code + 512) | 3;
    middle[(LIBRARY - CODE) / BLOCK] = (u64)library | 3;
    for (u64 i = 0; i < 16; i++) middle[(APP_HEAP - CODE) / BLOCK + i] = (a->base + (4 + i) * BLOCK) | user | NOT_USER | 1;
    middle[(APP_STACK - CODE) / BLOCK] = (a->base + 20 * BLOCK) | user | NOT_USER | 1;
    const u8 *data = (const u8 *)(m + 1);
    for (u32 i = 0; i < m->count; i++) {
        Region r = m->regions[i];
        u64 to = place(a, r.addr, r.room);
        memcpy((void *)to, data, r.size);
        data += r.size;
        for (u64 k = 0; k < r.room; k += 4096) {
            u64 *pages = r.addr >= LIBRARY ? library : code, n = (r.addr + k - (r.addr >= LIBRARY ? LIBRARY : CODE)) / 4096;
            pages[n] = (to + k) | user | 3 | (r.exec ? 1UL << 7 : NOT_USER);
        }
        for (u64 k = 0; k < r.size; k += 64) __asm__ volatile("dc cvau, %0" : : "r"(to + k));
    }
    __asm__ volatile("dsb ish\nic iallu\ndsb ish\nisb" : : : "memory");
    a->c.x[0] = m->main;
    a->c.pc = m->begin;
    a->c.sp = APP_STACK + BLOCK;
    a->text_len = 0; a->last = 0;
    a->wake = 0;
    a->running = 1;
}

// Ostatni niedokończony wiersz soos, np. "soos> ", i to, co człowiek wpisuje. Wracają na ekran po wierszu programu.
static u8 partial[128], line[4096];
static u64 partial_len, line_at, line_end;
static int server;
static void app_line(App *a) {
    if (!server) put_text("\r\x1b[K");
    put_text(a->name); put_text(" | ");
    for (u32 i = 0; i < a->text_len; i++) put_char(a->text[i]);
    put_text("\n");
    a->text_len = 0;
}
static void back_to_prompt(void) {
    for (u64 i = 0; i < partial_len; i++) put_char(partial[i]);
    for (u64 i = 0; i < line_end; i++) put_char(line[i]);
}
// Znaki sterujące terminalem znikają, bo program mógłby nimi udawać konsolę soos.
static void app_char(App *a, u8 c) {
    u8 last = a->last;
    a->last = c;
    if (c == '\n') { app_line(a); return; }
    if (c < 32 || c == 127 || (c >= 0x80 && c < 0xa0 && (last < 0x80 || last == 0xc2))) c = '?';
    a->text[a->text_len++] = c;
    if (a->text_len == sizeof a->text) app_line(a);
}
static void stop_app(App *a, const char *why, u64 number, int hex) {
    if (a->text_len) app_line(a);
    if (!server) put_text("\r\x1b[K");
    put_text("soos: "); put_text(a->name); put_text(why);
    if (hex) put_hex(number); else put_number(number);
    put_text("\n");
    a->running = 0;
}

static u64 clock_ns(void) {
    u64 c, f;
    __asm__ volatile("isb\nmrs %0, cntvct_el0\nmrs %1, cntfrq_el0" : "=r"(c), "=r"(f));
    return c / f * 1000000000UL + c % f * 1000000000UL / f;
}

// Czyta bajt programu z takimi prawami, jakie ma program. Zły adres daje 0.
static int app_byte(u64 addr, u8 *c) {
    u64 p;
    __asm__ volatile("at s1e0r, %1\nisb\nmrs %0, par_el1" : "=r"(p) : "r"(addr));
    if (p & 1) return 0;
    *c = *(u8 *)((p & 0xfffffffff000UL) | (addr & 4095));
    return 1;
}

static void serve(App *a) {
    u64 esr;
    __asm__ volatile("mrs %0, esr_el1" : "=r"(esr));
    u64 kind = esr >> 26 & 63, *x = a->c.x;
    if (kind == 0x20 || kind == 0x24) {
        u64 far;
        __asm__ volatile("mrs %0, far_el1" : "=r"(far));
        stop_app(a, " zatrzymany: sięgnął po cudzą pamięć pod adresem ", far, 1);
    } else if (kind != 0x15) stop_app(a, " zatrzymany: niedozwolona instrukcja pod adresem ", a->c.pc, 1);
    else if (x[8] == 0) stop_app(a, " skończył z kodem ", x[0] & 255, 0);
    else if (x[8] == 1) {
        u8 c;
        for (u64 i = 0; i < x[1] && i < 1024; i++) {
            if (!app_byte(x[0] + i, &c)) { stop_app(a, " zatrzymany: zły adres tekstu ", x[0] + i, 1); return; }
            app_char(a, c);
        }
    } else if (x[8] == 2) { x[0] = clock_ns(); x[1] = in(RTC); }
    else if (x[8] == 3) x[0] = in(ENTROPY);
    else if (x[8] == 4) a->wake = clock_ns() + (x[0] < 1UL << 60 ? x[0] : 1UL << 60);
    else stop_app(a, " zatrzymany: nieznane wywołanie ", x[8], 0);
}

// Każdy działający program dostaje 10 ms. Zegar przerywa go, nawet gdy kręci się w pętli. Zwraca 0, gdy żaden nie ma nic do zrobienia.
static int run_apps(void) {
    int any = 0;
    for (int i = 0; i < 4; i++) {
        App *a = &apps[i];
        if (!a->running || a->wake > clock_ns()) continue;
        any = 1;
        u32 before = a->text_len;
        u64 f, state;
        __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(f));
        __asm__ volatile("msr cntv_tval_el0, %0\nmsr cntv_ctl_el0, %1\nisb" : : "r"(f / 100), "r"(1UL));
        out(TIMER, 1);
        use_table((u64 *)a->base);
        int shown = 0;
        while (a->running) {
            __asm__ volatile("isb\nmrs %0, cntv_ctl_el0" : "=r"(state));
            if (state & 4 || a->wake > clock_ns()) break;
            if (enter_app(&a->c)) break;
            serve(a);
            if (a->text_len < before || !a->running) shown = 1;
            before = a->text_len;
        }
        __asm__ volatile("msr cntv_ctl_el0, xzr\nisb");
        use_table(table);
        if (shown && !server) back_to_prompt();
    }
    return any;
}

// ---------- zlecenia od soos ----------
static u64 order_len;
static int digit(u8 c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }
static int same(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }

// "start NAZWA PROGRAM", a program jest w zapisie szesnastkowym. Nowa wersja zajmuje miejsce starej.
static void start_app(u8 *s, u64 n) {
    char name[32];
    u64 i = 0, len = 0;
    while (i < n && i < 31 && s[i] != ' ') { name[i] = (char)s[i]; i++; }
    name[i] = 0;
    if (i == 0 || i == n || s[i] != ' ') return;
    Image *m = (Image *)ORDER;
    for (i++; i + 1 < n; i += 2) ORDER[len++] = (u8)(digit(s[i]) << 4 | digit(s[i + 1]));
    if (!image_ok(m, len)) { put_text("soos: "); put_text(name); put_text(" to nie jest program, nic nie uruchamiam\n"); return; }
    App *to = 0;
    for (int k = 3; k >= 0; k--) if (!apps[k].running) to = &apps[k];
    for (int k = 0; k < 4; k++) if (apps[k].running && same(apps[k].name, name)) to = &apps[k];
    if (!to) { put_text("soos: działają już cztery programy, więcej się nie zmieści\n"); return; }
    to->base = SLOTS + (u64)(to - apps) * SLOT_SIZE;
    memcpy(to->name, name, sizeof name);
    load_app(to, m);
}
static void run_order(void) {
    if (order_len > 6 && !memcmp(ORDER, "start ", 6)) start_app(ORDER + 6, order_len - 6);
    else { for (u64 i = 0; i < order_len; i++) put_char(ORDER[i]); put_text("\n"); }
    order_len = 0;
}

void sys_write(int fd, const u8 *b, u64 n) {
    for (u64 i = 0; i < n; i++) {
        u8 c = b[i];
        if (fd == 2) {
            if (c == '\n') run_order();
            else if (order_len < ORDER_SIZE) ORDER[order_len++] = c;
            continue;
        }
        if (c == '\n') { put_char('\r'); partial_len = 0; }
        else if (partial_len < sizeof partial) partial[partial_len++] = c;
        put_char(c);
    }
}

// ---------- klawiatura i skrzynka ----------
static u64 mail_size, mail_at;
// Wiersz z klawiatury: pokazuje znaki i kasuje Backspace. Zwraca 1, gdy wiersz jest gotowy.
static int edit(int c) {
    if (c == 127 || c == 8) {
        if (line_end == 0) return 0;
        while (line_end > 1 && (line[line_end - 1] & 0xc0) == 0x80) line_end--;
        line_end--;
        put_text("\b \b");
        return 0;
    }
    if (c == '\r') c = '\n';
    if ((c < 32 && c != '\n') || (line_end == sizeof line - 1 && c != '\n')) return 0;
    line[line_end++] = (u8)c;
    if (c == '\n') { put_text("\n"); partial_len = 0; return 1; }
    put_char((u8)c);
    return 0;
}
i64 sys_read(void *b, u64 n) {
    u8 *to = b;
    u64 k = 0;
    if (!mail_size && line_at == line_end) {
        line_at = line_end = 0;
        for (;;) {
            if (line_end == 0 && (mail_size = in(MAILBOX))) {
                out(MAILBOX + 8, (u32)(u64)MAIL);
                mail_at = 0;
                if (!server) put_text("\r\x1b[K");
                break;
            }
            // Na serwerze jądro w ogóle nie czyta klawiatury.
            if (!server && !(in(UART + 0x18) & 0x10)) {
                int c = (int)(in(UART) & 255);
                if (c == 4 && line_end == 0) return 0;
                if (edit(c)) break;
                continue;
            }
            if (!run_apps()) __asm__ volatile("wfi");
        }
    }
    // Paczka to dla soos wiersz "package" z treścią w zapisie szesnastkowym.
    while (mail_size && k < n) {
        u64 end = 8 + mail_size * 2;
        if (mail_at < 8) to[k++] = (u8)"package "[mail_at];
        else if (mail_at < end) { u8 c = MAIL[(mail_at - 8) / 2]; to[k++] = (u8)"0123456789abcdef"[mail_at % 2 ? c & 15 : c >> 4]; }
        else { to[k++] = '\n'; mail_size = 0; break; }
        mail_at++;
    }
    while (k < n && line_at < line_end) to[k++] = line[line_at++];
    return (i64)k;
}

void sys_sleep(u64 ns) { u64 end = clock_ns() + ns; while (clock_ns() < end) run_apps(); }
void sys_time(u64 *ns, u64 *unix_time) { *ns = clock_ns(); *unix_time = in(RTC); }
// Gdy tego urządzenia nie ma, procesor zgłasza wyjątek i system staje: udawana losowość byłaby dziurą.
u32 sys_random(void) { return in(ENTROPY); }
void sys_exit(int code) { if (order_len) run_order(); power_off(code); }

// entry: main programu w Sowie, key: klucz publiczny, gdy maszyna startuje jako serwer, albo 0.
void kmain(int (*entry)(int, char **), char *key) {
    argv_[0] = "soos"; argc_ = 1;
    if (key) { server = 1; argv_[argc_++] = "server"; argv_[argc_++] = key; }
    sys_exit(entry(argc_, argv_));
}
