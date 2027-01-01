// Sprawdza na Macu przydział pamięci z library.c: losowe rozmiary, każdy kawałek trzyma swoją treść, a na końcu wszystko wraca.
#define malloc soos_malloc
#define calloc soos_calloc
#define realloc soos_realloc
#define free soos_free
#define posix_memalign soos_posix_memalign
#define exit soos_exit
#define _exit soos__exit
#include "library.c"
int printf(const char *s, ...);
void *valloc(unsigned long n);
__attribute__((noreturn)) void abort(void);
u64 heap, heap_start, heap_end, stack_end, stack_size;
char *argv_[4];
int argc_;
i64 sys_read(void *b, u64 n) { return 0; }
void sys_write(int fd, const u8 *b, u64 n) { printf("%.*s", (int)n, b); }
void sys_time(u64 *ns, u64 *unix_time) { *ns = *unix_time = 0; }
void sys_sleep(u64 ns) { }
u32 sys_random(void) { return 0; }
void sys_exit(int code) { abort(); }

static u32 rnd(void) { static u64 s = 7; s = s * 6364136223846793005UL + 1442695040888963407UL; return (u32)(s >> 33); }
#define MANY 300
static u8 *at[MANY], mark[MANY];
static u64 size[MANY];
static void check(u32 k) {
    for (u64 j = 0; j < size[k]; j += size[k] / 50 + 1) if (at[k][j] != mark[k]) { printf("kawałek %u ma cudzą treść\n", k); abort(); }
    if (size[k] && at[k][size[k] - 1] != mark[k]) { printf("kawałek %u ma cudzy koniec\n", k); abort(); }
}
int main(void) {
    u64 all = 96UL << 20, refused = 0;
    heap = heap_start = (u64)valloc(all); heap_end = heap + all;
    for (u32 i = 0; i < 400000; i++) {
        u32 k = rnd() % MANY, what = rnd() % 4;
        u64 n = rnd() % 3 ? rnd() % 3000 : rnd() % 8 ? rnd() % 200000 : rnd() % 8000000;
        void *p = 0;
        if (at[k]) check(k);
        if (at[k] && what) { free(at[k]); at[k] = 0; continue; }
        if (at[k]) { p = realloc(at[k], n); if (p) { at[k] = p; if (n < size[k]) size[k] = n; check(k); } }
        else if (what == 1) { u64 align = 16UL << rnd() % 11; if (posix_memalign(&p, align, n)) p = 0; if ((u64)p % align) { printf("zły początek\n"); abort(); } }
        else p = malloc(n);
        if (!p) { refused++; continue; }
        at[k] = p; size[k] = n; mark[k] = (u8)rnd(); memset(p, mark[k], n);
    }
    for (u32 k = 0; k < MANY; k++) free(at[k]);
    if (holes || big_start != heap_end) { printf("duże kawałki nie wróciły\n"); abort(); }
    if (malloc(all * 2) || malloc(~0UL) || malloc(~0UL - 20)) { printf("przydział większy niż pamięć\n"); abort(); }
    printf("pamięć: dobrze, odmowy z braku miejsca: %lu\n", refused);
    return 0;
}
