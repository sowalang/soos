// Jądro soos: konsola, paczki, sieć i programy w osobnej pamięci. Sprzęt jest w plikach hw_.
// W asemblerze Apple średnik zaczyna komentarz, więc instrukcje dzieli \n.
#include "hw.h"
#include "data.h"

u64 stack_top = RAM + RAM_SIZE;
u64 heap = HEAP, heap_start = HEAP, heap_end = (u64)PIPES, stack_end = RAM + RAM_SIZE, stack_size = STACK;

void put_text(const char *s) { while (*s) { if (*s == '\n') hw_put('\r'); hw_put((u8)*s++); } }
void put_hex(u64 x) { for (int i = 60; i >= 0; i -= 4) hw_put("0123456789abcdef"[(x >> i) & 15]); }
static void put_number(u64 x) { if (x > 9) put_number(x / 10); hw_put((u8)('0' + x % 10)); }

__attribute__((noreturn)) void fault(u64 esr, u64 elr, u64 far) {
    put_text("\nsoos: wyjątek procesora esr="); put_hex(esr);
    put_text(" elr="); put_hex(elr);
    put_text(" far="); put_hex(far); put_text("\n");
    hw_off(70);
}

__attribute__((aligned(4096))) u64 table[512];
void use_table(const u64 *t) {
    __asm__ volatile("dsb ish\nmsr ttbr0_el1, %0\nisb\ntlbi vmalle1\ndsb nsh\nisb" : : "r"((u64)t + offset) : "memory");
}
u64 clock_ns(void) {
    u64 c, f;
    __asm__ volatile("isb\nmrs %0, cntvct_el0\nmrs %1, cntfrq_el0" : "=r"(c), "=r"(f));
    return c / f * 1000000000UL + c % f * 1000000000UL / f;
}
u64 now_ms(void) { return clock_ns() / 1000000; }

// ---------- programy ----------
#define APPS 4
// Każdy program ma własną tablicę stron: swój kod tylko do czytania, swoją stertę i stos, a poza tym nic.
#define CODE_SIZE 0x800000UL
#define LIBRARY 0x110000000UL
#define LIBRARY_SIZE 0x200000UL
#define APP_HEAP 0x120000000UL
#define APP_STACK 0x130000000UL
#define BLOCK 0x200000UL
// Bloki w miejscu programu: tablice stron, kod (4), biblioteka, sterta (48), stos (3).
#define HEAP_BLOCK 6
#define HEAP_BLOCKS 48
#define STACK_BLOCK (HEAP_BLOCK + HEAP_BLOCKS)
#define BLOCKS (STACK_BLOCK + 3)

typedef struct { u64 x[31], sp, pc, pstate, q[64], fpcr, fpsr; } Context;   // kolejność zna start.s
#define HOSTS 8
typedef struct { char name[254]; u32 port; } Host;    // z tym serwerem i portem program może się połączyć
typedef struct {
    Context c; char name[40]; int running, waiting, event; u64 wake, base, again; u32 ports[8], port_count; Reads reads; Host hosts[HOSTS]; u32 host_count;
    u8 text[200]; u32 text_len; u8 last;
    // Program, który łączy się z serwerem, ma obok siebie drugi, od TLS: w osobnej pamięci i bez żadnych praw. Rozmawiają tylko przez rurę.
    // helper: to jest ten drugi. pipe_at i pipe_end: co w rurze czeka na ten program.
    int pair, helper; u32 pipe_at, pipe_end;
} App;
__attribute__((aligned(16))) static App apps[APPS];
int enter_app(Context *c);

typedef struct { u64 addr; u32 size, room, exec, zero; } Region;
typedef struct { char magic[4]; u32 count; u64 begin, main; Region regions[8]; } Image;

static void fill_u64(u64 *p, u64 n) { for (u64 i = 0; i < n; i++) { p[i] = 0; __asm__ volatile("" : : : "memory"); } }

