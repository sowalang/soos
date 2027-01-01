// Procesor i pamięć jako moduł Wasm. Urządzenia ma machine.js.
// Obiekt z clanga działa w przeglądarce bez linkera: nic nie eksportuje, ale funkcja, której adres ktoś wziął, trafia do tablicy funkcji, a stamtąd bierze ją JavaScript.
#include "cpu.c"

// Pamięć modułu: dane i stos do 64 KB, potem State, od 192 KB okno na dane z JavaScriptu, a od 256 KB kawałki pamięci maszyny.
#define WINDOW ((u8 *)0x30000)
#define WINDOW_SIZE 0x10000u
_Static_assert(65536 + sizeof(State) <= 0x30000, "State wchodzi na okno");

double milliseconds(void);
u32 read_device(u32 at);
void write_device(u32 at, u32 v);
static u64 now(void) { return (u64)(milliseconds() * (FREQUENCY / 1000)); }
static u32 device_read(u32 at) { return read_device(at); }
static void device_write(u32 at, u32 v) { write_device(at, v); }
static u8 *new_block(u32 k) {
    (void)k;
    uptr at = __builtin_wasm_memory_grow(0, 32);
    return at == ~(uptr)0 ? 0 : (u8 *)(at << 16);
}
enum { START, RUN, PUT, GET, EXIT_CODE };
static u32 call(u32 what, u32 a, u32 b, u32 c) {
    const u64 *w = (const u64 *)WINDOW;
    if (what == START) { reset(w[0], w[1], w[2]); return 0; }
    if (what == RUN) return run(now() + a * (FREQUENCY / 1000));
    if (what == EXIT_CODE) return S->code;
    // PUT i GET: c bajtów między oknem a adresem b:a, zawsze w jednym kawałku 2 MB.
    u64 pa = (u64)b << 32 | a;
    if (c > WINDOW_SIZE || (pa & 0x1fffff) + c > 0x200000) return 0;
    u8 *p = host(pa, what == PUT);
    if (!p) return 0;
    if (what == GET && !S->blocks[block_of(pa)]) { for (u32 k = 0; k < c; k++) WINDOW[k] = 0; return 1; }
    for (u32 k = 0; k < c; k++) if (what == PUT) p[k] = WINDOW[k]; else WINDOW[k] = p[k];
    return 1;
}
__attribute__((used)) u32 (*const entry)(u32, u32, u32, u32) = call;
