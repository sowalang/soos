// Czyta bazę SQLite, którą zapisała Sowa: jedną tabelę sowa_kv i jej indeks. Program widzi to jako libsqlite3, więc Db działa bez zmian w kompilatorze.
// Plik mógł się uszkodzić, więc każde miejsce w nim jest sprawdzane. Pilnuje tego boot/sqlite_fuzz.c, który porównuje wyniki ze zwykłym SQLite.
// Układ pliku: https://www.sqlite.org/fileformat2.html
#include "library.h"

int open(const char *p, int how, ...);
int close(int fd);
i64 pread(int fd, void *b, u64 n, i64 at);
i64 lseek(int fd, i64 by, int from);
void *malloc(u64 n);
void free(void *p);

enum { OK = 0, NO_MEMORY = 7, ONLY_READ = 8, BROKEN = 11, CANT_OPEN = 14, OTHER = 1, ROW = 100, DONE = 101 };
#define DEEPEST 20
#define PAGES 64
typedef struct { u8 *p; u64 room, n; } Text;
typedef struct { int fd; u64 size, pages; u32 page, usable; u64 table, index; int inside; const char *error; u8 *memory[PAGES]; u64 number[PAGES]; } Db;
typedef struct { u64 page[DEEPEST]; u32 i[DEEPEST]; int depth, down; u64 left; } Cursor;     // down: najpierw zejdź do strony pod spodem
enum { GET, ALL, WRITE, SAVEPOINT, RELEASE, VERSION };
typedef struct { Db *db; int kind, started; Cursor at; Text args[2], record, value; const u8 *out[2]; u64 out_n[2]; } Statement;

static int broken(Db *d) { d->error = "plik bazy jest uszkodzony"; return BROKEN; }
static int room(Db *d, Text *t, u64 n) {
    if (t->room <= n) {
        free(t->p);
        t->room = 0;
        t->p = malloc(n + n / 2 + 64);
        if (!t->p) { d->error = "brak pamięci"; return NO_MEMORY; }
        t->room = n + n / 2 + 64;
    }
    t->n = n;
    t->p[n] = 0;
    return OK;
}
static u32 g16(const u8 *p) { return (u32)p[0] << 8 | p[1]; }
static u32 g32(const u8 *p) { return g16(p) << 16 | g16(p + 2); }
// Liczba o zmiennej długości. Zwraca miejsce za nią albo 0, gdy wychodzi za koniec.
static u64 number(const u8 *p, u64 at, u64 end, u64 *v) {
    *v = 0;
    for (int i = 0; i < 9; i++) {
        if (at >= end) return 0;
        u8 c = p[at++];
        if (i == 8) { *v = *v << 8 | c; return at; }
        *v = *v << 7 | (c & 127);
        if (c < 128) return at;
    }
    return 0;
}

