#pragma once
#include <stddef.h>
#include <stdarg.h>
typedef struct { int h; long pos; int out; } FILE;
extern FILE *stdout, *stderr;
#define SEEK_SET 0
#define SEEK_END 2
FILE *fopen(const char *, const char *); int fclose(FILE *);
size_t fread(void *, size_t, size_t, FILE *); int fseek(FILE *, long, int); long ftell(FILE *);
int printf(const char *, ...); int fprintf(FILE *, const char *, ...); void perror(const char *);
