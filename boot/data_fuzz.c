// Sprawdza na Macu prawa do plików z boot/data.c i katalogi, które boot/files.c z nich składa. Uruchamia to boot/test.sh.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hw.h"
#include "data.h"
#undef FILES
#undef CACHE
static File table_room[MOST_FILES];
static u8 cache_room[CACHE_SIZE];
#define FILES table_room
#define CACHE cache_room
#include "data.c"
// Te nazwy ma też system, a tu chodzi o nasze.
#define open soos_open
#define stat soos_stat
#define lstat soos_lstat
#define fstat soos_fstat
#define fstatat soos_fstatat
#define dup soos_dup
#define pread soos_pread
#define lseek soos_lseek
#define realpath soos_realpath
#define getcwd soos_getcwd
#define opendir soos_opendir
#define readdir soos_readdir
#define closedir soos_closedir
#define dirfd soos_dirfd
#define mkdir soos_mkdir
#define rename soos_rename
#define unlink soos_unlink
#define fchmod soos_fchmod
#include "files.c"
#undef rename

static u64 seed = 88172645463325252UL;
static u32 rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return (u32)(seed >> 16); }
static void bad(const char *why, const char *a, const char *b) { printf("data_fuzz: %s: %s %s\n", why, a, b); exit(1); }

// ---------- dysk na niby ----------
static u8 image[3000000];
static u32 image_files;
static u64 image_sectors;
u32 hw_data_files(u64 *sectors) { *sectors = image_sectors; return image_files; }
int hw_data(u64 at, u8 *to, u32 n) {
    if (n % 512 || at + n / 512 > image_sectors) bad("odczyt za końcem danych", "", "");
    memcpy(to, image + at * 512, n);
    return 1;
}
void put_text(const char *s) { fputs(s, stdout); }
static Reads rights;
u64 call(u64 what, u64 a, u64 b, u64 c, u64 d, u64 *second) {
    // Tak samo jak jądro: najwyżej do końca strony.
    u64 left = 4096 - (what == 14 ? a : b) % 4096;
    if (what != 13 && left < sizeof(File)) bad("wpis na granicy stron", "", "");
    if (what == 12) return (u64)data_next(&rights, a, (File *)b);
    if (what == 13) return (u64)data_read(&rights, a, d, (u8 *)b, c < left ? c : left);
    return (u64)data_right(&rights, (const char *)a);
}

// ---------- maski ----------
static int slow(const char *m, const char *p, char before) {
    if (!*m) return before == '/' ? *p != 0 : !*p;
    if (*m == '*') return slow(m + 1, p, '*') || (*p && *p != '/' && slow(m, p + 1, '*'));
    return *p == *m && slow(m + 1, p + 1, *m);
}
static void random_path(char *to, const char *letters, u32 n) {
    u32 k = rnd() % 12;
    *to++ = '/';
    while (k--) *to++ = letters[rnd() % n];
    *to = 0;
}
static void masks(void) {
    u64 good = 0;
    for (int i = 0; i < 2000000; i++) {
        char m[20], p[20];
        random_path(m, "ab*/", 4); random_path(p, "aab/", 4);
        int a = fits(m, p), b = slow(m, p, 0);
        if (a != b) bad("maska liczy się inaczej", m, p);
        good += (u64)a;
    }
    static const struct { const char *mask, *path; int fits; } known[] = {
        { "/data/*.csv", "/data/a.csv", 1 }, { "/data/*.csv", "/data/x/a.csv", 0 }, { "/data/*.csv", "/data/a.csv.key", 0 }, { "/data/*.csv", "/data/.csv", 1 },
        { "/data/", "/data/x/y", 1 }, { "/data/", "/data", 0 }, { "/data/", "/database", 0 }, { "/data", "/data/a", 0 }, { "/", "/a", 1 }, { "/shop.db", "/shop.db", 1 }, { "/shop.db", "/shopxdb", 0 } };
    for (u32 i = 0; i < sizeof known / sizeof *known; i++) if (fits(known[i].mask, known[i].path) != known[i].fits) bad("zła maska", known[i].mask, known[i].path);
    printf("maski: 2000000 par, %lu pasuje\n", good);
}

