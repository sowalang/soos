// Wątki, gniazda, kqueue i zmienne środowiska dla programu, który ma Server albo Tcp. Jest tylko w programach, a nie w jądrze, więc błąd tutaj psuje najwyżej ten jeden program.
#include "files.h"
#define CONNS 256

extern u64 call(u64 what, u64 a, u64 b, u64 c, u64 d, u64 *second);
int *__error(void);
void *malloc(u64 n);
void free(void *p);
int posix_memalign(void **to, u64 align, u64 n);
void *dispatch_semaphore_create(i64 n);
extern int helper;
int pipe_put(const u8 *b, u64 n);
i64 pipe_get(u8 *b, u64 n);
static i64 fail(int code) { *__error() = code; return -1; }
__attribute__((noreturn)) void give_up(const char *s) { sys_write(1, (const u8 *)s, strlen(s)); sys_exit(134); }

// ---------- zmienne wątku ----------
// Każdy wątek ma własną kopię wzoru, który linker zostawił w programie. Gdzie jest wzór, mówi nagłówek Mach-O na początku programu.
u8 *tlv_block;   // czyta ją _tlv_bootstrap w app.s
const u8 *program_section(const char *name, u64 *size);
static u8 *new_block(void) {
    u64 n, zeros;
    const u8 *from = program_section("__thread_data", &n), *rest = program_section("__thread_bss", &zeros);
    if (!from) from = rest;
    if (!from) return 0;
    u64 all = rest ? (u64)(rest - from) + zeros : n;
    void *b;
    if (posix_memalign(&b, 64, all)) give_up("brak pamięci na zmienne wątku\n");
    memset(b, 0, all);
    memcpy(b, from, n);
    return b;
}
typedef struct { void (*f)(void *); void *x; } Ending;
static Ending endings[64];
static u32 ending_count;
void _tlv_atexit(void (*f)(void *), void *x) { if (ending_count < 64) endings[ending_count++] = (Ending){ f, x }; }
void threads_start(void) { tlv_block = new_block(); }

// ---------- wątki ----------
// Program z Server uruchamia jeden wątek i czeka na jego koniec, więc wątek może działać od razu, na tym samym stosie.
static u64 thread = 1, threads = 1;
u64 pthread_self(void) { return thread; }
int pthread_create(u64 *t, void *attr, void *(*f)(void *), void *x) {
    if (thread != 1) return 35;
    u8 *outer = tlv_block;
    u32 first = ending_count;
    *t = thread = ++threads;
    tlv_block = new_block();
    f(x);
    while (ending_count > first) { Ending e = endings[--ending_count]; e.f(e.x); }
    tlv_block = outer;
    thread = 1;
    return 0;
}
int pthread_join(u64 t, void **out) { if (out) *out = 0; return 0; }
int pthread_detach(u64 t) { return 0; }
int pthread_main_np(void) { return 0; }
int pthread_attr_setstacksize(void *a, u64 n) { return 0; }
int pthread_mutex_destroy(void *m) { return 0; }
int pthread_mutex_trylock(void *m) { return 0; }
int pthread_mutexattr_init(void *a) { return 0; }
int pthread_mutexattr_settype(void *a, int type) { return 0; }
int pthread_mutexattr_destroy(void *a) { return 0; }
int pthread_setname_np(const char *s) { return 0; }
int pthread_threadid_np(u64 t, u64 *id) { *id = t ? t : thread; return 0; }
void *dispatch_semaphore_create(i64 n) { i64 *s = malloc(8); if (s) *s = n; return s; }
i64 dispatch_semaphore_signal(i64 *s) { ++*s; return 0; }
// Nikt inny nie działa, więc nikt by go nie obudził.
i64 dispatch_semaphore_wait(i64 *s, u64 until) { if (*s > 0) { --*s; return 0; } if (until != ~0UL) return 1; give_up("program czeka na wątek, którego nie ma\n"); }
void dispatch_release(void *s) {}