// Miejsce w pamięci na kawałek programu albo 0, gdy adres jest zły.
static u64 place(App *a, u64 addr, u64 room) {
    if (addr >= CODE && room <= CODE_SIZE && addr - CODE <= CODE_SIZE - room) return a->base + BLOCK + (addr - CODE);
    if (addr >= LIBRARY && room <= LIBRARY_SIZE && addr - LIBRARY <= LIBRARY_SIZE - room) return a->base + 5 * BLOCK + (addr - LIBRARY);
    return 0;
}

// Ile bajtów zajmuje program na początku b albo 0, gdy to nie jest program.
static u64 image_size(const u8 *b, u64 len) {
    Image head, *m = &head;
    if (len < sizeof head) return 0;
    memcpy(&head, b, sizeof head);
    if (memcmp(m->magic, "SOOS", 4) || m->count == 0 || m->count > 8) return 0;
    static App probe = { .base = SLOTS };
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
    return at;
}

static void load_app(App *a, const u8 *from) {
    Image head, *m = &head;
    memcpy(&head, from, sizeof head);
    fill_u64((u64 *)a->base, BLOCKS * BLOCK / 8);
    memset(&a->c, 0, sizeof a->c);
    u64 *top = (u64 *)a->base, *middle = top + 512, *code = top + 1024, *library = top + 3072;
    u64 user = NORMAL | NOT_KERNEL | (1UL << 6);
    for (int i = 0; i < 16; i++) top[i] = table[i];
    top[4] = ((u64)middle + offset) | 3;
    for (u64 i = 0; i < 4; i++) middle[i] = ((u64)(code + i * 512) + offset) | 3;
    middle[(LIBRARY - CODE) / BLOCK] = ((u64)library + offset) | 3;
    for (u64 i = 0; i < HEAP_BLOCKS; i++) middle[(APP_HEAP - CODE) / BLOCK + i] = (a->base + offset + (HEAP_BLOCK + i) * BLOCK) | user | NOT_USER | 1;
    for (u64 i = 0; i < 3; i++) middle[(APP_STACK - CODE) / BLOCK + i] = (a->base + offset + (STACK_BLOCK + i) * BLOCK) | user | NOT_USER | 1;
    const u8 *data = from + sizeof head;
    for (u32 i = 0; i < m->count; i++) {
        Region r = m->regions[i];
        u64 to = place(a, r.addr, r.room);
        memcpy((void *)to, data, r.size);
        data += r.size;
        for (u64 k = 0; k < r.room; k += 4096) {
            u64 *pages = r.addr >= LIBRARY ? library : code, n = (r.addr + k - (r.addr >= LIBRARY ? LIBRARY : CODE)) / 4096;
            pages[n] = (to + k + offset) | user | 3 | (r.exec ? 1UL << 7 : NOT_USER);
        }
        for (u64 k = 0; k < r.size; k += 64) __asm__ volatile("dc cvau, %0" : : "r"(to + k));
    }
    __asm__ volatile("dsb ish\nic iallu\ndsb ish\nisb" : : : "memory");
    a->c.x[0] = m->main;
    a->c.x[1] = (u64)a->helper;
    a->c.pc = m->begin;
    a->c.sp = APP_STACK + 3 * BLOCK;
    a->text_len = 0; a->last = 0;
    a->wake = 0; a->again = 0;
    a->waiting = a->event = 0;
    a->running = 1;
}

