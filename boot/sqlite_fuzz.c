// Porównuje boot/sqlite.c ze zwykłym SQLite na losowych bazach, a potem psuje pliki i patrzy, czy czytnik nie wychodzi poza pamięć. Uruchamia to boot/test.sh.
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define dlopen soos_dlopen
#define dlsym soos_dlsym
#include "sqlite.c"

static u64 seed = 88172645463325252UL;
static u32 rnd(void) { seed ^= seed << 13; seed ^= seed >> 7; seed ^= seed << 17; return (u32)(seed >> 16); }
static void bad(const char *why) { printf("sqlite_fuzz: %s\n", why); exit(1); }
static const char *GET_SQL = "SELECT value FROM sowa_kv WHERE collection = ?1 AND key = ?2", *ALL_SQL = "SELECT value, key FROM sowa_kv WHERE collection = ?1 ORDER BY key";
static void must(sqlite3 *db, const char *sql) { char *e = 0; if (sqlite3_exec(db, sql, 0, 0, &e)) { printf("%s: %s\n", sql, e); exit(1); } }

static char big[70000];
static u32 make_key(char *to, u32 i) {
    u32 n = (u32)snprintf(to, 100, i % 3 ? "%u" : "klucz-żółw-%u", i * 2654435761u % 100000);
    // Co jakiś czas klucz, który nie mieści się na jednej stronie.
    if (i % 41 == 0) { u32 more = 200 + i * 37 % 3000; memset(to + n, 'k', more); n += more; }
    // I klucze o każdej długości, przy której wpis przestaje się mieścić na stronie.
    if (i % 7 == 3) { u32 more = i * 13 % 1100; memset(to + n, 'm', more); n += more; }
    if (i == 5) n = 0;
    return n;
}
static const char *names[] = { "User", "Use", "Users", "", "Zażółć" };

// edges: zamiast losowych zmian wartości o każdej długości po kolei.
static void make(const char *file, int page, int rows, int reserve, int vacuum, int edges) {
    sqlite3 *db;
    char sql[200], key[4000];
    remove(file);
    if (sqlite3_open(file, &db)) bad("SQLite nie otworzył bazy");
    if (reserve) sqlite3_file_control(db, 0, SQLITE_FCNTL_RESERVE_BYTES, &reserve);
    snprintf(sql, sizeof sql, "PRAGMA page_size = %d; PRAGMA synchronous = OFF", page);
    must(db, sql);
    must(db, "CREATE TABLE inna (a INTEGER PRIMARY KEY, b TEXT); INSERT INTO inna VALUES (1, 'x')");
    must(db, "PRAGMA journal_mode = WAL");
    must(db, "CREATE TABLE IF NOT EXISTS sowa_kv (collection TEXT NOT NULL, key TEXT NOT NULL, value TEXT NOT NULL, PRIMARY KEY (collection, key))");
    must(db, "BEGIN");
    sqlite3_stmt *in, *out;
    sqlite3_prepare_v2(db, "INSERT INTO sowa_kv VALUES (?1, ?2, ?3) ON CONFLICT (collection, key) DO UPDATE SET value = excluded.value", -1, &in, 0);
    sqlite3_prepare_v2(db, "DELETE FROM sowa_kv WHERE collection = ?1 AND key = ?2", -1, &out, 0);
    for (int i = 0; i < rows; i++) {
        u32 k = rnd() % (u32)(rows + 1), n = rnd() % 20 ? rnd() % 200 : rnd() % 3 ? (u32)page - rnd() % 120 : rnd() % sizeof big;
        if (edges) { k = (u32)i; n = (u32)(i % (2 * page + 100)); }
        sqlite3_stmt *s = edges || rnd() % 5 ? in : out;
        for (u32 j = 0; j < n; j += 97) big[j] = (char)('a' + rnd() % 26);
        sqlite3_bind_text(s, 1, names[k % 5], -1, SQLITE_STATIC);
        sqlite3_bind_text(s, 2, key, (int)make_key(key, k), SQLITE_STATIC);
        if (s == in) sqlite3_bind_text(s, 3, big, (int)n, SQLITE_STATIC);
        if (sqlite3_step(s) != SQLITE_DONE) bad("SQLite nie zapisał wiersza");
        sqlite3_reset(s);
    }
    must(db, "COMMIT");
    sqlite3_finalize(in); sqlite3_finalize(out);
    if (vacuum) must(db, "VACUUM");
    if (sqlite3_close(db)) bad("SQLite nie zamknął bazy");
}

