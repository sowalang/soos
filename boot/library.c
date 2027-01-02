// Funkcje, których program w Sowie oczekuje od systemu. Mają je dwa miejsca: jądro (dla soos) i każdy program z osobna.
// To, co wymaga sprzętu albo jądra, jest w kernel.c i app.c pod nazwami sys_.
#include "library.h"
#define WEAK __attribute__((weak))   // programy mają w innym pliku pełniejszą wersję

// ---------- pamięć ----------
void *memcpy(void *d, const void *s, u64 n) { u8 *a = d; const u8 *b = s; while (n >= 8) { *(u64 *)a = *(const u64 *)b; a += 8; b += 8; n -= 8; } while (n--) *a++ = *b++; return d; }
void *memmove(void *d, const void *s, u64 n) {
    u8 *a = d; const u8 *b = s;
    if (a == b || n == 0) return d;
    if (a < b || a >= b + n) { while (n--) { *a++ = *b++; __asm__ volatile("" : : : "memory"); } }
    else { while (n--) { a[n] = b[n]; __asm__ volatile("" : : : "memory"); } }
    return d;
}
void *memset(void *d, int c, u64 n) { u8 *a = d; while (n--) { *a++ = (u8)c; __asm__ volatile("" : : : "memory"); } return d; }
void bzero(void *d, u64 n) { memset(d, 0, n); }
int memcmp(const void *x, const void *y, u64 n) { const u8 *a = x, *b = y; for (; n--; a++, b++) if (*a != *b) return *a - *b; return 0; }
void *memchr(const void *s, int c, u64 n) { const u8 *a = s; for (; n--; a++) if (*a == (u8)c) return (void *)a; return 0; }
u64 strlen(const char *s) { u64 n = 0; while (s[n]) n++; return n; }

static int err;
int *__error(void) { return &err; }

// Małe kawałki mają rozmiary w potęgach dwójki i leżą od początku sterty. Duże leżą od jej końca, a wolni sąsiedzi się łączą.
// Przed każdym kawałkiem stoi 16 bajtów: jego początek i klasa, a przy dużym zamiast klasy rozmiar.
#define BIG 65536UL
typedef struct Hole { u64 size; struct Hole *next; } Hole;
static u64 spare[48], big_start;
static Hole *holes;             // po kolei według adresów
static int class_of(u64 n) { int c = 5; while ((1UL << c) < n) c++; return c; }
static u64 take_big(u64 n) {
    if (!big_start) big_start = heap_end;
    for (Hole **h = &holes; *h; h = &(*h)->next) {
        if ((*h)->size < n) continue;
        u64 b = (u64)*h + (*h)->size - n;
        if (b == (u64)*h) *h = (*h)->next; else (*h)->size -= n;
        return b;
    }
    if (n > big_start - heap) return 0;
    return big_start -= n;
}
static void free_big(u64 b, u64 n) {
    Hole **h = &holes, *before = 0;
    while (*h && (u64)*h < b) { before = *h; h = &(*h)->next; }
    Hole *x = (Hole *)b, *after = *h;
    *x = (Hole){ n, after };
    *h = x;
    if (after && b + n == (u64)after) { x->size += after->size; x->next = after->next; }
    if (before && (u64)before + before->size == b) { before->size += x->size; before->next = x->next; }
    if (holes && (u64)holes == big_start) { big_start += holes->size; holes = holes->next; }
}
static void *take(u64 align, u64 n) {
    if (align < 16) align = 16;
    u64 extra = align > 16 ? align : 0, b, c;
    if (n > heap_end - heap_start || extra > heap_end - heap_start) { err = 12; return 0; }
    n += 16 + extra;
    if (n >= BIG) { c = (n + 4095) & ~4095UL; b = take_big(c); }
    else {
        c = (u64)class_of(n);
        b = spare[c];
        if (b) spare[c] = *(u64 *)b;
        else if (heap + (1UL << c) <= (big_start ? big_start : heap_end)) { b = heap; heap += 1UL << c; }
    }
    if (!b) { err = 12; return 0; }
    u64 p = (b + 16 + align - 1) & ~(align - 1);
    ((u64 *)p)[-2] = b; ((u64 *)p)[-1] = c;
    return (void *)p;
}
void *malloc(u64 n) { return take(16, n); }
void free(void *p) { if (!p) return; u64 b = ((u64 *)p)[-2], c = ((u64 *)p)[-1]; if (c >= BIG) { free_big(b, c); return; } *(u64 *)b = spare[c]; spare[c] = b; }
void *calloc(u64 n, u64 m) { u64 t; if (__builtin_mul_overflow(n, m, &t)) { err = 12; return 0; } void *p = malloc(t); if (p) memset(p, 0, t); return p; }
void *realloc(void *p, u64 n) {
    if (!p) return malloc(n);
    u64 c = ((u64 *)p)[-1], room = ((u64 *)p)[-2] + (c >= BIG ? c : 1UL << c) - (u64)p;
    if (n <= room) return p;
    void *q = malloc(n);
    if (q) { memcpy(q, p, room); free(p); }
    return q;
}
int posix_memalign(void **out_p, u64 a, u64 n) { void *p = take(a, n); if (!p) return 12; *out_p = p; return 0; }
// Pod stały adres (0x10) Rust prosi tylko o stronę ochronną na końcu własnego stosu, a soos i tak pilnuje tego końca.
void *mmap(void *a, u64 n, int prot, int flags, int fd, i64 off) { if (flags & 0x10) return a; if (fd >= 0) { err = 78; return (void *)-1; } void *p = take(16384, n); if (!p) return (void *)-1; return memset(p, 0, n); }
int mprotect(void *a, u64 n, int prot) { return 0; }