// ---------- gniazda ----------
// Numery plików: 3 to kqueue, od 4 nasłuchy i połączenia, które otworzył program, od 44 połączenia od klientów, a od FIRST_FILE pliki.
#define FIRST_SOCKET 4
#define SOCKETS 40
#define FIRST_CONN (FIRST_SOCKET + SOCKETS)
_Static_assert(FIRST_CONN + CONNS <= FIRST_FILE, "numery plików zachodzą na siebie");
// next: połączenie, które jądro już oddało, a program jeszcze nie. conn: połączenie, które otworzył program.
// instant: nie czeka na dane. patience: ile najdłużej czeka, w nanosekundach, a 0 to bez końca.
typedef struct { u8 used, listening, want, instant; u32 port; int next, conn; u32 ip; u64 patience; } Socket;
static Socket sockets[SOCKETS];
static u8 want[CONNS], open_conn[CONNS];   // want: 1 czeka na dane, 2 na miejsce
__attribute__((aligned(256))) static u8 state[CONNS];      // jak w net_state
static Socket *socket_of(int fd) { return fd >= FIRST_SOCKET && fd < FIRST_CONN && sockets[fd - FIRST_SOCKET].used ? &sockets[fd - FIRST_SOCKET] : 0; }
static int conn_of(int fd) { Socket *s = socket_of(fd); return s ? s->conn : fd >= FIRST_CONN && fd < FIRST_CONN + CONNS && open_conn[fd - FIRST_CONN] ? fd - FIRST_CONN : -1; }

int socket(int family, int type, int proto) {
    if (family != 2 || type != 1) return (int)fail(47);
    for (int i = 0; i < SOCKETS; i++) if (!sockets[i].used) { sockets[i] = (Socket){ .used = 1, .next = -1, .conn = -1 }; return FIRST_SOCKET + i; }
    return (int)fail(24);
}
static void address(u8 *a, u32 *len, u32 ip, u32 port) {
    u8 s[16] = { 16, 2, (u8)(port >> 8), (u8)port, (u8)(ip >> 24), (u8)(ip >> 16), (u8)(ip >> 8), (u8)ip };
    if (!a || !len) return;
    memcpy(a, s, *len < 16 ? *len : 16);
    *len = 16;
}
int bind(int fd, const u8 *a, u32 len) {
    Socket *s = socket_of(fd);
    if (!s || len < 8 || a[1] != 2) return (int)fail(22);
    s->port = (u32)a[2] << 8 | a[3];
    return 0;
}
int listen(int fd, int waiting) {
    Socket *s = socket_of(fd);
    if (!s) return (int)fail(9);
    if (!call(5, s->port, 0, 0, 0, 0)) return (int)fail(13);
    s->listening = 1;
    return 0;
}
static void take(Socket *s) {
    u64 ip;
    if (!s->listening || s->next >= 0) return;
    s->next = (int)call(6, s->port, 0, 0, 0, &ip);
    s->ip = (u32)ip;
}
int accept(int fd, u8 *a, u32 *len) {
    Socket *s = socket_of(fd);
    if (!s) return (int)fail(9);
    take(s);
    if (s->next < 0) return (int)fail(35);
    int c = s->next;
    s->next = -1;
    want[c] = 0; open_conn[c] = 1;
    address(a, len, s->ip, 0);
    return FIRST_CONN + c;
}