// ---------- strony ----------
// Następna strona może zająć pamięć poprzedniej, więc po każdym wywołaniu page i cell wskaźnik do strony trzeba wziąć od nowa.
static const u8 *page(Db *d, u64 n) {
    u32 k = n % PAGES;
    if (n == 0 || n > d->pages) return 0;
    if (d->number[k] == n) return d->memory[k];
    if (!d->memory[k] && !(d->memory[k] = malloc(d->page))) return 0;
    d->number[k] = 0;
    if (pread(d->fd, d->memory[k], d->page, (i64)((n - 1) * d->page)) != (i64)d->page) return 0;
    d->number[k] = n;
    return d->memory[k];
}
typedef struct { const u8 *p; u32 type, head, count; int leaf; } Tree;   // head: gdzie na stronie zaczyna się lista wpisów
static int tree(Db *d, u64 n, int index, Tree *t) {
    u32 h = n == 1 ? 100 : 0;
    t->p = page(d, n);
    if (!t->p) return 0;
    t->type = t->p[h];
    t->count = g16(t->p + h + 3);
    t->leaf = t->type == (index ? 10 : 13);
    t->head = h + (t->leaf ? 8 : 12);
    return (t->leaf || t->type == (index ? 2 : 5)) && t->head + 2 * t->count <= d->usable;
}
static u64 child(Db *d, const Tree *t, u32 i) {
    if (i >= t->count) return g32(t->p + t->head - 4);
    u32 at = g16(t->p + t->head + 2 * i);
    return at + 4 <= d->usable ? g32(t->p + at) : 0;
}
// Wpis o numerze i. Treść, także ta z dalszych stron, trafia do record, a gdy record to 0, liczy się tylko rowid.
static int cell(Db *d, u64 n, int index, u32 i, i64 *rowid, Text *record) {
    Tree t;
    u64 len, key = 0;
    if (!tree(d, n, index, &t) || i >= t.count) return broken(d);
    u64 at = g16(t.p + t.head + 2 * i), u = d->usable;
    if (at < t.head + 2 * t.count) return broken(d);
    if (!t.leaf) at += 4;
    if (t.type == 5) { if (!number(t.p, at, u, &key)) return broken(d); *rowid = (i64)key; return OK; }
    at = number(t.p, at, u, &len);
    if (at && t.type == 13) at = number(t.p, at, u, &key);
    if (!at) return broken(d);
    *rowid = (i64)key;
    if (!record) return OK;
    u64 most = index ? (u - 12) * 64 / 255 - 23 : u - 35, least = (u - 12) * 32 / 255 - 23, here = len;
    if (len > d->size) return broken(d);
    if (len > most) { here = least + (len - least) % (u - 4); if (here > most) here = least; }
    if (at + here + (len > here ? 4 : 0) > u) return broken(d);
    u64 next = len > here ? g32(t.p + at + here) : 0;
    int e = room(d, record, len);
    if (e) return e;
    memcpy(record->p, t.p + at, here);
    while (here < len) {
        const u8 *p = page(d, next);
        u64 k = len - here < u - 4 ? len - here : u - 4;
        if (!p) return broken(d);
        next = g32(p);
        memcpy(record->p + here, p + 4, k);
        here += k;
    }
    return OK;
}
// Kolumna wpisu: miejsce, długość i rodzaj. 0, gdy wpis jest zły.
static int column(const Text *r, u32 which, const u8 **p, u64 *n, u64 *kind) {
    static const u8 sizes[] = { 0, 1, 2, 3, 4, 6, 8, 8, 0, 0 };
    u64 head, at = number(r->p, 0, r->n, &head), from = head;
    if (!at || head > r->n) return 0;
    for (u32 i = 0;; i++) {
        at = number(r->p, at, head, kind);
        if (!at || *kind == 10 || *kind == 11) return 0;
        *n = *kind < 10 ? sizes[*kind] : (*kind - 12) / 2;
        if (*n > r->n - from) return 0;
        *p = r->p + from;
        if (i == which) return 1;
        from += *n;
    }
}
static int text(const Text *r, u32 which, const u8 **p, u64 *n) { u64 kind; return column(r, which, p, n, &kind) && kind >= 13 && kind % 2; }
static int whole(const Text *r, u32 which, i64 *v) {
    const u8 *p;
    u64 n, kind;
    if (!column(r, which, &p, &n, &kind) || kind == 0 || kind == 7 || kind > 9) return 0;
    if (kind > 7) { *v = (i64)kind - 8; return 1; }
    u64 x = p[0] & 128 ? ~0UL : 0;
    while (n--) x = x << 8 | *p++;
    *v = (i64)x;
    return 1;
}

