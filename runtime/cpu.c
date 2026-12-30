#include "cpu.h"

cpu_t R;
u8 *g_mem;

double rdf80(u32 a)
{
    u64 m = M64(a);
    u32 se = M16(a + 8);
    int e = se & 0x7fff;
    double v;
    if (!m) v = 0;
    else if (e == 0x7fff) v = (m << 1) ? NAN : INFINITY;
    else v = ldexp((double)m, e - 16383 - 63);
    return se & 0x8000 ? -v : v;
}

void wrf80(u32 a, double v)
{
    int e = 0;
    u64 m = 0;
    u16 s = signbit(v) ? 0x8000 : 0;
    v = fabs(v);
    if (v != v) { m = 0xC000000000000000ull; e = 0x7fff; }
    else if (isinf(v)) { m = 0x8000000000000000ull; e = 0x7fff; }
    else if (v != 0) {
        double f = frexp(v, &e);
        m = (u64)ldexp(f, 64);
        e += 16382;
    }
    M64(a) = m;
    M16(a + 8) = (u16)(e | s);
}

double frnd(double v)
{
    switch ((R.fcw >> 10) & 3) {
    case 0: return nearbyint(v);
    case 1: return floor(v);
    case 2: return ceil(v);
    default: return trunc(v);
    }
}

i64 f2i64(double v)
{
    v = frnd(v);
    if (!(v >= -9223372036854775808.0 && v < 9223372036854775808.0)) return INT64_MIN;
    return (i64)v;
}
i32 f2i32(double v)
{
    v = frnd(v);
    if (!(v >= -2147483648.0 && v <= 2147483647.0)) return INT32_MIN;
    return (i32)v;
}
i16 f2i16(double v)
{
    v = frnd(v);
    if (!(v >= -32768.0 && v <= 32767.0)) return INT16_MIN;
    return (i16)v;
}

void fxam(void)
{
    double v = ST(0);
    R.fsw &= ~0x4700;
    if (signbit(v)) R.fsw |= 0x200;
    if (v != v) R.fsw |= 0x100;
    else if (isinf(v)) R.fsw |= 0x500;
    else if (v == 0) R.fsw |= 0x4000;
    else R.fsw |= 0x400;
}

void rep_movs(u32 *edi, u32 *esi, u32 *ecx, u32 w)
{
    u32 d = *edi, s = *esi, n = *ecx, len = n * w;
    if (R.df > 0 && (d + len <= s || s + len <= d) && d + len < GUEST_SIZE && s + len < GUEST_SIZE) {
        memcpy(GP(d), GP(s), len);
        d += len, s += len;
    } else {
        i32 st = R.df * (i32)w;
        for (; n; n--, d += st, s += st) {
            if (w == 4) M32(d) = M32(s);
            else if (w == 2) M16(d) = M16(s);
            else M8(d) = M8(s);
        }
    }
    *edi = d, *esi = s, *ecx = 0;
}

void rep_stos(u32 *edi, u32 *ecx, u32 eax, u32 w)
{
    u32 d = *edi;
    i32 st = R.df * (i32)w;
    for (u32 n = *ecx; n; n--, d += st) {
        if (w == 4) M32(d) = eax;
        else if (w == 2) M16(d) = (u16)eax;
        else M8(d) = (u8)eax;
    }
    *edi = d, *ecx = 0;
}

void rt_cpuid(u32 *a, u32 *b, u32 *c, u32 *d)
{
    /* Pentium without MMX: enough for the game's CPU detection */
    if (*a == 0) { *a = 1; *b = 0x756e6547; *d = 0x49656e69; *c = 0x6c65746e; }
    else { *a = 0x525; *b = 0; *c = 0; *d = 0x1bf; }
}
