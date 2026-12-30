"""Compares every instruction used in the game with the x86 emulator Unicorn.

Usage: selftest.py PINBALL2.EXE work_folder zig [shard/shards]
"""
import ctypes
import os
import random
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import recomp as rc
import unicorn as uc
from unicorn import x86_const as ux

exe, work, zig = sys.argv[1:4]
shard, shards = (int(v) for v in (sys.argv[4] if len(sys.argv) > 4 else '0/1').split('/'))
rt = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'runtime')
os.makedirs(work, exist_ok=True)
img = rc.Image(exe)
fn = {}
todo = [rc.BASE + img.pe.OPTIONAL_HEADER.AddressOfEntryPoint] + [img.u32(r) for r in img.relocs if not img.code(r)]
while todo:
    a = todo.pop()
    if a in fn or not img.code(a) or img.thunk(a):
        continue
    fn[a] = rc.analyse(img, a)
    todo += fn[a].calls
seen, tests = set(), []
for f in fn.values():
    for a, x in f.ins.items():
        b = bytes(x.bytes)
        _, m = rc.norm(x)
        if b in seen or m in ('jmp', 'call', 'ret', 'cpuid', 'jecxz') or (m[0] == 'j') or m.startswith('loop') or x.prefix[1]:
            continue
        seen.add(b)
        # segment registers only occur in data decoded as code, and they upset Unicorn's state
        if any(o.type == rc.X86_OP_REG and x.reg_name(o.reg) in rc.SEG for o in x.operands):
            continue
        try:
            c = rc.emit(x, rc.ALL)
        except (rc.Unsupported, KeyError):
            continue
        tests.append((x, c))
# at most 25 samples per mnemonic + operand form
random.seed(1)
random.shuffle(tests)
import collections
cnt, sel = collections.Counter(), []
for t in tests:
    k = (t[0].mnemonic, tuple((o.type, o.size) for o in t[0].operands))
    cnt[k] += 1
    if cnt[k] <= 25:
        sel.append(t)
tests = sel[shard::shards]
src = ['#include "%s"' % os.path.join(rt, 'cpu.c').replace('\\', '/'), 'void rt_div0(u32 a){R.eflags|=0x80000000u;}']
for i, (x, c) in enumerate(tests):
    src.append('static void t%d(void){REGS;LOADF();%s SAVE();SAVEF();}' % (i, c))
src.append('typedef void(*tf)(void);static tf T[]={%s};' % ','.join('t%d' % i for i in range(len(tests))))
src.append('__declspec(dllexport) void run(int i,cpu_t*c,u8*m){g_mem=m;R=*c;T[i]();*c=R;}')
cf = os.path.join(work, 'selftest%d.c' % shard)
open(cf, 'w').write('\n'.join(src))
dll = os.path.abspath(os.path.join(work, 'selftest%d.dll' % shard))
subprocess.check_call([zig, 'cc', '-target', 'x86_64-windows-gnu', '-O1', '-fno-sanitize=undefined', '-w', '-shared', '-o', dll, cf])
lib = ctypes.CDLL(dll)


class Cpu(ctypes.Structure):
    _fields_ = [(r, ctypes.c_uint32) for r in rc.R32] + [(r, ctypes.c_uint32) for r in ('cf', 'zf', 'sf', 'of', 'pf')] + [
        ('df', ctypes.c_int32), ('eflags', ctypes.c_uint32), ('fst', ctypes.c_double * 8), ('ftop', ctypes.c_uint32),
        ('fcw', ctypes.c_uint16), ('fsw', ctypes.c_uint16)]