// Ostatni niedokończony wiersz soos, np. "soos> ", i to, co człowiek wpisuje. Wracają na ekran po wierszu programu.
static u8 partial[128], line[4096];
static u64 partial_len, line_at, line_end;
static int server, covered;
static void over_prompt(void) { if (!server) { put_text("\r\x1b[K"); covered = 1; } }
static void app_line(App *a) {
    over_prompt();
    put_text(a->name); put_text(" | ");
    for (u32 i = 0; i < a->text_len; i++) hw_put(a->text[i]);
    put_text("\n");
    a->text_len = 0;
}
static void back_to_prompt(void) {
    if (!covered) return;
    covered = 0;
    for (u64 i = 0; i < partial_len; i++) hw_put(partial[i]);
    for (u64 i = 0; i < line_end; i++) hw_put(line[i]);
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
static void stop_app(App *a, const char *why, u64 number, int hex, int broken) {
    if (a->text_len) app_line(a);
    over_prompt();
    put_text("soos: "); put_text(a->name); put_text(why);
    if (hex) put_hex(number); else put_number(number);
    put_text("\n");
    a->running = 0;
    // Program bez swojego TLS nie ma sensu, i na odwrót, więc kończą się razem.
    App *other = a->pair >= 0 ? &apps[a->pair] : 0;
    a->pair = -1;
    if (other) { other->pair = -1; other->running = 0; if (other->text_len) app_line(other); }
    if (a->helper) { a = other; broken = 1; }
    if (!a) return;
    // Po sekundzie jądro mówi soos, że program się zepsuł, a soos decyduje, czy uruchomić go jeszcze raz.
    if (broken) a->again = now_ms() + 1000;
    net_drop((int)(a - apps));
}

// Kawałek pamięci programu, najwyżej do końca strony, z takimi prawami, jakie ma program. Zły adres daje 0.
static u8 *app_memory(u64 addr, u64 *n, int write) {
    u64 p, left = 4096 - addr % 4096;
    if (write) __asm__ volatile("at s1e0w, %1\nisb\nmrs %0, par_el1" : "=r"(p) : "r"(addr));
    else __asm__ volatile("at s1e0r, %1\nisb\nmrs %0, par_el1" : "=r"(p) : "r"(addr));
    if (p & 1) return 0;
    if (*n > left) *n = left;
    return (u8 *)((p & 0xfffffffff000UL) - offset + addr % 4096);
}
// Budzi program, który czeka na sieć.
void net_event(int owner) { if (owner < APPS) apps[owner].event = 1; }
static u64 until(u64 ns) { return clock_ns() + (ns < 1UL << 60 ? ns : 1UL << 60); }

// Program słucha tylko na portach, na które zgodził się człowiek.
static int listen_for(App *a, u64 port) {
    for (u32 i = 0; i < a->port_count; i++) if (a->ports[i] == port) return net_listen((int)(a - apps), (u32)port);
    return 0;
}

// Numer serwera, z którym programowi wolno się połączyć, albo -1. Program nigdy nie podaje adresu IP z DNS, bo o niego pyta samo jądro.
static i64 host_right(App *a, const u8 *name, u64 n, u64 port) {
    for (u32 i = 0; n && i < a->host_count; i++) if (a->hosts[i].port == port && strlen(a->hosts[i].name) == n && !memcmp(a->hosts[i].name, name, n)) return i;
    return -1;
}
// Pisze do rury drugiego programu i czyta ze swojej. 0: trzeba poczekać, -1: drugiego programu nie ma.
static i64 pipe_write(App *a, const u8 *from, u64 n) {
    if (a->pair < 0) return -1;
    App *to = &apps[a->pair];
    if (to->pipe_at == to->pipe_end) to->pipe_at = to->pipe_end = 0;
    if (n > PIPE_SIZE - to->pipe_end) n = PIPE_SIZE - to->pipe_end;
    memcpy(PIPES + (u64)a->pair * PIPE_SIZE + to->pipe_end, from, n);
    to->pipe_end += (u32)n;
    if (n) to->event = 1;
    return (i64)n;
}
static i64 pipe_read(App *a, u8 *to, u64 n) {
    if (a->pair < 0) return -1;
    if (n > a->pipe_end - a->pipe_at) n = a->pipe_end - a->pipe_at;
    memcpy(to, PIPES + (u64)(a - apps) * PIPE_SIZE + a->pipe_at, n);
    a->pipe_at += (u32)n;
    if (n && a->pipe_at == a->pipe_end) apps[a->pair].event = 1;
    return (i64)n;
}
static void serve(App *a) {
    u64 esr;
    __asm__ volatile("mrs %0, esr_el1" : "=r"(esr));
    u64 kind = esr >> 26 & 63, *x = a->c.x;
    if (kind == 0x20 || kind == 0x24) {
        u64 far;
        __asm__ volatile("mrs %0, far_el1" : "=r"(far));
        stop_app(a, " zatrzymany: sięgnął po cudzą pamięć pod adresem ", far, 1, 1);
        return;
    }
    if (kind != 0x15) { stop_app(a, " zatrzymany: niedozwolona instrukcja pod adresem ", a->c.pc, 1, 1); return; }
    int me = (int)(a - apps);
    u64 n = x[2], what = x[8];
    u8 *m = 0;
    if (what == 1) n = x[1] < 1024 ? x[1] : 1024;
    if (what == 10) n = CONNS;
    if (what == 15 || what == 18 || what == 19) n = x[1];
    if (what == 17) n = x[2] < 4096 ? x[2] : 4096;
    if (what >= 12 && what <= 14) n = what == 13 ? (x[2] < 4096 ? x[2] : 4096) : sizeof(File);
    if (((what == 1 || what == 7 || what == 8 || what == 13 || what == 15 || what >= 17) && what <= 19 && n) || what == 10 || what == 12 || what == 14) {
        u64 addr = what == 1 || what == 10 || what >= 14 ? x[0] : x[1];
        m = app_memory(addr, &n, what == 7 || what == 10 || what == 12 || what == 13 || what == 17 || what == 19);
        // Nazwa serwera, ścieżka i wpis o pliku mają leżeć w jednej stronie, a wpis na granicy 8 bajtów.
        int cut = (what == 10 && n < CONNS) || (what == 15 && n < x[1]) || ((what == 12 || what == 14) && (n < sizeof(File) || addr % 8));
        if (!m || cut) { stop_app(a, " zatrzymany: zły adres danych ", addr, 1, 1); return; }
    }
    if (what == 0) stop_app(a, " skończył z kodem ", x[0] & 255, 0, (x[0] & 255) != 0);
    else if (what == 1) { for (u64 i = 0; i < n; i++) app_char(a, m[i]); x[0] = n; }
    else if (what == 2) { x[0] = clock_ns(); x[1] = hw_unix(); }
    else if (what == 3) x[0] = hw_random();
    else if (what == 4) a->wake = until(x[0]);
    else if (what == 5) x[0] = (u64)listen_for(a, x[0]);
    else if (what == 6) { u32 ip = 0; x[0] = (u64)(i64)net_accept(me, (u32)x[0], &ip); x[1] = ip; }
    else if (what == 7) x[0] = n ? (u64)net_read(me, (u32)x[0], m, n, x[3] != 0) : 0;
    else if (what == 8) x[0] = n ? (u64)net_write(me, (u32)x[0], m, n) : 0;
    else if (what == 9) net_close(me, (u32)x[0], x[1] != 0);
    else if (what == 10) for (u32 i = 0; i < CONNS; i++) m[i] = net_state(me, i);
    else if (what == 11) { a->wake = until(x[0]); a->waiting = 1; }
    else if (what == 12) x[0] = (u64)data_next(&a->reads, x[0], (File *)m);
    else if (what == 13) x[0] = n ? (u64)data_read(&a->reads, x[0], x[3], m, n) : 0;
    else if (what == 14) {
        // Kopia, żeby ścieżka zawsze miała koniec.
        char path[sizeof(File)];
        memcpy(path, m, sizeof path);
        path[sizeof path - 1] = 0;
        x[0] = (u64)data_right(&a->reads, path);
    }
    else if (what == 15) x[0] = (u64)host_right(a, m, n, x[2]);
    else if (what == 16) x[0] = x[0] < a->host_count ? (u64)(i64)net_connect(me, a->hosts[x[0]].name, a->hosts[x[0]].port) : (u64)-1;
    else if (what == 17) x[0] = n ? (u64)data_secret(a->name, x[1], m, n) : 0;
    else if (what == 18) x[0] = n ? (u64)pipe_write(a, m, n) : 0;
    else if (what == 19) x[0] = n ? (u64)pipe_read(a, m, n) : 0;
    else stop_app(a, " zatrzymany: nieznane wywołanie ", what, 0, 1);
}

static int asleep(App *a) {
    if (a->wake > clock_ns() && !(a->waiting && a->event)) return 1;
    if (a->waiting) { a->waiting = a->event = 0; a->wake = 0; }
    return 0;
}
// Każdy działający program dostaje 10 ms. Zegar przerywa go, nawet gdy kręci się w pętli. Zwraca 0, gdy żaden nie ma nic do zrobienia.
static int run_apps(void) {
    int any = 0;
    for (int i = 0; i < APPS; i++) {
        App *a = &apps[i];
        if (!a->running || asleep(a)) continue;
        any = 1;
        u64 f, state;
        __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(f));
        hw_timer(f / 100);
        use_table((u64 *)a->base);
        while (a->running) {
            __asm__ volatile("isb\nmrs %0, cntv_ctl_el0" : "=r"(state));
            if (state & 4 || asleep(a)) break;
            if (enter_app(&a->c)) break;
            serve(a);
        }
        hw_timer(0);
        use_table(table);
        back_to_prompt();
    }
    return any;
}

