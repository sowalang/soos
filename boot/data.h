// Pliki z obrazu dysku, tylko do odczytu. Układ na dysku opisuje tools/pack/docs/disk.md.
#pragma once
#include "library.h"
#define FILE_NAME 240
#define MOST_FILES 4096u
#define MASKS 8
#define MASK 201
// Miejsce to sektor licząc od początku danych, a gdy wpis dostaje program, numer pliku.
typedef struct { u64 at, size; char name[FILE_NAME]; } File;
typedef struct { char mask[MASKS][MASK]; u32 count; } Reads;    // co wolno czytać jednemu programowi

int fits(const char *mask, const char *path);
int reads_add(Reads *r, const u8 *mask, u64 n);     // 0: za długa albo za dużo
// Numer pierwszego dozwolonego pliku od numeru i w górę albo -1.
i64 data_next(const Reads *r, u64 i, File *to);
// Liczba bajtów, 0 na końcu pliku, -1 gdy programowi nie wolno albo dysk nie odpowiada.
i64 data_read(const Reads *r, u64 file, u64 at, u8 *to, u64 n);
// To samo z pliku /.env/PROGRAM. Są w nim hasła, więc jako zwykłego pliku nie przeczyta go nikt, niezależnie od praw.
i64 data_secret(const char *program, u64 at, u8 *to, u64 n);
// 1: taki plik wolno czytać, nawet gdy go nie ma, 2: to katalog, w którym wolno coś czytać, 0: nie wolno.
int data_right(const Reads *r, const char *path);