typedef struct { void *open, *close, *prepare, *bind, *step, *text, *bytes, *reset, *finalize; } Names;
static void *f(const char *name) { void *p = soos_dlsym(soos_dlopen("/usr/lib/libsqlite3.dylib", 2), name); if (!p) bad(name); return p; }
#define OURS(name) ((__typeof__(&name))f(#name))

static u64 compared;
static void same(const char *file, int rows) {
    sqlite3 *a, *b = 0;
    char key[4000];
    if (sqlite3_open(file, &a) || OURS(sqlite3_open)(file, &b)) bad("nie da się otworzyć");
    sqlite3_stmt *ga, *gb, *la, *lb;
    sqlite3_prepare_v2(a, GET_SQL, -1, &ga, 0); sqlite3_prepare_v2(a, ALL_SQL, -1, &la, 0);
    if (OURS(sqlite3_prepare_v2)(b, GET_SQL, -1, &gb, 0) || OURS(sqlite3_prepare_v2)(b, ALL_SQL, -1, &lb, 0)) bad("prepare");
    for (u32 k = 0; k < (u32)rows + 20; k++) {
        u32 n = make_key(key, k);
        const char *c = names[(k + (k % 7 == 0)) % 5];
        sqlite3_bind_text(ga, 1, c, -1, SQLITE_STATIC); sqlite3_bind_text(ga, 2, key, (int)n, SQLITE_STATIC);
        OURS(sqlite3_bind_text)(gb, 1, c, (int)strlen(c), SQLITE_TRANSIENT); OURS(sqlite3_bind_text)(gb, 2, key, (int)n, SQLITE_TRANSIENT);
        int x = sqlite3_step(ga), y = OURS(sqlite3_step)(gb);
        if (x != y) { printf("%s: klucz %u: SQLite %d, soos %d %s\n", file, k, x, y, OURS(sqlite3_errmsg)(b)); exit(1); }
        if (x == SQLITE_ROW) {
            int size = sqlite3_column_bytes(ga, 0);
            if (size != OURS(sqlite3_column_bytes)(gb, 0) || memcmp(sqlite3_column_text(ga, 0), OURS(sqlite3_column_text)(gb, 0), (u64)size)) bad("inna wartość");
            if (OURS(sqlite3_step)(gb) != SQLITE_DONE) bad("drugi wiersz dla jednego klucza");
            compared++;
        }
        sqlite3_reset(ga); OURS(sqlite3_reset)(gb);
    }
    for (int i = 0; i < 6; i++) {
        const char *c = i < 5 ? names[i] : "Nie ma";
        sqlite3_bind_text(la, 1, c, -1, SQLITE_STATIC);
        OURS(sqlite3_bind_text)(lb, 1, c, (int)strlen(c), SQLITE_TRANSIENT);
        for (;;) {
            int x = sqlite3_step(la), y = OURS(sqlite3_step)(lb);
            if (x != y) { printf("%s: kolekcja %s: SQLite %d, soos %d %s\n", file, c, x, y, OURS(sqlite3_errmsg)(b)); exit(1); }
            if (x != SQLITE_ROW) break;
            for (int j = 0; j < 2; j++) {
                int size = sqlite3_column_bytes(la, j);
                if (size != OURS(sqlite3_column_bytes)(lb, j) || memcmp(sqlite3_column_text(la, j), OURS(sqlite3_column_text)(lb, j), (u64)size)) bad("inny wiersz kolekcji");
            }
            compared++;
        }
        sqlite3_reset(la); OURS(sqlite3_reset)(lb);
    }
    sqlite3_finalize(ga); sqlite3_finalize(la); sqlite3_close(a);
    OURS(sqlite3_finalize)(gb); OURS(sqlite3_finalize)(lb); OURS(sqlite3_close)(b);
}