// ---------- zlecenia od soos ----------
static u64 order_len;
static int digit(u8 c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }
static int same(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }

static void stop_quietly(App *a) { a->running = 0; a->pair = -1; a->again = 0; net_drop((int)(a - apps)); }
static void name_app(App *a, const char *name, const char *more) {
    u64 n = strlen(name), k = strlen(more);
    memcpy(a->name, name, n); memcpy(a->name + n, more, k + 1);
    a->base = SLOTS + (u64)(a - apps) * SLOT_SIZE;
    a->port_count = a->host_count = a->reads.count = a->pipe_at = a->pipe_end = 0;
    a->pair = -1; a->helper = 0;
}

// "start NAZWA port:80 read:/data/ PROGRAM", a program jest w zapisie szesnastkowym. Praw może nie być. Nowa wersja zajmuje miejsce starej.
// Za programem, który łączy się z serwerem, stoi od razu drugi: ten od TLS.
static int accepted;
static void start_app(u8 *s, u64 n) {
    char name[32];
    u64 i = 0, len = 0;
    while (i < n && i < 31 && s[i] != ' ') { name[i] = (char)s[i]; i++; }
    name[i] = 0;
    if (i == 0 || i == n || s[i] != ' ') return;
    u32 ports[8], count = 0;
    static Reads reads;
    static Host hosts[HOSTS];
    u32 host_count = 0;
    reads.count = 0;
    i++;
    while (i + 5 < n && (!memcmp(s + i, "port:", 5) || !memcmp(s + i, "read:", 5) || !memcmp(s + i, "host:", 5))) {
        if (s[i] == 'h') {
            Host h = { .port = 0 };
            u64 k = 0;
            for (i += 5; i < n && s[i] != ':' && s[i] != ' ' && k < sizeof h.name - 1; i++) h.name[k++] = (char)s[i];
            if (i < n && s[i] == ':') for (i++; i < n && s[i] >= '0' && s[i] <= '9' && h.port < 65536; i++) h.port = h.port * 10 + (u32)(s[i] - '0');
            if (host_count == HOSTS || !k || !h.port || h.port > 65535 || i >= n || s[i] != ' ') { put_text("soos: "); put_text(name); put_text(" chce się łączyć z za dużą liczbą serwerów albo źle podaje serwer, nic nie uruchamiam\n"); return; }
            hosts[host_count++] = h;
            i++;
            continue;
        }
        if (s[i] == 'r') {
            u64 from = i += 5;
            while (i < n && s[i] != ' ') i++;
            if (!reads_add(&reads, s + from, i - from)) { put_text("soos: "); put_text(name); put_text(" chce czytać za dużo różnych plików, nic nie uruchamiam\n"); return; }
            i++;
            continue;
        }
        u32 port = 0;
        for (i += 5; i < n && s[i] >= '0' && s[i] <= '9' && port < 65536; i++) port = port * 10 + (u32)(s[i] - '0');
        if (count < 8) ports[count++] = port;
        i++;
    }
    for (; i + 1 < n; i += 2) ORDER[len++] = (u8)(digit(s[i]) << 4 | digit(s[i + 1]));
    u64 size = image_size(ORDER, len), second = size && size < len ? image_size(ORDER + size, len - size) : 0;
    if (!size || size + second != len) { put_text("soos: "); put_text(name); put_text(" to nie jest program, nic nie uruchamiam\n"); return; }
    App *to = 0, *tls = 0, *old = 0;
    for (int k = 0; k < APPS; k++) if (apps[k].running && !apps[k].helper && same(apps[k].name, name)) old = &apps[k];
    for (int k = APPS - 1; k >= 0; k--) if (!apps[k].running || (old && (&apps[k] == old || k == old->pair))) { tls = to; to = &apps[k]; }
    if (!to || (second && !tls)) { put_text("soos: działają już cztery programy, a program z TLS liczy się jak dwa, więc więcej się nie zmieści\n"); return; }
    if (old && old->pair >= 0) stop_quietly(&apps[old->pair]);
    if (old) stop_quietly(old);
    // Zepsuta wersja, która czeka na ponowne uruchomienie, nie może potem zająć miejsca nowej.
    for (int k = 0; k < APPS; k++) if (!apps[k].running && same(apps[k].name, name)) apps[k].again = 0;
    stop_quietly(to);
    name_app(to, name, "");
    if (second) {
        stop_quietly(tls);
        name_app(tls, name, " (tls)");
        tls->helper = 1;
        load_app(tls, ORDER + size);
        to->pair = (int)(tls - apps); tls->pair = (int)(to - apps);
    }
    load_app(to, ORDER);
    memcpy(to->ports, ports, sizeof ports);
    to->port_count = count;
    to->reads = reads;
    memcpy(to->hosts, hosts, sizeof hosts);
    to->host_count = host_count;
    accepted = 1;
}
static void run_order(void) {
    if (order_len > 6 && !memcmp(ORDER, "start ", 6)) start_app(ORDER + 6, order_len - 6);
    else { for (u64 i = 0; i < order_len; i++) hw_put(ORDER[i]); put_text("\n"); }
    order_len = 0;
}

