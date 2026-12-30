/* File functions for UTF-8 paths (utf8.c) */
#pragma once
#include <stdio.h>
#ifdef _WIN32
FILE *utf8_fopen(const char *path, const char *mode);
int utf8_exists(const char *path);
int utf8_remove(const char *path);
int utf8_rename(const char *from, const char *to);
void utf8_list(const char *pattern, void (*file)(const char *name));
void utf8_argument(const char *arg, char *out, int n); /* from the command line */
#define fopen utf8_fopen
#else
#include <unistd.h>
#define utf8_exists(p) (access(p, F_OK) == 0)
#define utf8_remove remove
#define utf8_rename rename
#define utf8_argument(a, o, n) snprintf(o, n, "%s", a)
#endif