SZ = 1 << 28
WIN, WL = 0x2000000, 0x20000
mem = (ctypes.c_uint8 * SZ)()
mu = uc.Uc(uc.UC_ARCH_X86, uc.UC_MODE_32)
CODE = 0x10000000
mu.mem_map(CODE, 0x1000)
mu.mem_map(0, SZ)
UR = [getattr(ux, 'UC_X86_REG_' + r.upper()) for r in rc.R32]
FB = {'cf': 0, 'pf': 2, 'zf': 6, 'sf': 7, 'of': 11}
rnd = random.Random(7)
fails, n, skipped = collections.OrderedDict(), 0, 0
UNDEF_OF = {'shl', 'sal', 'shr', 'sar', 'rol', 'ror', 'rcl', 'rcr', 'shrd', 'shld'}
fpu = lambda m: m[0] == 'f' or m == 'wait'
for i, (x, c) in enumerate(tests):
    pre, m = rc.norm(x)
    for k in range(12):
        s = Cpu()
        for r in rc.R32:
            v = rnd.choice([0, 1, 0x7f, 0x80, 0xff, 0x7fffffff, 0x80000000, 0xffffffff, rnd.getrandbits(32), rnd.getrandbits(8), rnd.getrandbits(16)])
            setattr(s, r, v)
        mo = [o for o in x.operands if o.type == rc.X86_OP_MEM and m != 'lea']
        if pre or m[:4] in ('movs', 'stos', 'lods', 'scas', 'cmps'):
            s.esi, s.edi = WIN + rnd.randrange(0x8000), WIN + 0x10000 + rnd.randrange(0x4000)
            if pre:
                s.ecx = rnd.choice([0, 1, 3, 64, 100])
        if m in ('push', 'pop', 'leave', 'enter', 'pushal', 'popal', 'pushfd', 'popfd') or True:
            s.esp = WIN + 0x8000 + rnd.randrange(0x1000)
        if m == 'leave':
            s.ebp = WIN + 0x9000
        # point base registers into the test window
        for o in mo:
            if o.mem.index:
                setattr(s, x.reg_name(o.mem.index), rnd.randrange(0x100))
            if o.mem.base and x.reg_name(o.mem.base) != 'esp':
                setattr(s, x.reg_name(o.mem.base), (WIN + 0x8000 + rnd.randrange(0x4000) - o.mem.disp) & 0xffffffff)
        s.cf, s.zf, s.sf, s.of, s.pf = [rnd.getrandbits(1) for _ in range(5)]
        s.df = 1
        s.fcw = 0x27f | (rnd.choice([0, 0xc00]) if m[:4] == 'fist' else 0)
        s.ftop = 4
        for j in range(8):
            s.fst[j] = rnd.choice([0.0, 1.0, -1.5, 3.25, 1e10, -7e-3, rnd.uniform(-1000, 1000)])
        # affected ranges: window + absolute operands
        areas = [(WIN, WL)]
        for o in mo:
            if not o.mem.base:
                areas.append((o.mem.disp & 0xfffffff & ~0xfff, 0x3000))
        for a, l in areas:
            d = rnd.randbytes(l)
            if fpu(m) and mo and mo[0].size in (4, 8):
                d = b''.join(struct.pack('<f' if mo[0].size == 4 else '<d', rnd.uniform(-1e4, 1e4)) for _ in range(l // mo[0].size))
                off = 0
            ctypes.memmove(ctypes.addressof(mem) + a, d, l)
            mu.mem_write(a, d)
        try:
            mu.reg_write(ux.UC_X86_REG_FPCW, s.fcw)
            if fpu(m):
                # load the FPU state via FLD
                st = b''.join(struct.pack('<d', s.fst[(4 + j) & 7]) for j in range(4))
                mu.mem_write(0x1f00000, st)
                code = b'\xdb\xe3' + b''.join(b'\xdd\x05' + struct.pack('<I', 0x1f00000 + 8 * j) for j in (3, 2, 1, 0))
                mu.mem_write(CODE, code)
                mu.emu_start(CODE, CODE + len(code))
                mu.reg_write(ux.UC_X86_REG_FPCW, s.fcw)
                s.fsw = 0
            for r, u in zip(rc.R32, UR):
                mu.reg_write(u, getattr(s, r))
            mu.reg_write(ux.UC_X86_REG_EFLAGS, 2 | sum(getattr(s, q) << b for q, b in FB.items()))
            mu.mem_write(CODE, bytes(x.bytes))
            mu.emu_start(CODE, CODE + x.size, count=0 if pre else 1)
        except uc.UcError:
            skipped += 1
            continue
        if m in ('div', 'idiv'):
            # quotient overflow: a real CPU raises #DE, no meaningful comparison
            o = x.operands[0]
            sg = m == 'idiv'
            if o.type == rc.X86_OP_REG:
                nm = x.reg_name(o.reg)
                q = getattr(s, rc.R16.get(nm) or rc.R8L.get(nm) or rc.R8H.get(nm) or nm) >> (8 if nm in rc.R8H else 0)
            else:
                adr = (o.mem.disp + (getattr(s, x.reg_name(o.mem.base)) if o.mem.base else 0) + (getattr(s, x.reg_name(o.mem.index)) * o.mem.scale if o.mem.index else 0)) & 0xffffffff
                q = int.from_bytes(ctypes.string_at(ctypes.addressof(mem) + adr, 4), 'little')
            w = o.size * 8
            q &= (1 << w) - 1
            num = {8: s.eax & 0xffff, 16: ((s.edx & 0xffff) << 16) | (s.eax & 0xffff), 32: (s.edx << 32) | s.eax}[w]
            if sg:
                q -= (q >> (w - 1)) << w
                num -= (num >> (2 * w - 1)) << (2 * w)
            if q == 0:
                continue
            quo = abs(num) // abs(q) * (1 if (num < 0) == (q < 0) else -1)
            if not ((-(1 << (w - 1)) <= quo < (1 << (w - 1))) if sg else quo < (1 << w)):
                continue
        lib.run(i, ctypes.byref(s), ctypes.cast(mem, ctypes.c_void_p))
        if s.eflags & 0x80000000:
            continue
        n += 1
        bad = []
        for r, u in zip(rc.R32, UR):
            if mu.reg_read(u) != getattr(s, r):
                bad.append('%s soll %x ist %x' % (r, mu.reg_read(u), getattr(s, r)))
        ef = mu.reg_read(ux.UC_X86_REG_EFLAGS)
        chk = set(FB)
        if m in UNDEF_OF:
            chk -= {'of'}
            if m in ('shrd', 'shld'):
                pass
        if m in ('imul', 'mul'):
            chk = {'cf', 'of'}
        if m in ('div', 'idiv'):
            chk = set()
        if m == 'bt':
            chk = {'cf'}
        for q in chk:
            if (ef >> FB[q]) & 1 != getattr(s, q):
                bad.append('%s soll %d ist %d' % (q, (ef >> FB[q]) & 1, getattr(s, q)))
        for a, l in areas:
            if m in ('pushfd',):
                break
            if bytes(mu.mem_read(a, l)) != ctypes.string_at(ctypes.addressof(mem) + a, l):
                bad.append('Speicher')
        if fpu(m):
            sw = mu.reg_read(ux.UC_X86_REG_FPSW)
            if ((sw >> 11) & 7) != s.ftop:
                bad.append('ftop')
            if m in ('fcompp', 'fcomp', 'fcom', 'ftst', 'fucompp') and (sw ^ s.fsw) & 0x4500:
                bad.append('C-Flags')
        if bad:
            fails.setdefault('%s %s' % (x.mnemonic, x.op_str), bad)
print('Instruction forms:', len(cnt), 'instructions:', len(tests), 'comparisons:', n, 'skipped:', skipped, 'mismatches:', len(fails))
for k, v in list(fails.items())[:40]:
    print('  ', k, v)
sys.exit(bool(fails))