// Program pyta o adres serwera, a dostaje numer nazwy udający adres: 0.0.0.1, 0.0.0.2 i tak dalej. Prawdziwego DNS pyta jądro, gdy już wie, że wolno.
#define NAMES 8
static char names[NAMES][254];
typedef struct Found { int flags, family, type, proto; u32 len, pad; char *name; u8 *addr; struct Found *next; u8 room[16]; } Found;
int getaddrinfo(const char *host, const char *port, const void *hint, Found **out) {
    u64 n = host ? strlen(host) : 0;
    int i = 0;
    while (i < NAMES && names[i][0] && (strlen(names[i]) != n || memcmp(names[i], host, n))) i++;
    if (!n || n > 253 || i == NAMES) return 8;
    Found *f = malloc(sizeof *f);
    if (!f) return 6;
    memcpy(names[i], host, n + 1);
    *f = (Found){ .family = 2, .type = 1, .proto = 6, .len = 16, .addr = f->room };
    address(f->room, &f->len, (u32)i + 1, 0);
    *out = f;
    return 0;
}
void freeaddrinfo(Found *f) { free(f); }
const char *gai_strerror(int e) { return e == 6 ? "brak pamięci" : "zła nazwa serwera"; }
// Wraca od razu, a serwer może odpowiedzieć później. Dzięki temu program z Server obsługuje w tym czasie innych, choć ma jeden wątek.
// Do tego czasu recv i send mówią, że trzeba poczekać, a gdy łączenie się nie uda, mówią dlaczego.
int connect(int fd, const u8 *a, u32 len) {
    __attribute__((aligned(256))) static char name[256];
    Socket *s = socket_of(fd);
    if (!s || s->conn >= 0 || s->listening || len < 8 || a[1] != 2) return (int)fail(22);
    u32 ip = (u32)a[4] << 24 | (u32)a[5] << 16 | (u32)a[6] << 8 | a[7];
    u64 n = 0;
    if (ip && ip <= NAMES && names[ip - 1][0]) { n = strlen(names[ip - 1]); memcpy(name, names[ip - 1], n); }
    else for (int i = 4; i < 8; i++) {
        if (i > 4) name[n++] = '.';
        if (a[i] > 99) name[n++] = (char)('0' + a[i] / 100);
        if (a[i] > 9) name[n++] = (char)('0' + a[i] / 10 % 10);
        name[n++] = (char)('0' + a[i] % 10);
    }
    i64 right = (i64)call(15, (u64)name, n, (u64)a[2] << 8 | a[3], 0, 0);
    if (right < 0) return (int)fail(51);
    int c = (int)call(16, (u64)right, 0, 0, 0, 0);
    if (c < 0) return (int)fail(24);
    s->conn = c; s->port = (u32)a[2] << 8 | a[3]; s->ip = ip;
    return 0;
}
// Czeka, aż z połączeniem będzie można coś zrobić. 0: minął czas.
static int wait_for(int c, u32 bits, u64 patience) {
    u64 now, unix_time, end = ~0UL;
    sys_time(&now, &unix_time);
    if (patience) end = now + patience;
    for (;;) {
        call(10, (u64)state, 0, 0, 0, 0);
        if (state[c] & bits) return 1;
        sys_time(&now, &unix_time);
        if (now >= end) return 0;
        call(11, end - now, 0, 0, 0, 0);
    }
}
// Na klientów czeka kqueue, więc tu czeka tylko program, który sam się połączył i nie powiedział, że woli nie czekać.
static int waits(int fd, int c, int flags, u32 bits) { Socket *s = socket_of(fd); return s && !s->instant && !(flags & 0x80) && wait_for(c, bits, s->patience); }
// Połączenia już nie ma. Gdy serwer w ogóle nie odpowiedział, jądro wie dlaczego.
static i64 broken(int c, int code) {
    call(10, (u64)state, 0, 0, 0, 0);
    u32 why = state[c] >> 4;
    return fail(why == 1 ? 61 : why == 2 ? 60 : why == 3 ? 65 : code);
}
int getsockname(int fd, u8 *a, u32 *len) { Socket *s = socket_of(fd); if (!s) return (int)fail(9); address(a, len, 0, s->port); return 0; }
int getpeername(int fd, u8 *a, u32 *len) { Socket *s = socket_of(fd); if (!s || s->conn < 0) return (int)fail(57); address(a, len, s->ip, s->port); return 0; }
int setsockopt(int fd, int level, int name, const void *v, u32 n) {
    Socket *s = socket_of(fd);
    const struct { i64 sec; int usec; } *t = v;
    if (s && level == 0xffff && name == 0x1006 && n >= 12) s->patience = (u64)t->sec * 1000000000UL + (u64)t->usec * 1000UL;
    return 0;
}
int getsockopt(int fd, int level, int name, void *v, u32 *n) { memset(v, 0, *n); return 0; }
int socketpair(int family, int type, int proto, int *two) { return (int)fail(78); }
int ioctl(int fd, u64 what, ...) {
    __builtin_va_list more;
    __builtin_va_start(more, what);
    Socket *s = socket_of(fd);
    if (s && what == 0x8004667e) s->instant = *__builtin_va_arg(more, int *) != 0;
    __builtin_va_end(more);
    return 0;
}
int shutdown(int fd, int how) { int c = conn_of(fd); if (c < 0) return (int)fail(9); if (how) call(9, (u64)c, 0, 0, 0, 0); return 0; }
int close(int fd) {
    if (fd >= FIRST_FILE) return file_close(fd);
    int c = conn_of(fd);
    if (c >= 0) call(9, (u64)c, 1, 0, 0, 0);
    if (socket_of(fd)) socket_of(fd)->used = 0;
    else if (c >= 0) { open_conn[c] = 0; want[c] = 0; }
    return 0;
}
i64 recv(int fd, u8 *b, u64 n, int flags) {
    int c = conn_of(fd);
    if (c < 0) return fail(9);
    u64 done = 0;
    while (done < n) {
        // Jądro daje najwyżej do końca strony pamięci.
        i64 k = (i64)call(7, (u64)c, (u64)(b + done), n - done, (flags & 2) != 0, 0);
        if (k > 0) done += (u64)k;
        if (k > 0 && !(flags & 2)) continue;
        if (done || k == 0) break;
        if (k == -1 && waits(fd, c, flags, 13)) continue;
        return k == -1 ? fail(35) : broken(c, 54);
    }
    return (i64)done;
}
i64 send(int fd, const u8 *b, u64 n, int flags) {
    int c = conn_of(fd);
    if (c < 0) return fail(9);
    u64 done = 0;
    while (done < n) {
        i64 k = (i64)call(8, (u64)c, (u64)(b + done), n - done, 0, 0);
        if (k > 0) { done += (u64)k; continue; }
        if (k == -1 && waits(fd, c, flags, 10)) continue;
        if (done) break;
        return k == -1 ? fail(35) : broken(c, 32);
    }
    return (i64)done;
}
i64 read(int fd, void *b, u64 n) { return fd >= FIRST_FILE ? file_read(fd, b, n) : conn_of(fd) >= 0 ? recv(fd, b, n, 0) : fd == 0 ? helper ? pipe_get(b, n) : 0 : fail(9); }
i64 write(int fd, const void *b, u64 n) {
    if (conn_of(fd) >= 0) return send(fd, b, n, 0);
    if (fd != 1 && fd != 2) return fail(9);
    // Program od TLS odpowiada drugiemu programowi, a błędy, jak każdy, pisze do dziennika.
    if (helper && fd == 1) return pipe_put(b, n) ? (i64)n : fail(32);
    sys_write(fd, b, n);
    return (i64)n;
}
i64 writev(int fd, const struct { const u8 *b; u64 n; } *v, int count) {
    i64 done = 0;
    for (int i = 0; i < count; i++) {
        if (!v[i].n) continue;
        i64 k = write(fd, v[i].b, v[i].n);
        if (k < 0) return done ? done : k;
        done += k;
        if ((u64)k < v[i].n) break;
    }
    return done;
}
int fcntl(int fd, int what, ...) { return fd >= 0 && fd < FIRST_FILE + FILES_OPEN && what && what != 67 ? 0 : (int)fail(9); }

