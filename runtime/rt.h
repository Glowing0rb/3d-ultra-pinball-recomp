/* Shared interfaces of the runtime layer (Win32 subset on SDL2). */
#pragma once
#include "cpu.h"
#include "game.h"
#include "port.h"
#include "utf8.h"
#include <stdlib.h>

/* ---- Calling convention: arguments are on the guest stack */
#define ARG(n) M32(R.esp + 4 + 4 * (n))
#define RET(n, v) do { u32 rv_ = (u32)(v); R.esp += 4 + 4 * (n); R.eax = rv_; return; } while (0)
#define HLE(name) void hle_##name(void)
#define GSTR(a) ((char *)GP(a))

u32 call_guest(u32 addr, int n, const u32 *args);
u32 rt_register(const char *name, void (*fn)(void)); /* returns a pseudo address */
void rt_load_image(const char *file, const char *sha256, u32 base);
u32 galloc(u32 size);
void gfree(u32 addr);
u32 galloc_size(u32 addr); /* of the block that contains addr, in bytes */
void rt_log(const char *fmt, ...);
void rt_exit(int code);
void rt_fatal(const char *fmt, ...);
extern int g_trace;
extern u32 g_last_error;

/* ---- DLLs of the game (library.c) */
u32 library_load(const char *name);
void library_free(u32 module);
u32 library_function(u32 module, const char *name);
const char *library_name(u32 module);

/* ---- Paths */
extern char g_data_dir[1024], g_user_dir[1024], g_sf2_path[1024];
#define GUEST_DIR "C:\\GAME"
FILE *guest_open(const char *guest_path, int write, int create);
int guest_resolve(const char *guest_path, char *out, size_t n, int write);
void ini_get(const char *file, const char *sec, const char *key, const char *def, char *out, int n);
void ini_set(const char *file, const char *sec, const char *key, const char *val);

/* ---- Screen / windows */
extern u32 g_fb[SCR_W * SCR_H];
extern int g_dirty;
extern SDL_Window *g_win;
void video_init(int fullscreen);
void video_toggle_fullscreen(void);
void video_present(int force);
void video_map_mouse(int x, int y, int *lx, int *ly);
void video_warp(int lx, int ly);
void video_save_bmp(const char *path);
void video_settings(void); /* apply changed VSync / widescreen settings */
void overlay_draw(u32 *px);
void overlay_toggle(void);
void overlay_help(void);
int overlay_open(void);
void overlay_nav(int dx, int dy, int ok, int back);
int overlay_pick_file(const char *title, const char *ext, int save, char *out, int n);

void sys_pump(void);  /* SDL events, timers, script test */
void sys_events(void);
void sys_yield(void); /* timers + display during long computations */
u32 ticks(void);
double fine_ticks(void); /* the same with fractions of a millisecond */
void ticks_skip(u32 ms); /* exclude pauses (menu) from game time */
void script_step(void);
void timers_run(void);
extern int g_cs_depth;
void post_msg(u32 hwnd, u32 msg, u32 wp, u32 lp);
u32 send_msg(u32 hwnd, u32 msg, u32 wp, u32 lp);
u32 main_hwnd(void);
void user_sdl_event(const SDL_Event *e);
void user_key(int vk, int down);
void user_mouse(int msg, int x, int y);
void user_cursor_pos(int *x, int *y);
u32 user_cursor(void);
void user_command(u32 id);
void user_char(int c);
u32 create_plain_window(u32 parent, int w, int h);
void destroy_window(u32 h);
int window_size(u32 h, int *w, int *h_);
void window_blit32(u32 h, const u32 *px, int w, int hh);
typedef struct { char text[64]; u32 id; int flags; int level; int popup; } menu_item;
extern menu_item g_menu[96];
extern int g_nmenu;
void user_origin(u32 h, int *x, int *y);
u32 user_item(u32 dialog, u32 id);
int user_window_at(u32 h, int x, int y, int *ox, int *oy);
int user_editing(int *y);
void user_cursor_refresh(void);