static u64 opened_bad, rows_bad;
static void survive(const char *file) {
    sqlite3 *b;
    sqlite3_stmt *s;
    char key[4000];
    if (!OURS(sqlite3_open)(file, &b)) {
        opened_bad++;
        OURS(sqlite3_prepare_v2)(b, ALL_SQL, -1, &s, 0);
        for (int i = 0; i < 5; i++) {
            OURS(sqlite3_bind_text)(s, 1, names[i], (int)strlen(names[i]), SQLITE_TRANSIENT);
            for (int n = 0; n < 2000 && OURS(sqlite3_step)(s) == SQLITE_ROW; n++) rows_bad++;
            OURS(sqlite3_reset)(s);
        }
        OURS(sqlite3_finalize)(s);
        OURS(sqlite3_prepare_v2)(b, GET_SQL, -1, &s, 0);
        for (u32 k = 0; k < 30; k++) {
            OURS(sqlite3_bind_text)(s, 1, names[k % 5], (int)strlen(names[k % 5]), SQLITE_TRANSIENT);
            OURS(sqlite3_bind_text)(s, 2, key, (int)make_key(key, k), SQLITE_TRANSIENT);
            OURS(sqlite3_step)(s);
            OURS(sqlite3_reset)(s);
        }
        OURS(sqlite3_finalize)(s);
    }
    OURS(sqlite3_close)(b);
}

int main(int argc, char **argv) {
    static const int pages[] = { 512, 1024, 4096, 16384, 65536 };
    const char *file = argv[1];
    char other[1000];
    snprintf(other, sizeof other, "%s.bad", file);
    memset(big, 'x', sizeof big);
    for (int i = 0; i < 40; i++) {
        int rows = i % 8 == 0 ? 0 : (int)(rnd() % (i % 4 ? 300 : 4000));
        make(file, pages[i % 5], rows, i % 3 ? 0 : 32, i % 2, 0);
        same(file, rows);
    }
    for (int i = 0; i < 2; i++) { make(file, pages[i], 7700, 0, 0, 1); same(file, 7700); }
    for (int i = 0; i < 12; i++) {
        make(file, pages[i % 3], 60, 0, 1, 0);
        FILE *in = fopen(file, "rb");
        static u8 good[4000000], copy[4000000];
        u64 n = fread(good, 1, sizeof good, in);
        fclose(in);
        for (int j = 0; j < 150; j++) {
            u64 m = rnd() % 10 ? n : rnd() % n;
            memcpy(copy, good, n);
            // Nagłówki stron i listy wpisów psujemy częściej niż treść, bo to one prowadzą czytnik.
            for (u32 k = rnd() % 8 + 1; k; k--) {
                u64 at = rnd() % 4 ? rnd() % (n / (u64)pages[i % 3]) * (u64)pages[i % 3] + rnd() % 60 : rnd() % n;
                copy[at < 100 && rnd() % 8 ? at + 100 : at] = rnd() % 3 ? (u8)rnd() : (u8)(rnd() % 2 ? 255 : 0);
            }
            FILE *out = fopen(other, "wb");
            fwrite(copy, 1, m, out);
            fclose(out);
            survive(other);
        }
    }
    remove(file); remove(other);
    printf("sqlite: %lu porównanych wierszy, %lu z 1800 zepsutych baz dało się otworzyć, %lu wierszy z nich\n", compared, opened_bad, rows_bad);
    return compared < 10000 || opened_bad < 200;
}
