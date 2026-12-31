/* CPU model for the recompiled code: registers, flags, guest memory, x87. */
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t i8;
typedef int16_t i16;
typedef int32_t i32;
typedef int64_t i64;

typedef struct {
    u32 eax, ecx, edx, ebx, esp, ebp, esi, edi;
    u32 cf, zf, sf, of, pf;
    i32 df;
    u32 eflags;
    double fst[8];
    u32 ftop;
    u16 fcw, fsw;
} cpu_t;
extern cpu_t R;
extern u8 *g_mem; /* guest address space, address 0 = g_mem[0] */

/* Guest memory: [0, GUEST_SIZE). Accesses are masked so that
 * a bad pointer never reaches host memory. */
#define GUEST_BITS 28
#define GUEST_SIZE (1u << GUEST_BITS)
#define GUEST_MASK (GUEST_SIZE - 1)
#define FS_BASE 0x1000u
#define HLE_BASE 0xF0000000u /* pseudo addresses of runtime functions */

typedef struct __attribute__((packed, may_alias)) { u16 v; } mu16;
typedef struct __attribute__((packed, may_alias)) { u32 v; } mu32;
typedef struct __attribute__((packed, may_alias)) { u64 v; } mu64;
#define GP(a) (g_mem + ((u32)(a) & GUEST_MASK))
#define M8(a) (*(u8 *)GP(a))
#define M16(a) (((mu16 *)GP(a))->v)
#define M32(a) (((mu32 *)GP(a))->v)
#define M64(a) (((mu64 *)GP(a))->v)

#define REGS                                                                                     \
    u32 eax = R.eax, ecx = R.ecx, edx = R.edx, ebx = R.ebx, esp = R.esp, ebp = R.ebp, esi = R.esi, \
        edi = R.edi;                                                                             \
    u32 cf = 0, zf = 0, sf = 0, of = 0, pf = 0;                                                  \
    (void)eax, (void)ecx, (void)edx, (void)ebx, (void)esp, (void)ebp, (void)esi, (void)edi;      \
    (void)cf, (void)zf, (void)sf, (void)of, (void)pf
#define SAVE()                                                                                   \
    (R.eax = eax, R.ecx = ecx, R.edx = edx, R.ebx = ebx, R.esp = esp, R.ebp = ebp, R.esi = esi, R.edi = edi)
#define LOAD()                                                                                   \
    (eax = R.eax, ecx = R.ecx, edx = R.edx, ebx = R.ebx, esp = R.esp, ebp = R.ebp, esi = R.esi, edi = R.edi)
#define SAVEF() (R.cf = cf, R.zf = zf, R.sf = sf, R.of = of, R.pf = pf)
#define LOADF() (cf = R.cf, zf = R.zf, sf = R.sf, of = R.of, pf = R.pf)
#define PARITY(r) (!(__builtin_popcount((r) & 0xffu) & 1))
#define BSWAP(x) __builtin_bswap32(x)

/* ---- x87 (double precision is enough for the game) */
#define ST(i) R.fst[(R.ftop + (i)) & 7]
#define FPUSH(v) (R.ftop = (R.ftop - 1) & 7, ST(0) = (v))
#define FPOP() (R.ftop = (R.ftop + 1) & 7)
static inline float rdf32(u32 a) { float f; memcpy(&f, GP(a), 4); return f; }
static inline double rdf64(u32 a) { double f; memcpy(&f, GP(a), 8); return f; }
static inline void wrf32(u32 a, double v) { float f = (float)v; memcpy(GP(a), &f, 4); }
static inline void wrf64(u32 a, double v) { memcpy(GP(a), &v, 8); }
double rdf80(u32 a);
void wrf80(u32 a, double v);
double frnd(double v);
i64 f2i64(double v);
i32 f2i32(double v);
i16 f2i16(double v);
static inline void fcmp(double a, double b)
{
    R.fsw &= ~0x4700;
    if (a != a || b != b) R.fsw |= 0x4500;
    else if (a < b) R.fsw |= 0x0100;
    else if (a == b) R.fsw |= 0x4000;
}
static inline u32 fpu_sw(void) { return (R.fsw & ~0x3800u) | (R.ftop << 11); }
void fxam(void);

void rep_movs(u32 *edi, u32 *esi, u32 *ecx, u32 w);
void rep_stos(u32 *edi, u32 *ecx, u32 eax, u32 w);
void rt_cpuid(u32 *a, u32 *b, u32 *c, u32 *d);
void rt_div0(u32 addr);
void rt_bad(u32 addr);
void rt_call(u32 addr);

/* Called by the recompiled code, see HOOKS in recomp.py */
void hook_step(void);
void hook_balls(void);
void hook_balls_done(void);
void hook_wait(void);
void hook_wait_done(void);
void hook_loop_end(void);
void hook_scores(void);
void hook_state(void);
void hook_main_window(void);
void hook_table_window(void);
void hook_flippers(void);
void hook_flippers_done(void);
void hook_physics(void);
void hook_physics_done(void);
void hook_move_begin(void);
void hook_move_length(void);
void hook_move_hit(void);
void hook_move_restart(void);
void hook_move_rail(void);
void hook_move_forces(void);
void hook_move_rest(void);
void hook_sound(void);
void hook_shadow(void);
void hook_shadow_done(void);
void hook_ball(void);
void hook_ball_done(void);
void hook_drawn(void);

typedef struct { u32 addr; void (*fn)(void); } rt_func;
typedef struct { u32 iat; const char *name; void (*fn)(void); } rt_import;
typedef struct { const char *name; u32 base, entry; const char *sha256; } rt_library;
extern const rt_library rt_libraries[]; /* DLLs of the game, each at an address of its own */
extern const rt_func rt_funcs[];
extern const rt_import rt_imports[];
extern const char rt_exe_sha256[];
extern const u32 rt_entry;