// ---------- drzewa ----------
static int compare(const u8 *a, u64 an, const u8 *b, u64 bn) {
    int c = memcmp(a, b, an < bn ? an : bn);
    return c ? c : an < bn ? -1 : an > bn;
}
// Następny wpis po kolei: 1 jest w record, 0 koniec, -1 błąd.
static int next(Db *d, Cursor *c, int index, Text *record) {
    while (c->depth) {
        u64 n = c->page[c->depth - 1];
        u32 *i = &c->i[c->depth - 1];
        i64 rowid;
        Tree t;
        if (!tree(d, n, index, &t)) { broken(d); return -1; }
        if (t.leaf) c->down = 0;
        else if (c->down) {
            // W dobrym pliku każda strona jest w drzewie raz, więc to zatrzyma pętlę ze stron, które wskazują na siebie.
            if (c->depth == DEEPEST || !c->left--) { broken(d); return -1; }
            c->page[c->depth] = child(d, &t, *i);
            c->i[c->depth++] = 0;
            continue;
        }
        if (*i >= t.count) { c->depth--; continue; }
        c->down = !t.leaf;
        ++*i;
        if (t.leaf || index) return cell(d, n, index, *i - 1, &rowid, record) ? -1 : 1;
    }
    return 0;
}
// Szuka w indeksie pierwszego wpisu nie mniejszego od kolekcji i klucza. 1: wpis jest dokładnie ten i leży w record, -1: błąd.
static int seek(Statement *s, const Text *key) {
    Db *d = s->db;
    Cursor *c = &s->at;
    *c = (Cursor){ .left = d->pages };
    for (u64 n = d->index; c->depth < DEEPEST;) {
        Tree t;
        int same = 0;
        if (!tree(d, n, 1, &t)) break;
        u32 low = 0, high = t.count;
        while (low < high) {
            u32 mid = (low + high) / 2;
            i64 rowid;
            const u8 *a, *b;
            u64 an, bn;
            if (cell(d, n, 1, mid, &rowid, &s->record)) return -1;
            if (!text(&s->record, 0, &a, &an) || !text(&s->record, 1, &b, &bn)) { broken(d); return -1; }
            int x = compare(a, an, s->args[0].p, s->args[0].n);
            if (!x) x = compare(b, bn, key->p, key->n);
            if (x < 0) low = mid + 1; else high = mid;
            // W indeksie nie ma dwóch takich samych wpisów.
            if (!x) { low = mid; same = 1; break; }
        }
        c->page[c->depth] = n;
        c->i[c->depth++] = low;
        if (same) return 1;
        if (!tree(d, n, 1, &t)) break;
        if (t.leaf) return 0;
        n = child(d, &t, low);
    }
    broken(d);
    return -1;
}
// Wiersz tabeli, na który wskazuje wpis indeksu w record. Jego treść trafia do value.
static int row(Statement *s) {
    Db *d = s->db;
    i64 want, got = 0;
    if (!whole(&s->record, 2, &want)) return broken(d);
    u64 n = d->table;
    for (int depth = 0; depth < DEEPEST; depth++) {
        Tree t;
        if (!tree(d, n, 0, &t)) break;
        u32 low = 0, high = t.count;
        while (low < high) {
            u32 mid = (low + high) / 2;
            if (cell(d, n, 0, mid, &got, 0)) return BROKEN;
            if (got < want) low = mid + 1; else high = mid;
        }
        if (t.leaf) {
            if (low == t.count) break;
            int e = cell(d, n, 0, low, &got, &s->value);
            if (e) return e;
            if (got != want || !text(&s->value, 2, &s->out[0], &s->out_n[0])) break;
            return OK;
        }
        // cell czytał tylko tę jedną stronę, więc t jest nadal dobre.
        n = child(d, &t, low);
    }
    return broken(d);
}