// ---------- paczki przez sieć ----------
// Nadawca wysyła całą paczkę na ten port, kończy wysyłanie i czyta odpowiedź soos. Port jest otwarty dla każdego, bo liczy się tylko podpis.
#define PACKAGE_PORT 7070
#define PACKAGE_SIZE 0x00800000u    // więcej nie zajmuje żaden program, a soos musi mieć na nią pamięć
#define ME APPS
static int sender = -1;
static u32 got;
static u64 give_up, rest, checking;
static u32 uploaded(void) {
    u32 ip;
    if (sender < 0) {
        if (now_ms() < rest || (sender = net_accept(ME, PACKAGE_PORT, &ip)) < 0) return 0;
        got = 0;
        give_up = now_ms() + 120000;
    }
    i64 n = net_read(ME, (u32)sender, MAIL + got, PACKAGE_SIZE + 1 - got, 0);
    if (n > 0) got += (u32)n;
    if (n == 0 && got && got <= PACKAGE_SIZE) { checking = now_ms(); return got; }
    if (n == 0 || n == -2 || got > PACKAGE_SIZE || now_ms() > give_up) { net_close(ME, (u32)sender, 1); sender = -1; }
    return 0;
}
static void reply(const char *s) { put_text(s); net_write(ME, (u32)sender, (const u8 *)s, strlen(s)); }
// Sprawdzanie podpisu zatrzymuje programy. Po złej paczce następna czeka więc dziewięć razy dłużej, niż trwało sprawdzanie.
static void answered(void) {
    if (accepted) {
        int saved = hw_save(MAIL, got);
        if (saved <= 0) reply(saved ? "Uwaga: nie udało się zapisać paczki na dysku, po restarcie wróci poprzednia wersja.\n" : "Uwaga: nie ma dysku, po restarcie wróci wersja z obrazu.\n");
    } else rest = now_ms() + 9 * (now_ms() - checking);
    checking = 0;
    net_close(ME, (u32)sender, 1);
    sender = -1;
}
void net_address(u32 ip) {
    over_prompt();
    put_text("soos: adres ");
    for (int i = 24; i >= 0; i -= 8) { put_number(ip >> i & 255); put_text(i ? "." : "\n"); }
    back_to_prompt();
}
static void network(void) {
    static u64 tick;
    hw_poll();
    if (now_ms() >= tick) { net_tick(); tick = now_ms() + 10; }
    net_flush();
    hw_push();
}