// ---------- kqueue ----------
typedef struct { u64 fd; short filter; unsigned short flags; u32 more; i64 data; void *tag; } Event;
int kqueue(void) { return 3; }
static u8 *wanted(int fd) { Socket *s = socket_of(fd); int c = conn_of(fd); return s ? &s->want : c >= 0 ? &want[c] : 0; }
int kevent(int kq, const Event *set, int n, Event *got, int max, const i64 *wait) {
    for (int i = 0; i < n; i++) {
        u8 *w = wanted((int)set[i].fd), bit = set[i].filter == -1 ? 1 : 2;
        if (!w) return (int)fail(9);
        *w = set[i].flags & 1 ? *w | bit : *w & ~bit;
    }
    if (max <= 0) return 0;
    u64 now, unix_time, end = ~0UL;
    sys_time(&now, &unix_time);
    if (wait) end = now + (u64)wait[0] * 1000000000UL + (u64)wait[1];
    for (;;) {
        int found = 0;
        call(10, (u64)state, 0, 0, 0, 0);
        for (int i = 0; i < SOCKETS && found < max; i++) {
            Socket *s = &sockets[i];
            if (!s->used || !s->want) continue;
            take(s);
            u32 is = s->conn >= 0 ? state[s->conn] : 0;
            if (s->want & 1 && (s->next >= 0 || is & 13)) got[found++] = (Event){ .fd = (u64)(FIRST_SOCKET + i), .filter = -1 };
            if (found < max && s->want & 2 && is & 10) got[found++] = (Event){ .fd = (u64)(FIRST_SOCKET + i), .filter = -2 };
        }
        for (int c = 0; c < CONNS && found < max; c++) {
            if (!open_conn[c]) continue;
            if (want[c] & 1 && state[c] & 13) got[found++] = (Event){ .fd = (u64)(FIRST_CONN + c), .filter = -1 };
            if (found < max && want[c] & 2 && state[c] & 10) got[found++] = (Event){ .fd = (u64)(FIRST_CONN + c), .filter = -2 };
        }
        if (found) return found;
        sys_time(&now, &unix_time);
        if (now >= end) return 0;
        call(11, end - now, 0, 0, 0, 0);
    }
}

