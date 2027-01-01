// Wątki, gniazda i kqueue dla programu, który ma Server. Jest tylko w programach, a nie w jądrze, więc błąd tutaj psuje najwyżej ten jeden program.
#include "library.h"
#define CONNS 256

extern u64 call(u64 what, u64 a, u64 b, u64 c, u64 d, u64 *second);
int *__error(void);
void *malloc(u64 n);
int posix_memalign(void **to, u64 align, u64 n);
void *dispatch_semaphore_create(i64 n);
static i64 fail(int code) { *__error() = code; return -1; }
static __attribute__((noreturn)) void give_up(const char *s) { sys_write(1, (const u8 *)s, strlen(s)); sys_exit(134); }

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
// Numery plików: 3 to kqueue, od 4 do 11 nasłuchy, od 16 połączenia.
#define FIRST_LISTENER 4
#define FIRST_CONN 16
typedef struct { u8 used, listening, want; u32 port; int next; u32 ip; } Socket;   // next: połączenie, które jądro już oddało, a program jeszcze nie
static Socket sockets[8];
static u8 want[CONNS], open_conn[CONNS];   // want: 1 czeka na dane, 2 na miejsce
static Socket *socket_of(int fd) { return fd >= FIRST_LISTENER && fd < FIRST_LISTENER + 8 && sockets[fd - FIRST_LISTENER].used ? &sockets[fd - FIRST_LISTENER] : 0; }
static int conn_of(int fd) { return fd >= FIRST_CONN && fd < FIRST_CONN + CONNS && open_conn[fd - FIRST_CONN] ? fd - FIRST_CONN : -1; }

int socket(int family, int type, int proto) {
    if (family != 2 || type != 1) return (int)fail(47);
    for (int i = 0; i < 8; i++) if (!sockets[i].used) { sockets[i] = (Socket){ .used = 1, .next = -1 }; return FIRST_LISTENER + i; }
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
int getsockname(int fd, u8 *a, u32 *len) { Socket *s = socket_of(fd); if (!s) return (int)fail(9); address(a, len, 0, s->port); return 0; }
int setsockopt(int fd, int level, int name, const void *v, u32 n) { return 0; }
int ioctl(int fd, u64 what, ...) { return 0; }
int shutdown(int fd, int how) { int c = conn_of(fd); if (c < 0) return (int)fail(9); if (how) call(9, (u64)c, 0, 0, 0, 0); return 0; }
int close(int fd) {
    int c = conn_of(fd);
    if (c >= 0) { call(9, (u64)c, 1, 0, 0, 0); open_conn[c] = 0; want[c] = 0; }
    else if (socket_of(fd)) socket_of(fd)->used = 0;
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
        return fail(k == -1 ? 35 : 54);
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
        if (done) break;
        return fail(k == -1 ? 35 : 32);
    }
    return (i64)done;
}
i64 read(int fd, void *b, u64 n) { return fd >= FIRST_CONN ? recv(fd, b, n, 0) : fd == 0 ? 0 : fail(9); }
i64 write(int fd, const void *b, u64 n) {
    if (fd >= FIRST_CONN) return send(fd, b, n, 0);
    if (fd != 1 && fd != 2) return fail(9);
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
int fcntl(int fd, int what, ...) { return fd >= 0 && fd < FIRST_CONN + CONNS && what && what != 67 ? 0 : (int)fail(9); }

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
        __attribute__((aligned(256))) static u8 state[CONNS];
        int found = 0;
        for (int i = 0; i < 8 && found < max; i++) {
            Socket *s = &sockets[i];
            if (!s->used || !(s->want & 1)) continue;
            take(s);
            if (s->next >= 0) got[found++] = (Event){ .fd = (u64)(FIRST_LISTENER + i), .filter = -1 };
        }
        call(10, (u64)state, 0, 0, 0, 0);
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

// ---------- czego soos nie ma ----------
__attribute__((noreturn)) void abort(void) { give_up("program się poddał\n"); }
int getaddrinfo(const char *host, const char *port, const void *hint, void **out) { return 8; }
void freeaddrinfo(void *a) {}
const char *gai_strerror(int e) { return "nie ma DNS"; }
int stat(const char *p, void *s) { return (int)fail(2); }
int fstat(int fd, void *s) { return (int)fail(9); }
int fstatat(int fd, const char *p, void *s, int f) { return (int)fail(2); }
void *opendir(const char *p) { fail(2); return 0; }
void *readdir(void *d) { return 0; }
int closedir(void *d) { return 0; }
int dirfd(void *d) { return (int)fail(9); }
char *getcwd(char *b, u64 n) { fail(2); return 0; }
void *dlopen(const char *p, int f) { return 0; }
int dup(int fd) { return (int)fail(24); }
int pause(void) { sys_sleep(1000000000UL); return -1; }
int mincore(void *a, u64 n, char *v) { return (int)fail(78); }
int munmap(void *a, u64 n) { return 0; }
int getrlimit(int what, u64 *l) { l[0] = l[1] = CONNS; return 0; }
int setrlimit(int what, const u64 *l) { return 0; }
int strerror_r(int e, char *b, u64 n) {
    const char *s = e == 13 ? "nie ma zgody na ten port albo jest zajęty" : e == 2 ? "nie ma plików" : e == 12 ? "brak pamięci" : "błąd systemu";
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
