// Numery otwartych plików są za połączeniami z server.c.
#pragma once
#include "library.h"
#define FIRST_FILE 300
#define FILES_OPEN 64
i64 file_read(int fd, void *b, u64 n);
int file_close(int fd);