// ---------- wejście i wyjście ----------
WEAK i64 read(int fd, void *b, u64 n) { if (fd != 0) { err = 9; return -1; } return sys_read(b, n); }
WEAK i64 write(int fd, const void *b, u64 n) { if (fd != 1 && fd != 2) { err = 9; return -1; } sys_write(fd, b, n); return (i64)n; }
int isatty(int fd) { return fd >= 0 && fd <= 2; }
WEAK int fcntl(int fd, int cmd, ...) { if (fd >= 0 && fd <= 2) return 0; err = 9; return -1; }
// Plików jeszcze nie ma, więc otwarcie zawsze się nie udaje.
WEAK int open(const char *p, int f, ...) { err = 2; return -1; }
WEAK i64 lseek(int fd, i64 o, int w) { err = 29; return -1; }
WEAK i64 pread(int fd, void *b, u64 n, i64 o) { err = 9; return -1; }
WEAK int poll(void *f, u32 n, int t) { return 0; }
__attribute__((noreturn)) void _exit(int c) { sys_exit(c); }
__attribute__((noreturn)) void exit(int c) { sys_exit(c); }

// ---------- czas ----------
struct timespec { i64 sec, nsec; };
int clock_gettime(int id, struct timespec *t) {
    u64 ns, unix_time;
    sys_time(&ns, &unix_time);
    t->sec = id == 0 ? (i64)unix_time : (i64)(ns / 1000000000UL); t->nsec = (i64)(ns % 1000000000UL);
    return 0;
}
int nanosleep(const struct timespec *t, struct timespec *left) { sys_sleep((u64)t->sec * 1000000000UL + (u64)t->nsec); if (left) left->sec = left->nsec = 0; return 0; }
i64 time(i64 *t) { u64 ns, s; sys_time(&ns, &s); if (t) *t = (i64)s; return (i64)s; }
struct tm { int sec, min, hour, mday, mon, year, wday, yday, isdst; i64 gmtoff; const char *zone; };
struct tm *gmtime_r(const i64 *t, struct tm *r) {
    i64 d = *t / 86400, s = *t % 86400, z = d + 719468, era = z / 146097, doe = z - era * 146097;
    i64 yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    int m = (int)(mp < 10 ? mp + 3 : mp - 9);
    i64 y = yoe + era * 400 + (m <= 2);
    r->sec = (int)(s % 60); r->min = (int)(s / 60 % 60); r->hour = (int)(s / 3600);
    r->mday = (int)(doy - (153 * mp + 2) / 5 + 1); r->mon = m - 1; r->year = (int)(y - 1900);
    r->wday = (int)((d + 4) % 7); r->yday = 0; r->isdst = 0; r->gmtoff = 0; r->zone = "UTC";
    return r;
}
struct tm *localtime_r(const i64 *t, struct tm *r) { return gmtime_r(t, r); }

// ---------- proces ----------
char *argv_[4];
int argc_;
static char **argvp = argv_;
int *_NSGetArgc(void) { return &argc_; }
char ***_NSGetArgv(void) { return &argvp; }
// Program działa w jednym wątku, więc SOWA_THREADS=1.
WEAK char *getenv(const char *k) { const char *w = "SOWA_THREADS"; while (*k && *k == *w) k++, w++; return *k == *w ? "1" : 0; }
int signal(int s, void *h) { return 0; }
int sigaction(int s, const void *a, void *o) { return 0; }
int sigaltstack(const void *a, void *o) { return 0; }
char *strerror(int e) { return "blad systemu"; }
WEAK void *dlsym(void *h, const char *n) { return 0; }
i64 sysconf(int n) { return n == 29 ? 16384 : 1; }
int getentropy(void *b, u64 n) {
    u8 *a = b;
    if (n > 256) { err = 5; return -1; }
    while (n) { u32 v = sys_random(); for (int i = 0; i < 4 && n; i++, n--, v >>= 8) *a++ = (u8)v; }
    return 0;
}
WEAK u64 pthread_self(void) { return 1; }
void *pthread_get_stackaddr_np(u64 t) { return (void *)stack_end; }
u64 pthread_get_stacksize_np(u64 t) { return stack_size; }
WEAK int pthread_create(void *t, void *a, void *f, void *x) { return 35; }
int pthread_attr_init(void *a) { return 0; }
int pthread_attr_destroy(void *a) { return 0; }
int pthread_attr_setstack(void *a, void *s, u64 n) { return 0; }
int pthread_mutex_init(void *m, void *a) { return 0; }
int pthread_mutex_lock(void *m) { return 0; }
int pthread_mutex_unlock(void *m) { return 0; }
int pthread_cond_init(void *c, void *a) { return 0; }
int pthread_cond_signal(void *c) { return 0; }
int pthread_cond_wait(void *c, void *m) { return 0; }
static void stop_with(const char *s, int code) { sys_write(1, (const u8 *)s, strlen(s)); sys_exit(code); }
WEAK void _Unwind_Resume(void *e) { stop_with("unwind\n", 71); }
void missing(void) { stop_with("program woła funkcję, której nie ma\n", 72); }