// ---------- otwarcie ----------
static int is(const u8 *p, u64 n, const char *s) { return n == strlen(s) && !memcmp(p, s, n); }
static int schema(Db *d) {
    Cursor c = { .page = { 1 }, .depth = 1, .down = 1, .left = d->pages };
    Text r = { 0 };
    int more;
    while ((more = next(d, &c, 0, &r)) > 0) {
        const u8 *name, *sql;
        u64 name_n, sql_n, kind;
        i64 root;
        if (!column(&r, 1, &name, &name_n, &kind) || !column(&r, 4, &sql, &sql_n, &kind)) { broken(d); more = -1; break; }
        int table = is(name, name_n, "sowa_kv"), index = is(name, name_n, "sqlite_autoindex_sowa_kv_1");
        if (!table && !index) continue;
        if (!whole(&r, 3, &root) || root < 2 || (u64)root > d->pages) { broken(d); more = -1; break; }
        if (index) { d->index = (u64)root; continue; }
        if (!is(sql, sql_n, "CREATE TABLE sowa_kv (collection TEXT NOT NULL, key TEXT NOT NULL, value TEXT NOT NULL, PRIMARY KEY (collection, key))")) {
            d->error = "tabela sowa_kv ma inne kolumny niż w Sowie"; more = -1; break;
        }
        d->table = (u64)root;
    }
    free(r.p);
    if (more < 0) return BROKEN;
    return !d->table == !d->index ? OK : broken(d);
}
static int db_close(Db *d) {
    if (!d) return OK;
    if (d->fd >= 0) close(d->fd);
    for (int i = 0; i < PAGES; i++) free(d->memory[i]);
    free(d);
    return OK;
}
static int db_open(const char *path, Db **out) {
    u8 h[100];
    Db *d = *out = malloc(sizeof(Db));
    if (!d) return NO_MEMORY;
    memset(d, 0, sizeof(Db));
    d->error = "nie ma takiej bazy albo programowi nie wolno jej czytać";
    d->fd = open(path, 0);
    if (d->fd < 0) return CANT_OPEN;
    i64 size = lseek(d->fd, 0, 2);
    d->error = "";
    // Pusty plik to dla SQLite pusta baza.
    if (size == 0) return OK;
    d->error = "to nie jest baza SQLite w UTF-8";
    if (size < 512 || pread(d->fd, h, 100, 0) != 100 || memcmp(h, "SQLite format 3", 16) || g32(h + 56) > 1) return CANT_OPEN;
    d->size = (u64)size;
    d->page = g16(h + 16) == 1 ? 65536 : g16(h + 16);
    if (d->page < 512 || d->page & (d->page - 1) || h[20] > d->page - 480) return CANT_OPEN;
    d->usable = d->page - h[20];
    d->pages = d->size / d->page;
    d->error = "";
    return schema(d) ? CANT_OPEN : OK;
}

