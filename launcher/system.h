/* What SDL2 does not offer: processes and folders. All paths are UTF-8. */
#pragma once
#include <stddef.h>

/* One child process at a time. pipe: catch its output, no console window */
int proc_start(const char *const *argv, const char *cwd, int pipe);
int proc_read(char *buf, int n);          /* output so far, 0 if there is nothing new */
int proc_done(int *code);                 /* 1 as soon as it has ended */
void proc_kill(void);                     /* with everything it started */

int is_file(const char *path);
int is_dir(const char *path);
void list_dir(const char *path, void (*entry)(const char *name, int dir));
void list_roots(void (*entry)(const char *name, int dir)); /* drives, home folder, removable media */