// ---------- pliki ----------
static int by_name(const void *a, const void *b) { return strcmp(((const File *)a)->name, ((const File *)b)->name); }
static u8 content(u32 file, u64 at) { return (u8)(file * 31 + at * 7 + at / 251); }
static void make_image(void) {
    File *f = (File *)image;
    memset(image, 0, sizeof image);
    image_files = rnd() % 60;
    for (u32 i = 0; i < image_files; i++) {
        static const char *folders[] = { "/", "/data/", "/data/in/", "/data.old/", "/web/a/b/", "/data-x/", "/.env/", "/.env.old/" };
        snprintf(f[i].name, FILE_NAME, "%s%c%u.%s", folders[rnd() % 8], 'a' + rnd() % 3, i, rnd() % 2 ? "csv" : "txt");
    }
    // Hasła dwóch programów o podobnych nazwach i plik .env z projektu.
    static const char *secrets[] = { "/.env/site", "/.env/site2", "/.env" };
    for (u32 i = 0; i < 3 && i < image_files; i++) if (rnd() % 2) snprintf(f[i].name, FILE_NAME, "%s", secrets[i]);
    qsort(f, image_files, sizeof(File), by_name);
    u64 at = (image_files * sizeof(File) + 511) / 512;
    for (u32 i = 0; i < image_files; i++) {
        f[i].at = at;
        f[i].size = rnd() % 4 ? rnd() % 3000 : rnd() % 90000;
        for (u64 k = 0; k < f[i].size; k++) image[at * 512 + k] = content(i, k);
        at += (f[i].size + 511) / 512;
        if (at * 512 > sizeof image - 100000) f[i + 1 < image_files ? i + 1 : i].size = 0, image_files = i + 1;
    }
    image_sectors = at;
}
static u64 read_bytes, folders_seen, secrets_read;
// Hasła dostaje tylko ich program, w całości i tylko swoje.
static void passwords(void) {
    static const char *programs[] = { "site", "site2", "sit", "site3", "s" };
    for (u32 p = 0; p < 5; p++) {
        char name[40];
        snprintf(name, sizeof name, "/.env/%s", programs[p]);
        u32 i = 0;
        while (i < image_files && strcmp(((File *)image)[i].name, name)) i++;
        static u8 to[100000];
        u64 n = 0;
        i64 k;
        while ((k = data_secret(programs[p], n, to + n, 1 + rnd() % 4096)) > 0) n += (u64)k;
        if (i == image_files) { if (k != -1 || n) bad("hasła, których nie ma", name, ""); continue; }
        if (k || n != ((File *)image)[i].size) bad("hasła mają inną długość", name, "");
        for (u64 b = 0; b < n; b++) if (to[b] != content(i, b)) bad("hasła mają inną treść", name, "");
        secrets_read++;
    }
}
// Przechodzi katalog razem z podkatalogami i zwraca liczbę plików.
static u32 walk(const char *path) {
    u32 n = 0;
    Folder *d = opendir(path);
    if (!d) bad("nie otwiera katalogu", path, "");
    folders_seen++;
    char last[300] = "";
    for (void *e; (e = readdir(d));) {
        const char *name = (char *)e + 21;
        u8 s[144];
        char full[600];
        snprintf(full, sizeof full, "%s/%s", path, name);
        if (!strcmp(name, last)) bad("nazwa dwa razy", path, name);
        snprintf(last, sizeof last, "%s", name);
        if (stat(full, s)) bad("nazwa z katalogu nie istnieje", full, "");
        int folder = (s[5] & 0x40) != 0;
        if (folder != (((u8 *)e)[20] == 4)) bad("zły rodzaj", full, "");
        n += folder ? walk(full) : 1;
    }
    closedir(d);
    return n;
}
static void files(void) {
    for (int round = 0; round < 3000; round++) {
        make_image();
        // Jak zaraz po starcie, więc nic nie zostaje z poprzedniej rundy.
        memset(piece_at, 0, sizeof piece_at);
        count = 0; table_read = 0; listed = 0; loaded = 0;
        rights.count = 0;
        static const char *some[] = { "/", "/data/", "/data/*.csv", "/*", "/data/in/b*", "/web/", "/data-x/a1.txt", "/*/*.txt", "/.env/", "/.env/site", "/.env", "/.env/*" };
        for (u32 i = rnd() % 3 + 1; i; i--) { const char *m = some[rnd() % 12]; if (!reads_add(&rights, (const u8 *)m, strlen(m))) bad("nie przyjął maski", m, ""); }
        u32 may = 0;
        for (u32 i = 0; i < image_files; i++) {
            const File *f = &((File *)image)[i];
            int ok = 0;
            for (u32 k = 0; k < rights.count; k++) ok |= slow(rights.mask[k], f->name, 0);
            if (!strcmp(f->name, "/.env") || !strncmp(f->name, "/.env/", 6)) ok = 0;
            may += (u32)ok;
            int fd = open(f->name + rnd() % 2, 0);
            if ((fd >= 0) != ok) bad("prawo i otwarcie się różnią", f->name, rights.mask[0]);
            if (!ok) { if (*__error() != NOT_ALLOWED) bad("powinno być nie wolno", f->name, rights.mask[0]); continue; }
            static u8 to[100000];
            u64 n = 0, step = 1 + rnd() % 20000;
            for (i64 k; (k = file_read(fd, to + n, step)) != 0; n += (u64)k) if (k < 0) bad("nie czyta", f->name, "");
            if (n != f->size || lseek(fd, 0, 1) != (i64)n || lseek(fd, 0, 2) != (i64)n) bad("inna długość", f->name, "");
            for (u64 k = 0; k < n; k++) if (to[k] != content(i, k)) bad("inna treść", f->name, "");
            u64 from = rnd() % (n + 10);
            i64 k = pread(fd, to, 500, (i64)from);
            if (k != (from >= n ? 0 : n - from < 500 ? (i64)(n - from) : 500) || (k > 0 && to[0] != content(i, from))) bad("pread", f->name, "");
            if (file_close(fd) || file_close(fd) != -1) bad("close", f->name, "");
            if (open(f->name, 1) != -1 || open(f->name, 0x200) != -1) bad("otwiera do zapisu", f->name, "");
            read_bytes += n;
        }
        if (walk(rnd() % 2 ? "." : "/") != may) bad("katalogi nie mają wszystkich plików", rights.mask[0], "");
        passwords();
        if (data_right(&rights, "/.env") || data_right(&rights, "/.env/") || data_right(&rights, "/.env/site")) bad("prawo do haseł", rights.mask[0], "");
        char to[1024];
        if (!realpath("data/../web//./..", to) || strcmp(to, "/")) bad("realpath", to, "");
    }
    for (int i = 0; i < 200000; i++) {
        char p[20], to[1024];
        random_path(p, "ab./", 4);
        if (realpath(p + rnd() % 2, to) && (to[0] != '/' || strstr(to, "//") || strstr(to, "/./") || strstr(to, "/../"))) bad("zła pełna ścieżka", p, to);
    }
    printf("pliki: %lu bajtów, %lu katalogów, %lu razy hasła\n", read_bytes, folders_seen, secrets_read);
}
int main(void) { masks(); files(); }