/* ---- Menus without a mouse (nav.c), gamepad (pad.c) */
enum { PK_NONE, PK_LEFT, PK_RIGHT, PK_PLUNGER, PK_NUDGE_LEFT, PK_NUDGE, PK_NUDGE_RIGHT, PK_ESCAPE };
int nav_menu(void);      /* a menu or minigame is on the screen (looks again) */
int nav_in_menu(void);   /* the same as of the last look */
int nav_shooter(void);
int nav_editing(void);
int nav_key(int vk, int down, int repeat);
int nav_pad(int dx, int dy, int ok);
int nav_back(void);      /* Cancel, if the dialog has it */
void nav_pad_release(void);
void nav_pointer(void);  /* the mouse is used */
void nav_gamepad(void);  /* it is in use: show the selection as soon as a menu opens */
void nav_update(void);
void nav_draw(u32 *px);
int nav_hides_cursor(void);
void nav_dump(const char *name);
int pad_game_key(int k); /* virtual key set in the game for PK_... */
int pad_last(void);      /* the gamepad was used last, not the keyboard */
void pad_unused(void);
void pad_init(void);
void pad_event(const SDL_Event *e);
void pad_update(void);
extern int g_rumble;     /* vibration, see rumble.c */
void rumble_init(void);
void rumble_change(int d);
void rumble_reset(void);
void rumble_step(void);
void rumble_nudge(void);

/* ---- Optional improvements (enhance.c) */
extern int g_fps, g_vsync, g_wide, g_parts;
extern u32 g_frames;
void enh_init(void);
int enh_idle(void);
int enh_busy(void);
int enh_presents(void);
int enh_wide(void);
void enh_panel(u32 *argb);
void enh_cover(u32 *screen);     /* Thrillride: table instead of the green field */
void enh_render(SDL_Renderer *ren, SDL_Rect table);
int enh_stepping(void);          /* the main loop of a table is running */
int user_key_down(u32 vk);       /* also true if it was only tapped since the last step */
void user_keys_taken(void);
int user_covers(u32 hwnd);       /* the window (and no other) fills the screen */
const u32 *gdi_colors(u32 bits); /* colour table of the bitmap with this pixel data */

/* ---- NASCAR Pinball and Thrillride (tb.c) */
#define SYSTEM_MODULE 0x0F200000u /* DDRAW.DLL and others */
u32 tb_function(u32 module, const char *name);
int tb_key(const char *name, int def);
void dd_palette_changed(void);
int dd_mode_bpp(void);
const u32 *gdi_system_palette(void);
u32 gdi_surface_dc(u32 bits, int w, int h, int bpp, int pitch);
void gdi_surface_dc_free(u32 dc);
static inline u32 rgb565(u32 c) { return (c >> 11) * 527 + 23 >> 6 << 16 | ((c >> 5 & 63) * 259 + 33 >> 6) << 8 | ((c & 31) * 527 + 23 >> 6); }

/* ---- Audio / video */
void audio_init(void);
void audio_shutdown(void);
void audio_pause(int on);
int midi_open(const char *guest_path);
void midi_play(void);
void midi_stop(void);
void midi_close(void);
int midi_playing(void);
void midi_volume(float v);
typedef struct { i16 *pcm; int frames, rate, ch; int playing; double pos; } pcm_stream;
void stream_start(pcm_stream *s);
void stream_stop(void);
void mci_poll(void);
int indeo3_frame(const u8 *p, u32 n, int w, int h, u32 *out); /* indeo3.c */
void indeo3_free(void);
int indeo5_frame(const u8 *p, u32 n, int w, int h, u32 *out); /* indeo5.c */
void indeo5_free(void);
void audio_lock(void);
void audio_unlock(void);
void midi_start(const void *hmi, u32 n); /* HMI song from memory */

/* HMI Sound Operating System, the sound library of 3-D Ultra Pinball (sos.c) */
#define SOS_MODULE 0x0F100000u
u32 sos_library(const char *name);
u32 sos_function(const char *name);
void sos_mix(float *out, int n, int rate);
