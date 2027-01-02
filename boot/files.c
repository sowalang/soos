// Pliki dla programu, tylko do odczytu. Jądro pokazuje programowi jedynie te, na które zgodził się człowiek, a tutaj powstają z nich katalogi.
// Ścieżka zaczyna się od katalogu projektu: data/a.csv i /data/a.csv to ten sam plik.
#include "files.h"
#include "data.h"

extern u64 call(u64 what, u64 a, u64 b, u64 c, u64 d, u64 *second);
int *__error(void);
void *malloc(u64 n);
void *realloc(void *p, u64 n);
void free(void *p);
static i64 fail(int code) { *__error() = code; return -1; }
enum { NOT_ALLOWED = 1, NO_FILE = 2, BROKEN = 5, BAD_FILE = 9, NO_MEMORY = 12, NOT_FOLDER = 20, FOLDER = 21, TOO_MANY = 24, BAD = 22, ONLY_READ = 30, TOO_LONG = 63 };

// ---------- lista ----------
// Pliki są ułożone po bajtach ścieżki, więc pliki z jednego katalogu leżą obok siebie.
static File *list;
static u32 listed;
static int loaded;
static int load(void) {
    __attribute__((aligned(256))) static File f;
    u32 room = 0;
    for (u64 i = 0; !loaded && (i64)call(12, i, (u64)&f, 0, 0, 0) >= 0; i = f.at + 1) {
        if (listed == room) {
            File *more = realloc(list, (room = room ? 2 * room : 16) * sizeof(File));
            if (!more) { listed = 0; return (int)fail(NO_MEMORY); }
            list = more;
        }
        list[listed++] = f;
    }
    loaded = 1;
    return 0;
}
// Pierwszy plik, którego ścieżka nie jest mniejsza od podanej.
static u32 first(const char *name) {
    u32 low = 0, high = listed;
    while (low < high) {
        u32 mid = (low + high) / 2;
        const u8 *a = (const u8 *)list[mid].name, *b = (const u8 *)name;
        while (*a && *a == *b) a++, b++;
        if (*a < *b) low = mid + 1; else high = mid;
    }
    return low;
}
static int starts(u32 i, const char *with, u64 n) { return i < listed && !memcmp(list[i].name, with, n); }

// Pełna ścieżka bez . i .. oraz bez / na końcu, więc katalog główny to pusty tekst.
static i64 place(const char *p, char *to) {
    u64 n = 0;
    if (!*p) return fail(NO_FILE);
    while (*p) {
        while (*p == '/') p++;
        const char *from = p;
        while (*p && *p != '/') p++;
        u64 k = (u64)(p - from);
        if (k == 0 || (k == 1 && from[0] == '.')) continue;
        if (k == 2 && from[0] == '.' && from[1] == '.') {
            while (n && to[--n] != '/') {}
            continue;
        }
        if (n + k + 3 > FILE_NAME) return fail(TOO_LONG);
        to[n++] = '/';
        memcpy(to + n, from, k);
        n += k;
    }
    to[n] = 0;
    return (i64)n;
}
// 1: plik o numerze at z listy, 2: katalog, a at to jego pierwszy plik, -1: błąd. Na koniec path, gdy to katalog, trafia /.
static int find(const char *p, char *path, u32 *at) {
    i64 n = place(p, path);
    if (n < 0 || load()) return -1;
    *at = first(path);
    if (n && starts(*at, path, (u64)n + 1)) return 1;
    path[n] = '/'; path[n + 1] = 0;
    *at = first(path);
    if (n == 0 || starts(*at, path, (u64)n + 1)) return 2;
    path[n] = 0;
    // Jądro wie, czy tu nic nie ma, czy programowi nie wolno tu zaglądać.
    __attribute__((aligned(256))) static char asked[sizeof(File)];
    memcpy(asked, path, (u64)n + 1);
    return (int)fail(call(14, (u64)asked, 0, 0, 0, 0) ? NO_FILE : NOT_ALLOWED);
}

// ---------- opis pliku ----------
static int describe(u8 *s, const File *f) {
    memset(s, 0, 144);
    u32 mode = f ? 0100444 : 040555, page = 16384;
    u64 number = f ? f->at + 3 : 2, size = f ? f->size : 0, blocks = (size + 511) / 512;
    s[0] = 1;
    s[4] = (u8)mode; s[5] = (u8)(mode >> 8);
    s[6] = 1;
    memcpy(s + 8, &number, 8);
    memcpy(s + 96, &size, 8);
    memcpy(s + 104, &blocks, 8);
    memcpy(s + 112, &page, 4);
    return 0;
}
int stat(const char *p, void *s) {
    char path[FILE_NAME + 1];
    u32 at;
    int kind = find(p, path, &at);
    return kind < 0 ? -1 : describe(s, kind == 1 ? &list[at] : 0);
}
int lstat(const char *p, void *s) { return stat(p, s); }
char *realpath(const char *p, char *to) __asm__("_realpath$DARWIN_EXTSN");
char *realpath(const char *p, char *to) {
    char path[FILE_NAME + 1];
    u32 at;
    int kind = find(p, path, &at);
    if (kind < 0) return 0;
    u64 n = strlen(path);
    if (kind == 2 && n > 1) path[--n] = 0;
    if (!to && !(to = malloc(1024))) { fail(NO_MEMORY); return 0; }
    return memcpy(to, path, n + 1);
}
char *getcwd(char *b, u64 n) { if (!b || n < 2) { fail(BAD); return 0; } b[0] = '/'; b[1] = 0; return b; }