// Program bez Server czeka tu na jeden serwer, z którym sam się połączył.
int poll(struct { int fd; short events, got; } *f, u32 n, int ms) {
    int c = n == 1 ? conn_of(f->fd) : -1;
    for (u32 i = 0; i < n; i++) f[i].got = 0;
    if (c < 0) return 0;
    u32 bits = (f->events & 1 ? 13u : 0) | (f->events & 4 ? 10u : 0) | 8;
    if (!ms) call(10, (u64)state, 0, 0, 0, 0);
    else wait_for(c, bits, ms < 0 ? 0 : (u64)ms * 1000000UL);
    f->got = (short)((state[c] & 13 && f->events & 1 ? 1 : 0) | (state[c] & 10 && f->events & 4 ? 4 : 0) | (state[c] & 8 ? 16 : 0));
    return f->got != 0;
}

// ---------- zmienne środowiska ----------
// Program działa w jednym wątku, więc SOWA_THREADS=1. Resztę, czyli na przykład login do bazy, ma jego własny plik na dysku. Każdy wiersz to NAZWA=WARTOŚĆ.
#define ENV_SIZE 4096
char *getenv(const char *k) {
    __attribute__((aligned(4096))) static char env[ENV_SIZE];
    static u64 size;
    static int loaded;
    u64 n = strlen(k);
    if (n == 12 && !memcmp(k, "SOWA_THREADS", 12)) return "1";
    for (i64 got = 1; !loaded && got > 0 && size < ENV_SIZE - 1; size += got > 0 ? (u64)got : 0) got = (i64)call(17, (u64)env + size, size, ENV_SIZE - 1 - size, 0, 0);
    if (!loaded) for (u64 i = 0; i < size; i++) if (env[i] == '\n') env[i] = 0;
    loaded = 1;
    for (u64 i = 0; n && i < size; i += strlen(env + i) + 1) if (!memcmp(env + i, k, n) && env[i + n] == '=') return env + i + n + 1;
    return 0;
}

// ---------- biblioteki systemu ----------
extern const Symbol sqlite_functions[], security_functions[], core_functions[];
void *dlopen(const char *p, int how) {
    static const Symbol libraries[] = { { "/usr/lib/libsqlite3.dylib", (void *)sqlite_functions }, { "/System/Library/Frameworks/Security.framework/Security", (void *)security_functions },
        { "/System/Library/Frameworks/CoreFoundation.framework/CoreFoundation", (void *)core_functions }, { 0, 0 } };
    void *dlsym(const Symbol *, const char *);
    return p ? dlsym(libraries, p) : 0;
}
void *dlsym(const Symbol *library, const char *name) {
    u64 n = strlen(name) + 1;
    for (; library && library->name; library++) if (strlen(library->name) + 1 == n && !memcmp(library->name, name, n)) return library->f;
    return 0;
}

// ---------- czego soos nie ma ----------
__attribute__((noreturn)) void abort(void) { give_up("program się poddał\n"); }
int getpid(void) { return 1; }
int pause(void) { sys_sleep(1000000000UL); return -1; }
int mincore(void *a, u64 n, char *v) { return (int)fail(78); }
int munmap(void *a, u64 n) { return 0; }
int getrlimit(int what, u64 *l) { l[0] = l[1] = CONNS; return 0; }
int setrlimit(int what, const u64 *l) { return 0; }
int strerror_r(int e, char *b, u64 n) {
    const char *s = e == 13 ? "nie ma zgody na ten port albo jest zajęty" : e == 1 ? "nie ma zgody na czytanie tego miejsca na dysku" : e == 30 ? "soos umie na razie tylko czytać pliki" : e == 5 ? "dysk nie odpowiada" : e == 2 ? "nie ma takiego pliku" : e == 12 ? "brak pamięci"
        : e == 51 ? "nie ma zgody na łączenie się z tym serwerem" : e == 61 ? "serwer odmówił połączenia" : e == 60 ? "serwer nie odpowiada" : e == 65 ? "nie ma serwera o tej nazwie"
        : e == 24 ? "za dużo otwartych połączeń" : e == 54 || e == 32 ? "serwer zerwał połączenie" : "błąd systemu";
    u64 k = strlen(s);
    if (!n) return 34;
    if (k >= n) k = n - 1;
    memcpy(b, s, k);
    b[k] = 0;
    return 0;
}
int CCRandomGenerateBytes(u8 *b, u64 n) { while (n) { u32 v = sys_random(); for (int i = 0; i < 4 && n; i++, n--, v >>= 8) *b++ = (u8)v; } return 0; }
u32 _dyld_image_count(void) { return 0; }
void *_dyld_get_image_header(u32 i) { return 0; }
const char *_dyld_get_image_name(u32 i) { return 0; }
i64 _dyld_get_image_vmaddr_slide(u32 i) { return 0; }