// ---------- polecenia ----------
static int begins(const char *s, const char *with) { while (*with && *s == *with) s++, with++; return !*with; }
static int cant_write(Db *d) { d->error = "soos umie na razie tylko czytać bazę"; return ONLY_READ; }
static int db_exec(Db *d, const char *sql, void *f, void *x, char **error) {
    if (begins(sql, "PRAGMA ") || begins(sql, "CREATE TABLE IF NOT EXISTS sowa_kv ")) return OK;
    if (begins(sql, "COMMIT") || begins(sql, "ROLLBACK")) { d->inside = 0; return OK; }
    return cant_write(d);
}
static int db_prepare(Db *d, const char *sql, int n, Statement **out, const char **rest) {
    static const char *const known[] = {
        "SELECT value FROM sowa_kv WHERE collection = ?1 AND key = ?2", "SELECT value, key FROM sowa_kv WHERE collection = ?1 ORDER BY key",
        "INSERT INTO sowa_kv ", "SAVEPOINT sowa", "RELEASE sowa", "PRAGMA data_version", "DELETE FROM sowa_kv " };
    static const u8 kinds[] = { GET, ALL, WRITE, SAVEPOINT, RELEASE, VERSION, WRITE };
    *out = 0;
    for (u32 i = 0; i < sizeof kinds; i++) if (begins(sql, known[i])) {
        Statement *s = *out = malloc(sizeof(Statement));
        if (!s) return NO_MEMORY;
        memset(s, 0, sizeof(Statement));
        s->db = d;
        s->kind = kinds[i];
        return OK;
    }
    d->error = "soos nie zna tego zapytania do bazy";
    return OTHER;
}
static int db_bind(Statement *s, int i, const u8 *p, int n, void *free_it) {
    if (i < 1 || n < 0) return OTHER;
    if (i > 2) return OK;
    int e = room(s->db, &s->args[i - 1], (u64)n);
    if (!e) memcpy(s->args[i - 1].p, p, (u64)n);
    return e;
}
static int db_step(Statement *s) {
    Db *d = s->db;
    int first = !s->started;
    s->started = 1;
    if (s->kind == WRITE) return cant_write(d);
    if (s->kind == SAVEPOINT || s->kind == RELEASE) { d->inside = s->kind == SAVEPOINT; return DONE; }
    if (s->kind == VERSION) { s->out[0] = (const u8 *)"1"; s->out_n[0] = 1; return first ? ROW : DONE; }
    if (!d->table) return DONE;
    if (!s->args[0].p || (s->kind == GET && !s->args[1].p)) { d->error = "zapytanie bez kolekcji albo klucza"; return OTHER; }
    if (s->kind == GET) {
        int found = first ? seek(s, &s->args[1]) : 0;
        if (found <= 0) return found ? BROKEN : DONE;
    } else {
        static const Text start;
        const u8 *name;
        u64 n;
        if (first && seek(s, &start) < 0) return BROKEN;
        int more = next(d, &s->at, 1, &s->record);
        if (more <= 0) return more ? BROKEN : DONE;
        if (!text(&s->record, 0, &name, &n) || !text(&s->record, 1, &s->out[1], &s->out_n[1])) return broken(d);
        if (compare(name, n, s->args[0].p, s->args[0].n)) { s->at.depth = 0; return DONE; }
    }
    int e = row(s);
    return e ? e : ROW;
}
static const u8 *db_text(Statement *s, int i) { return i == 0 || i == 1 ? s->out[i] : 0; }
static int db_bytes(Statement *s, int i) { return i == 0 || i == 1 ? (int)s->out_n[i] : 0; }
static int db_reset(Statement *s) { s->started = 0; return OK; }
static int db_finalize(Statement *s) {
    if (!s) return OK;
    free(s->args[0].p); free(s->args[1].p); free(s->record.p); free(s->value.p);
    free(s);
    return OK;
}
static const char *db_error(Db *d) { return d ? d->error : "brak pamięci"; }
static int db_alone(Db *d) { return !d->inside; }
static int db_zero(void *d) { return 0; }
static int db_config(int what, ...) { return OTHER; }

// Jedyna biblioteka, którą program może na soos otworzyć.
static const struct { const char *name; void *f; } functions[] = {
    { "sqlite3_open", db_open }, { "sqlite3_close", db_close }, { "sqlite3_exec", db_exec }, { "sqlite3_prepare_v2", db_prepare },
    { "sqlite3_bind_text", db_bind }, { "sqlite3_step", db_step }, { "sqlite3_column_text", db_text }, { "sqlite3_column_bytes", db_bytes },
    { "sqlite3_reset", db_reset }, { "sqlite3_finalize", db_finalize }, { "sqlite3_errmsg", db_error }, { "sqlite3_get_autocommit", db_alone },
    { "sqlite3_changes", db_zero }, { "sqlite3_total_changes", db_zero }, { "sqlite3_threadsafe", db_zero }, { "sqlite3_wal_hook", db_zero },
    { "sqlite3_wal_checkpoint_v2", db_zero }, { "sqlite3_config", db_config } };
void *dlopen(const char *p, int how) { return is((const u8 *)p, strlen(p), "/usr/lib/libsqlite3.dylib") ? (void *)functions : 0; }
void *dlsym(void *library, const char *name) {
    for (u32 i = 0; library == functions && i < sizeof functions / sizeof *functions; i++) if (is((const u8 *)name, strlen(name), functions[i].name)) return functions[i].f;
    return 0;
}