// ---------- otwarte pliki ----------
typedef struct { int used; u32 file; u64 at; } Opened;
static Opened opened[FILES_OPEN];
static Opened *opened_at(int fd) { return fd >= FIRST_FILE && fd < FIRST_FILE + FILES_OPEN && opened[fd - FIRST_FILE].used ? &opened[fd - FIRST_FILE] : 0; }
static int add(Opened o) {
    for (int i = 0; i < FILES_OPEN; i++) if (!opened[i].used) { opened[i] = o; return FIRST_FILE + i; }
    return (int)fail(TOO_MANY);
}
int open(const char *p, int how, ...) {
    char path[FILE_NAME + 1];
    u32 at;
    // Zapis i dopisywanie, O_CREAT i O_TRUNC.
    if (how & (3 | 0x200 | 0x400)) return (int)fail(ONLY_READ);
    int kind = find(p, path, &at);
    return kind < 0 ? -1 : kind == 2 ? (int)fail(FOLDER) : add((Opened){ 1, at, 0 });
}
int dup(int fd) { Opened *o = opened_at(fd); return o ? add(*o) : (int)fail(BAD_FILE); }
int file_close(int fd) { Opened *o = opened_at(fd); if (!o) return (int)fail(BAD_FILE); o->used = 0; return 0; }
i64 pread(int fd, void *b, u64 n, i64 at) {
    Opened *o = opened_at(fd);
    if (!o) return fail(BAD_FILE);
    if (at < 0) return fail(BAD);
    u64 done = 0;
    while (done < n) {
        // Jądro daje najwyżej do końca strony pamięci.
        i64 k = (i64)call(13, list[o->file].at, (u64)b + done, n - done, (u64)at + done, 0);
        if (k < 0 && !done) return fail(BROKEN);
        if (k <= 0) break;
        done += (u64)k;
    }
    return (i64)done;
}
i64 file_read(int fd, void *b, u64 n) {
    Opened *o = opened_at(fd);
    i64 k = pread(fd, b, n, o ? (i64)o->at : 0);
    if (k > 0) o->at += (u64)k;
    return k;
}
i64 lseek(int fd, i64 by, int from) {
    Opened *o = opened_at(fd);
    if (!o) return fail(29);
    i64 start = from == 0 ? 0 : from == 1 ? (i64)o->at : from == 2 ? (i64)list[o->file].size : -1, to;
    if (start < 0 || __builtin_add_overflow(start, by, &to) || to < 0) return fail(BAD);
    o->at = (u64)to;
    return to;
}
int fstat(int fd, void *s) { Opened *o = opened_at(fd); return o ? describe(s, &list[o->file]) : (int)fail(BAD_FILE); }

// ---------- katalogi ----------
typedef struct { char path[FILE_NAME + 1]; u32 at; struct { u64 number, place; unsigned short size, length; u8 kind; char name[FILE_NAME + 3]; } entry; } Folder;
void *opendir(const char *p) {
    Folder *d = malloc(sizeof(Folder));
    if (!d) { fail(NO_MEMORY); return 0; }
    int kind = find(p, d->path, &d->at);
    if (kind == 2) return d;
    if (kind == 1) fail(NOT_FOLDER);
    free(d);
    return 0;
}
void *readdir(void *folder) {
    Folder *d = folder;
    u64 n = strlen(d->path), k = 0;
    if (!starts(d->at, d->path, n)) return 0;
    const char *name = list[d->at].name + n;
    while (name[k] && name[k] != '/') k++;
    memset(&d->entry, 0, sizeof d->entry);
    d->entry.number = d->at + 3;
    d->entry.size = sizeof d->entry;
    d->entry.length = (unsigned short)k;
    d->entry.kind = name[k] ? 4 : 8;
    memcpy(d->entry.name, name, k);
    // Katalog ma na liście tyle wierszy, ile plików, a tu jeden.
    u32 i = d->at++;
    while (name[k] && d->at < listed && !memcmp(list[d->at].name, list[i].name, n + k + 1)) d->at++;
    return &d->entry;
}
int closedir(void *d) { free(d); return 0; }
int dirfd(void *d) { return (int)fail(BAD_FILE); }
int fstatat(int fd, const char *p, void *s, int how) { return fd == -2 || *p == '/' ? stat(p, s) : (int)fail(BAD_FILE); }

// ---------- zapis ----------
int mkdir(const char *p, int mode) { return (int)fail(ONLY_READ); }
int rename(const char *from, const char *to) { return (int)fail(ONLY_READ); }
int unlink(const char *p) { return (int)fail(ONLY_READ); }
int fchmod(int fd, int mode) { return (int)fail(ONLY_READ); }
