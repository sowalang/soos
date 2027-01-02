// Pliki, które tools/pack dołożył do obrazu. Jądro umie je tylko czytać i przy każdym odczycie sprawdza, czy program ma do tego pliku prawo.
#include "hw.h"
#include "data.h"

// Maska to cała ścieżka pliku, katalog z / na końcu, czyli wszystko w nim, albo ścieżka z *. Gwiazdka nie przechodzi przez /.
int fits(const char *mask, const char *path) {
    const char *star = 0, *from = 0;
    for (;;) {
        if (!*mask && mask[-1] == '/') return *path != 0;
        if (*mask == '*') { star = ++mask; from = path; continue; }
        if (*path && *mask == *path) { mask++; path++; continue; }
        if (!*mask && !*path) return 1;
        // Nie pasuje, więc ostatnia gwiazdka bierze o jeden znak więcej.
        if (!star || !*from || *from == '/') return 0;
        mask = star; path = ++from;
    }
}
int reads_add(Reads *r, const u8 *mask, u64 n) {
    if (r->count == MASKS || n == 0 || n >= MASK || mask[0] != '/') return 0;
    memcpy(r->mask[r->count], mask, n);
    r->mask[r->count++][n] = 0;
    return 1;
}
// Hasła programów: plik .env z projektu i katalog /.env na dysku.
static int secret(const char *path) { const char *s = "/.env"; while (*s && *path == *s) path++, s++; return !*s && (!*path || *path == '/'); }
static int allowed(const Reads *r, const char *path) {
    if (secret(path)) return 0;
    for (u32 i = 0; i < r->count; i++) if (fits(r->mask[i], path)) return 1;
    return 0;
}
int data_right(const Reads *r, const char *path) {
    if (secret(path)) return 0;
    if (allowed(r, path)) return 1;
    u64 n = strlen(path);
    if (n && path[n - 1] == '/') n--;
    // Katalog, od którego zaczyna się maska, albo któryś nad nim.
    for (u32 i = 0; i < r->count; i++) {
        const char *m = r->mask[i];
        u64 k = 0;
        while (k < n && m[k] && m[k] != '*' && m[k] == path[k]) k++;
        if (k == n && m[k] == '/') return 2;
    }
    return 0;
}

// ---------- tablica plików ----------
static u32 count;
static int table_read;
static void read_table(void) {
    u64 sectors;
    table_read = 1;
    u32 n = hw_data_files(&sectors);
    if (!n) return;
    if (n > MOST_FILES || !hw_data(0, (u8 *)FILES, (n * (u32)sizeof(File) + 511) & ~511u)) { put_text("soos: nie mogę przeczytać listy plików z dysku\n"); return; }
    for (u32 i = 0; i < n; i++) {
        File *f = &FILES[i];
        if (f->name[0] != '/' || f->name[FILE_NAME - 1] || f->at > sectors || f->size > (sectors - f->at) * 512) { put_text("soos: lista plików na dysku jest uszkodzona\n"); return; }
    }
    count = n;
}
i64 data_next(const Reads *r, u64 i, File *to) {
    if (!table_read) read_table();
    for (; i < count; i++) {
        if (!allowed(r, FILES[i].name)) continue;
        *to = FILES[i];
        to->at = i;
        return (i64)i;
    }
    return -1;
}

// Ostatnio czytane kawałki dysku. Każdy ma jedno stałe miejsce, więc nowy po prostu zastępuje stary.
#define PIECE 16384u
#define PIECES (CACHE_SIZE / PIECE)
static u64 piece_at[PIECES];    // numer kawałka plus 1, a 0 to puste miejsce
static const u8 *piece(u64 number, u32 n) {
    u64 k = number % PIECES;
    u8 *to = CACHE + k * PIECE;
    if (piece_at[k] == number + 1) return to;
    piece_at[k] = 0;
    if (!hw_data(number * (PIECE / 512), to, n)) return 0;
    piece_at[k] = number + 1;
    return to;
}
static i64 read_file(const File *f, u64 at, u8 *to, u64 n) {
    if (at >= f->size) return 0;
    if (n > f->size - at) n = f->size - at;
    u64 sectors, place = f->at * 512 + at, in = place % PIECE, number = place / PIECE;
    hw_data_files(&sectors);
    u64 left = sectors * 512 - number * PIECE;
    const u8 *from = piece(number, left < PIECE ? (u32)left : PIECE);
    if (!from) return -1;
    if (n > PIECE - in) n = PIECE - in;
    memcpy(to, from + in, n);
    return (i64)n;
}
i64 data_read(const Reads *r, u64 file, u64 at, u8 *to, u64 n) {
    if (!table_read) read_table();
    return file < count && allowed(r, FILES[file].name) ? read_file(&FILES[file], at, to, n) : -1;
}
i64 data_secret(const char *program, u64 at, u8 *to, u64 n) {
    if (!table_read) read_table();
    u64 size = strlen(program) + 1;
    for (u32 i = 0; i < count; i++) if (!memcmp(FILES[i].name, "/.env/", 6) && !memcmp(FILES[i].name + 6, program, size)) return read_file(&FILES[i], at, to, n);
    return -1;
}
