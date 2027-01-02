#pragma once
typedef unsigned char u8;
typedef unsigned int u32;
typedef unsigned long u64;
typedef long i64;

extern u64 heap, heap_start, heap_end, stack_end, stack_size;
extern char *argv_[4];
extern int argc_;

i64 sys_read(void *b, u64 n);
void sys_write(int fd, const u8 *b, u64 n);
void sys_time(u64 *ns, u64 *unix_time);
void sys_sleep(u64 ns);
u32 sys_random(void);
__attribute__((noreturn)) void sys_exit(int code);

void *memcpy(void *d, const void *s, u64 n);
void *memset(void *d, int c, u64 n);
int memcmp(const void *x, const void *y, u64 n);
u64 strlen(const char *s);

// Funkcja biblioteki systemu, o którą program pyta przez dlsym. Lista kończy się zerami.
typedef struct { const char *name; void *f; } Symbol;