void sys_write(int fd, const u8 *b, u64 n) {
    if (fd == 1 && checking) net_write(ME, (u32)sender, b, n);
    for (u64 i = 0; i < n; i++) {
        u8 c = b[i];
        if (fd == 2) {
            if (c == '\n') run_order();
            else if (order_len < ORDER_SIZE) ORDER[order_len++] = c;
            continue;
        }
        if (c == '\n') { hw_put('\r'); partial_len = 0; }
        else if (partial_len < sizeof partial) partial[partial_len++] = c;
        hw_put(c);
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
    hw_put((u8)c);
    return 0;
}
// Programy, które się zepsuły: dla soos to wiersz "stopped NAZWA".
static int stopped_line(void) {
    for (int i = 0; i < APPS; i++) {
        App *a = &apps[i];
        if (a->running || !a->again || now_ms() < a->again) continue;
        a->again = 0;
        memcpy(line, "stopped ", 8);
        line_end = 8 + strlen(a->name);
        memcpy(line + 8, a->name, strlen(a->name));
        line[line_end++] = '\n';
        return 1;
    }
    return 0;
}
i64 sys_read(void *b, u64 n) {
    u8 *to = b;
    u64 k = 0;
    if (!mail_size && line_at == line_end) {
        line_at = line_end = 0;
        if (checking) answered();
        for (;;) {
            if (line_end == 0) {
                if ((mail_size = hw_mail())) { if (!hw_take_mail(MAIL)) mail_size = 0; }
                else mail_size = uploaded();
            }
            if (mail_size) {
                mail_at = 0;
                accepted = 0;
                if (!server) put_text("\r\x1b[K");
                break;
            }
            if (server && stopped_line()) break;
            // Na serwerze jądro w ogóle nie czyta klawiatury.
            int c = server ? -1 : hw_key();
            if (c >= 0) {
                if (c == 4 && line_end == 0) return 0;
                if (edit(c)) break;
                continue;
            }
            network();
            if (!run_apps()) hw_idle();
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

void sys_sleep(u64 ns) { u64 end = until(ns); while (clock_ns() < end) { network(); run_apps(); } }
void sys_time(u64 *ns, u64 *unix_time) { *ns = clock_ns(); *unix_time = hw_unix(); }
u32 sys_random(void) { return hw_random(); }
void sys_exit(int code) { if (order_len) run_order(); hw_off(code); }

// entry: main programu w Sowie, key: klucz publiczny, gdy maszyna startuje jako serwer, albo 0.
void kmain(int (*entry)(int, char **), char *key) {
    argv_[0] = "soos"; argc_ = 1;
    if (key) { server = 1; net_listen(ME, PACKAGE_PORT); argv_[argc_++] = "server"; argv_[argc_++] = key; }
    sys_exit(entry(argc_, argv_));
}
