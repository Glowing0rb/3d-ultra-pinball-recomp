"""Static recompiler: PINBALL2.EXE, PINBALL.EXE or PINBALL3.EXE (x86-32, Borland C++) -> portable C.

Usage: recomp.py program output_folder [library ...]
"""
import bisect
import collections
import hashlib
import os
import re
import sys

import pefile

import relocs
from capstone import CS_ARCH_X86, CS_MODE_32, Cs
from capstone.x86 import X86_OP_IMM, X86_OP_MEM, X86_OP_REG, X86_REG_FS, X86_REG_GS

BASE = 0x400000
CF, ZF, SF, OF, PF = 1, 2, 4, 8, 16
ALL = 31
FN = {CF: 'cf', ZF: 'zf', SF: 'sf', OF: 'of', PF: 'pf'}
R32 = ['eax', 'ecx', 'edx', 'ebx', 'esp', 'ebp', 'esi', 'edi']
R16 = {'ax': 'eax', 'cx': 'ecx', 'dx': 'edx', 'bx': 'ebx', 'sp': 'esp', 'bp': 'ebp', 'si': 'esi', 'di': 'edi'}
R8L = {'al': 'eax', 'cl': 'ecx', 'dl': 'edx', 'bl': 'ebx'}
R8H = {'ah': 'eax', 'ch': 'ecx', 'dh': 'edx', 'bh': 'ebx'}
SEG = {'cs': 0x1b, 'ds': 0x23, 'es': 0x23, 'ss': 0x23, 'fs': 0x3b, 'gs': 0}
MASK = {1: '0xffu', 2: '0xffffu', 4: '0xffffffffu'}

COND = {
    'o': (OF, 'of'), 'no': (OF, '!of'), 'b': (CF, 'cf'), 'ae': (CF, '!cf'),
    'e': (ZF, 'zf'), 'ne': (ZF, '!zf'), 'be': (CF | ZF, '(cf||zf)'), 'a': (CF | ZF, '(!cf&&!zf)'),
    's': (SF, 'sf'), 'ns': (SF, '!sf'), 'p': (PF, 'pf'), 'np': (PF, '!pf'),
    'l': (SF | OF, '(sf!=of)'), 'ge': (SF | OF, '(sf==of)'),
    'le': (ZF | SF | OF, '(zf||sf!=of)'), 'g': (ZF | SF | OF, '(!zf&&sf==of)'),
}


# Runtime functions called before the instruction at an address (version 1.0, main loop of a game
# and high score table; see runtime/enhance.c)
# Hooks per game, chosen by the SHA-256 of its program
CREEP_NIGHT = {
    0x4025bf: 'hook_step',
    0x402622: 'hook_flippers',
    0x402627: 'hook_flippers_done',
    0x40262c: 'hook_physics',
    0x402631: 'hook_physics_done',
    0x40264a: 'hook_balls',
    0x40264f: 'hook_balls_done',
    0x402687: 'hook_wait',
    0x402692: 'hook_wait_done',
    0x40269b: 'hook_loop_end',
    0x403928: 'hook_scores',    # new entry
    0x403abd: 'hook_scores',
    0x406b28: 'hook_scores',    # table cleared
    0x414730: 'hook_move_begin',    # physics of the balls
    0x4149a0: 'hook_move_length',
    0x4152d7: 'hook_move_hit',
    0x418d99: 'hook_move_restart',
    0x418e55: 'hook_move_restart',
    0x41a045: 'hook_move_rail',
    0x40c1b0: 'hook_sound',     # plays a sound effect
    0x404c71: 'hook_move_forces',
    0x404d15: 'hook_move_rest',
}
ULTRA_PINBALL = {
    0x42f018: 'hook_loop_end',      # loads a table
    0x427705: 'hook_main_window',
    0x4271be: 'hook_table_window',
    0x427b90: 'hook_state',
    0x427ef0: 'hook_step',
    0x427fb3: 'hook_flippers',
    0x4280a0: 'hook_flippers_done',
    0x4280dc: 'hook_physics',
    0x42841e: 'hook_physics_done',
    0x428701: 'hook_balls',
    0x428706: 'hook_balls_done',
    0x42881f: 'hook_wait',
    0x42882a: 'hook_wait_done',
    0x428bac: 'hook_scores',        # new entry of one of several players
    0x42811f: 'hook_move_begin',    # physics of the balls
    0x42c5b0: 'hook_move_length',
    0x42cc39: 'hook_move_hit',
    0x428209: 'hook_move_restart',
    0x435837: 'hook_move_restart',
    0x4358fc: 'hook_move_restart',
    0x4366b9: 'hook_move_rail',
    0x436951: 'hook_sound',
    0x42cf26: 'hook_move_forces',
    0x42cf9d: 'hook_move_rest',
}
# Hooks that change registers
CHANGES = {0x42cf26}
# Parts of a function that can also be called on their own: {first address: address behind the end}
PARTS = {0x4280e9: 0x42841e}        # physics of a step inside the main loop
GAMES = {
    '58385331077c0f3949e5b6320a8079e15af02d95002ab3dd4670c96e6ff9af54': CREEP_NIGHT,
    '4e675a78ba3aa5dc11d5f85f494e4beaefc7f2ea7b85f5f0ab9dc6264946696b': ULTRA_PINBALL,
}
LOST_CONTINENT = {
    0x4050fc: 'hook_step',
    0x405146: 'hook_flippers',
    0x40514b: 'hook_flippers_done hook_physics',
    0x405150: 'hook_physics_done',
    0x405169: 'hook_balls',
    0x40516e: 'hook_balls_done',
    0x4051a6: 'hook_wait',
    0x4051b1: 'hook_wait_done',
    0x4051ba: 'hook_loop_end',
    0x4062c4: 'hook_scores',    # new entry
    0x4064ac: 'hook_scores',
    0x4091f2: 'hook_scores',    # table cleared
    0x416d85: 'hook_move_begin',    # physics of the balls
    0x416ff2: 'hook_move_length',
    0x4178fa: 'hook_move_hit',
    0x41b39d: 'hook_move_restart',
    0x41b451: 'hook_move_restart',
    0x41c5d7: 'hook_move_rail',
    0x40e375: 'hook_sound',
    0x4073af: 'hook_move_forces',
    0x407455: 'hook_move_rest',
}
GAMES['67b6fe08be195b5d2d9ccd912f1170bf104b3d040b80806f363e5b53ccd5c899'] = LOST_CONTINENT
GAMES['62acae55ed42456d83ff55c6cace8ca073b231a039a8ea73f6749abd91574f8e'] = NASCAR = {
    0x41cbe6: 'hook_step',
    0x4061bf: 'hook_physics',       # each step, there can be several per image
    0x415ff0: 'hook_shadow',        # draws the shadow of a ball
    0x416076: 'hook_shadow_done',
    0x4160e0: 'hook_ball',
    0x416167: 'hook_ball_done',
    0x4157fd: 'hook_drawn',         # all sprites
    0x41ccbb: 'hook_wait',
    0x41ccc7: 'hook_wait_done',
    0x41ccd1: 'hook_loop_end',
    0x41a4f0: 'hook_sound',
}
GAMES['8c344e2d49ffa44669841f007b4d59de4e6c87b8a5216a704666610720d3ed5e'] = THRILLRIDE = {
    0x42900f: 'hook_step',
    0x40700f: 'hook_physics',
    0x417350: 'hook_shadow',
    0x4173e0: 'hook_shadow_done',
    0x417450: 'hook_ball',
    0x4175a2: 'hook_ball_done',
    0x41614c: 'hook_drawn',
    0x42910d: 'hook_wait',
    0x429119: 'hook_wait_done',
    0x429123: 'hook_loop_end',
    0x427cb0: 'hook_sound',
}
HOOKS = {}
DLL_BASE = 0x910000                 # libraries follow the stack, each at an address of its own


class Unsupported(Exception):
    pass


# ---------------------------------------------------------------- Operands
def ea(ins, op):
    m = op.mem
    parts = []
    if m.base:
        parts.append(ins.reg_name(m.base))
    if m.index:
        i = ins.reg_name(m.index)
        parts.append(i if m.scale == 1 else '%s*%du' % (i, m.scale))
    if m.disp or not parts:
        parts.append('0x%xu' % (m.disp & 0xffffffff))
    if any(p.split('*')[0] not in R32 for p in parts if not p.startswith('0x')):
        raise Unsupported('16-bit addressing')
    if ins.prefix[1] in (0x64,):
        parts.append('FS_BASE')
    elif ins.prefix[1] == 0x65:
        raise Unsupported('gs')
    return '(u32)(' + '+'.join(parts) + ')'


def rreg(n):
    if n in R32:
        return n
    if n in R16:
        return '(%s&0xffffu)' % R16[n]
    if n in R8L:
        return '(%s&0xffu)' % R8L[n]
    if n in R8H:
        return '((%s>>8)&0xffu)' % R8H[n]
    if n in SEG:
        return '%du' % SEG[n]
    raise Unsupported('register ' + n)


def rd(ins, op):
    if op.type == X86_OP_IMM:
        return '0x%xu' % (op.imm & ((1 << (op.size * 8)) - 1))
    if op.type == X86_OP_REG:
        return rreg(ins.reg_name(op.reg))
    if op.size not in (1, 2, 4):
        raise Unsupported('memory size %d' % op.size)
    return 'M%d(%s)' % (op.size * 8, ea(ins, op))


def wreg(n, v):
    if n in R32:
        return '%s=%s;' % (n, v)
    if n in R16:
        r = R16[n]
        return '%s=(%s&0xffff0000u)|((u32)(%s)&0xffffu);' % (r, r, v)
    if n in R8L:
        r = R8L[n]
        return '%s=(%s&0xffffff00u)|((u32)(%s)&0xffu);' % (r, r, v)
    if n in R8H:
        r = R8H[n]
        return '%s=(%s&0xffff00ffu)|(((u32)(%s)&0xffu)<<8);' % (r, r, v)
    if n in SEG:
        return '(void)(%s);' % v
    raise Unsupported('register ' + n)


def wr(ins, op, v):
    if op.type == X86_OP_REG:
        return wreg(ins.reg_name(op.reg), v)
    if op.size not in (1, 2, 4):
        raise Unsupported('memory size')
    return 'M%d(%s)=(u%d)(%s);' % (op.size * 8, ea(ins, op), op.size * 8, v)


def sx(e, size):
    return e if size == 4 else '(u32)(i32)(i%d)(%s)' % (size * 8, e)


def zsp(live, n):
    s = ''
    if live & ZF:
        s += 'zf=(r==0);'
    if live & SF:
        s += 'sf=(r>>%d)&1;' % (n * 8 - 1)
    if live & PF:
        s += 'pf=PARITY(r);'
    return s


# ---------------------------------------------------------------- Flag effects
def norm(ins):
    """(prefix, mnemonic)"""
    p = ins.mnemonic.split()
    return (p[0], p[1]) if len(p) == 2 else ('', p[0])


ARITH = {'add', 'sub', 'cmp', 'and', 'or', 'xor', 'test', 'neg', 'adc', 'sbb', 'fucompi', 'fcompi', 'fcomi', 'fucomi',
         'popfd', 'popf', 'imul', 'mul'}


def cond_of(m):
    if m.startswith('set'):
        return m[3:]
    if m.startswith('cmov'):
        return m[4:]
    if m[0] == 'j' and m not in ('jmp', 'jecxz', 'jcxz'):
        return m[1:]
    return None


def by_one(ins):
    """D0/D1 forms always shift by 1 (Capstone wrongly reports 0 for rcl/rcr)"""
    return ins.opcode[0] in (0xd0, 0xd1)


def fx(ins):
    """flags read, flags definitely written, flags possibly written"""
    pre, m = norm(ins)
    c = cond_of(m)
    if c in COND:
        return COND[c][0], 0, 0
    if m in ('adc', 'sbb'):
        return CF, ALL, 0
    if m in ARITH:
        return 0, ALL, 0
    if m in ('inc', 'dec'):
        return 0, ALL & ~CF, 0
    if m in ('shl', 'sal', 'shr', 'sar', 'shrd', 'shld'):
        o = ins.operands[-1]
        if by_one(ins):
            return 0, ALL, 0
        if len(ins.operands) >= 2 and o.type == X86_OP_IMM:
            return 0, (ALL if o.imm & 31 else 0), 0
        if len(ins.operands) == 1:
            return 0, ALL, 0
        return ALL, 0, ALL
    if m in ('rol', 'ror'):
        return CF | OF, 0, CF | OF
    if m in ('rcl', 'rcr'):
        return CF | OF, 0, CF | OF
    if m in ('cmpsb', 'cmpsd', 'cmpsw', 'scasb', 'scasd', 'scasw'):
        if pre:
            return ALL, 0, ALL
        return 0, ALL, 0
    if m == 'sahf':
        return 0, CF | ZF | SF | PF, 0
    if m in ('lahf', 'pushfd', 'pushf'):
        return ALL, 0, 0
    if m in ('clc', 'stc'):
        return 0, CF, 0
    if m == 'cmc':
        return CF, CF, 0
    if m == 'bt':
        return 0, CF, 0
    if m in ('loope', 'loopne'):
        return ZF, 0, 0
    if m == 'salc':
        return CF, 0, 0
    if m in ('daa', 'das', 'aaa', 'aas', 'aam', 'aad', 'arpl', 'verw'):
        return 0, ALL, 0
    return 0, 0, 0


# ---------------------------------------------------------------- FPU
def fpu(ins, m):
    ops = ins.operands
    st = lambda i: 'ST(%d)' % i

    def ri(o):
        return ins.reg_name(o.reg)

    def sti(o):
        g = re.match(r'st\((\d)\)$', ri(o))
        return int(g.group(1)) if g else 0

    def memf(o):
        if o.size == 4:
            return '(double)rdf32(%s)' % ea(ins, o)
        if o.size == 8:
            return 'rdf64(%s)' % ea(ins, o)
        if o.size == 10:
            return 'rdf80(%s)' % ea(ins, o)
        raise Unsupported('fpu mem')

    def memi(o):
        return {2: '(double)(i16)M16(%s)', 4: '(double)(i32)M32(%s)', 8: '(double)(i64)M64(%s)'}[o.size] % ea(ins, o)

    if m == 'fld':
        v = memf(ops[0]) if ops[0].type == X86_OP_MEM else st(sti(ops[0]))
        return '{double t=%s;FPUSH(t);}' % v
    if m == 'fild':
        return '{double t=%s;FPUSH(t);}' % memi(ops[0])
    if m in ('fld1', 'fldz', 'fldpi', 'fldl2e', 'fldln2', 'fldlg2', 'fldl2t'):
        return 'FPUSH(%s);' % {'fld1': '1.0', 'fldz': '0.0', 'fldpi': '3.14159265358979323846',
                               'fldl2e': '1.44269504088896340736', 'fldln2': '0.69314718055994530942',
                               'fldlg2': '0.30102999566398119521', 'fldl2t': '3.32192809488736234787'}[m]
    if m in ('fst', 'fstp'):
        o = ops[0]
        if o.type == X86_OP_MEM:
            f = {4: 'wrf32', 8: 'wrf64', 10: 'wrf80'}[o.size]
            s = '%s(%s,ST(0));' % (f, ea(ins, o))
        else:
            s = 'ST(%d)=ST(0);' % sti(o)
        return s + ('FPOP();' if m == 'fstp' else '')
    if m in ('fist', 'fistp'):
        o = ops[0]
        f = {2: 'M16(%s)=(u16)f2i16(ST(0));', 4: 'M32(%s)=(u32)f2i32(ST(0));', 8: 'M64(%s)=(u64)f2i64(ST(0));'}[o.size]
        return f % ea(ins, o) + ('FPOP();' if m == 'fistp' else '')
    b = {'fadd': 'a+b', 'fsub': 'a-b', 'fsubr': 'b-a', 'fmul': 'a*b', 'fdiv': 'a/b', 'fdivr': 'b/a'}
    if m in b or (m[:2] == 'fi' and 'f' + m[2:] in b):
        e = b.get(m) or b['f' + m[2:]]
        if len(ops) == 1 and ops[0].type == X86_OP_MEM:
            v = memf(ops[0]) if m in b else memi(ops[0])
            return '{double a=ST(0),b=%s;ST(0)=%s;}' % (v, e)
        if len(ops) == 1:
            d, s = 0, sti(ops[0])
            if ins.bytes[0] == 0xdc:
                d, s = s, 0
        else:
            d, s = sti(ops[0]), sti(ops[1])
        return '{double a=ST(%d),b=ST(%d);ST(%d)=%s;}' % (d, s, d, e)
    if m in ('faddp', 'fsubp', 'fsubrp', 'fmulp', 'fdivp', 'fdivrp'):
        d = sti(ops[0]) if ops else 1
        return '{double a=ST(%d),b=ST(0);ST(%d)=%s;FPOP();}' % (d, d, b[m[:-1]])
    if m in ('fcom', 'fcomp', 'fucom', 'fucomp', 'ficom', 'ficomp'):
        if ops and ops[0].type == X86_OP_MEM:
            v = memi(ops[0]) if m[1] == 'i' else memf(ops[0])
        else:
            v = 'ST(%d)' % (sti(ops[0]) if ops else 1)
        return 'fcmp(ST(0),%s);' % v + ('FPOP();' if m[-1] == 'p' else '')
    if m in ('fcompp', 'fucompp'):
        return 'fcmp(ST(0),ST(1));FPOP();FPOP();'
    if m in ('fcomi', 'fucomi', 'fcompi', 'fucompi'):
        i = sti(ops[-1])
        s = '{double a=ST(0),b=ST(%d);int un=(a!=a)||(b!=b);cf=un||a<b;zf=un||a==b;pf=un;of=0;sf=0;}' % i
        return s + ('FPOP();' if m.endswith('pi') else '')
    if m == 'ftst':
        return 'fcmp(ST(0),0.0);'
    if m == 'fxch':
        i = sti(ops[-1]) if ops else 1
        return '{double t=ST(0);ST(0)=ST(%d);ST(%d)=t;}' % (i, i)
    one = {'fchs': '-ST(0)', 'fabs': 'fabs(ST(0))', 'fsqrt': 'sqrt(ST(0))', 'fsin': 'sin(ST(0))',
           'fcos': 'cos(ST(0))', 'frndint': 'frnd(ST(0))'}
    if m in one:
        return 'ST(0)=%s;' % one[m]
    if m == 'fpatan':
        return '{double t=atan2(ST(1),ST(0));FPOP();ST(0)=t;}'
    if m in ('fnstsw', 'fstsw'):
        return wr(ins, ops[0], 'fpu_sw()')
    if m in ('fnstcw', 'fstcw'):
        return wr(ins, ops[0], 'R.fcw')
    if m == 'fldcw':
        return 'R.fcw=%s;' % rd(ins, ops[0])
    if m in ('fninit', 'finit'):
        return 'R.fcw=0x37f;R.fsw=0;R.ftop=0;'
    if m in ('fnclex', 'fclex', 'wait', 'fwait', 'fnop'):
        return ';'
    if m == 'fxam':
        return 'fxam();'
    raise Unsupported(m)


# ---------------------------------------------------------------- Integer instructions
def emit(ins, live):
    """C code of an instruction without control flow; live = flags needed afterwards"""
    pre, m = norm(ins)
    ops = ins.operands
    if m[0] == 'f' or m == 'wait':
        return fpu(ins, m)
    n = ops[0].size if ops else 4
    T = 'u%d' % (n * 8)
    c = cond_of(m)
    if m.startswith('set') and c in COND:
        return wr(ins, ops[0], '(%s)?1:0' % COND[c][1])
    if m.startswith('cmov') and c in COND:
        return 'if(%s){%s}' % (COND[c][1], wr(ins, ops[0], rd(ins, ops[1])))
    if m == 'mov':
        return wr(ins, ops[0], rd(ins, ops[1]))
    if m == 'movzx':
        return wr(ins, ops[0], rd(ins, ops[1]))
    if m == 'movsx':
        return wr(ins, ops[0], sx(rd(ins, ops[1]), ops[1].size))
    if m == 'lea':
        s, ins2 = ops[1], ins
        e = ea(ins2, s).replace('+FS_BASE', '')
        return wr(ins, ops[0], e)
    if m in ('add', 'adc'):
        s = '{%s a=(%s)%s,b=(%s)%s,r=(%s)(a+b%s);' % (T, T, rd(ins, ops[0]), T, rd(ins, ops[1]), T, '+cf' if m == 'adc' else '')
        if live & CF:
            s += 'cf=(r<a);' if m == 'add' else 'cf=cf?(r<=a):(r<a);'
        if live & OF:
            s += 'of=((a^r)&(b^r))>>%d&1;' % (n * 8 - 1)
        return s + zsp(live, n) + wr(ins, ops[0], 'r') + '}'
    if m in ('sub', 'sbb', 'cmp'):
        s = '{%s a=(%s)%s,b=(%s)%s,r=(%s)(a-b%s);' % (T, T, rd(ins, ops[0]), T, rd(ins, ops[1]), T, '-cf' if m == 'sbb' else '')
        if live & CF:
            s += 'cf=(a<b);' if m != 'sbb' else 'cf=cf?(a<=b):(a<b);'
        if live & OF:
            s += 'of=((a^b)&(a^r))>>%d&1;' % (n * 8 - 1)
        return s + zsp(live, n) + (wr(ins, ops[0], 'r') if m != 'cmp' else '(void)r;') + '}'
    if m in ('and', 'or', 'xor', 'test'):
        o = {'and': '&', 'test': '&', 'or': '|', 'xor': '^'}[m]
        if m == 'xor' and ops[0].type == ops[1].type == X86_OP_REG and ops[0].reg == ops[1].reg:
            s = '{%s r=0;' % T
        else:
            s = '{%s r=(%s)(%s%s%s);' % (T, T, rd(ins, ops[0]), o, rd(ins, ops[1]))
        if live & CF:
            s += 'cf=0;'
        if live & OF:
            s += 'of=0;'
        return s + zsp(live, n) + (wr(ins, ops[0], 'r') if m != 'test' else '(void)r;') + '}'
    if m in ('inc', 'dec'):
        s = '{%s r=(%s)(%s%s1);' % (T, T, rd(ins, ops[0]), '+' if m == 'inc' else '-')
        if live & OF:
            s += 'of=(r==(%s)%s);' % (T, '(1u<<%d)' % (n * 8 - 1) if m == 'inc' else '((1u<<%d)-1)' % (n * 8 - 1))
        return s + zsp(live, n) + wr(ins, ops[0], 'r') + '}'
    if m == 'neg':
        s = '{%s a=(%s)%s,r=(%s)(0-a);' % (T, T, rd(ins, ops[0]), T)
        if live & CF:
            s += 'cf=(a!=0);'
        if live & OF:
            s += 'of=(a==(%s)(1u<<%d));' % (T, n * 8 - 1)
        return s + zsp(live, n) + wr(ins, ops[0], 'r') + '}'
    if m == 'not':
        return wr(ins, ops[0], '~' + rd(ins, ops[0]))
    if m == 'imul':
        if len(ops) == 1:
            a = sx(rd(ins, ops[0]), n)
            if n == 4:
                s = '{i64 r=(i64)(i32)eax*(i64)(i32)%s;eax=(u32)r;edx=(u32)((u64)r>>32);' % a
                f = 'r!=(i64)(i32)r'
            elif n == 2:
                s = '{i32 r=(i32)(i16)eax*(i32)%s;%s%s' % (a, wreg('ax', 'r'), wreg('dx', '((u32)r>>16)'))
                f = 'r!=(i32)(i16)r'
            else:
                s = '{i32 r=(i32)(i8)eax*(i32)%s;%s' % (a, wreg('ax', 'r'))
                f = 'r!=(i32)(i8)r'
        else:
            a, b = (ops[0], ops[1]) if len(ops) == 2 else (ops[1], ops[2])
            s = '{i64 r=(i64)(i32)%s*(i64)(i32)%s;%s' % (sx(rd(ins, a), n), sx(rd(ins, b), b.size if b.type != X86_OP_IMM else n), wr(ins, ops[0], '(u32)r'))
            f = 'r!=(i64)(i%d)r' % (n * 8)
        if live & (CF | OF):
            s += 'cf=of=(%s);' % f
        return s + '}'
    if m == 'mul':
        a = rd(ins, ops[0])
        if n == 4:
            s = '{u64 r=(u64)eax*(u64)%s;eax=(u32)r;edx=(u32)(r>>32);' % a
            f = '(r>>32)!=0'
        elif n == 2:
            s = '{u32 r=(eax&0xffffu)*%s;%s%s' % (a, wreg('ax', 'r'), wreg('dx', '(r>>16)'))
            f = '(r>>16)!=0'
        else:
            s = '{u32 r=(eax&0xffu)*%s;%s' % (a, wreg('ax', 'r'))
            f = '(r>>8)!=0'
        if live & (CF | OF):
            s += 'cf=of=(%s);' % f
        return s + '}'
    if m in ('div', 'idiv'):
        a = rd(ins, ops[0])
        A = '0x%xu' % ins.address
        if n == 4 and m == 'div':
            return '{u32 b=%s;u64 a=((u64)edx<<32)|eax;if(!b)rt_div0(%s);else{eax=(u32)(a/b);edx=(u32)(a%%b);}}' % (a, A)
        if n == 4:
            return ('{i32 b=(i32)%s;i64 a=(i64)(((u64)edx<<32)|eax);if(!b)rt_div0(%s);else if(b==-1){eax=(u32)(0-(u64)a);edx=0;}'
                    'else{eax=(u32)(a/b);edx=(u32)(a%%b);}}') % (a, A)
        if n == 2 and m == 'div':
            return '{u32 b=%s,a=((edx&0xffffu)<<16)|(eax&0xffffu);if(!b)rt_div0(%s);else{%s%s}}' % (a, A, wreg('ax', 'a/b'), wreg('dx', 'a%b'))
        if n == 2:
            return '{i32 b=(i16)%s;i64 a=(i32)(((edx&0xffffu)<<16)|(eax&0xffffu));if(!b)rt_div0(%s);else{%s%s}}' % (a, A, wreg('ax', '(u32)(a/b)'), wreg('dx', '(u32)(a%b)'))
        if m == 'div':
            return '{u32 b=%s,a=eax&0xffffu;if(!b)rt_div0(%s);else{%s}}' % (a, A, wreg('ax', '((a/b)&0xffu)|((a%b)<<8)'))
        return '{i32 b=(i8)%s,a=(i16)eax;if(!b)rt_div0(%s);else{%s}}' % (a, A, wreg('ax', '((u32)(a/b)&0xffu)|((u32)(a%b)<<8)'))
    if m in ('shl', 'sal', 'shr', 'sar', 'rol', 'ror', 'rcl', 'rcr'):
        k = '1u' if by_one(ins) or len(ops) < 2 else rd(ins, ops[1])
        N = n * 8
        s = '{u32 k=%s&31u;%s a=(%s)%s;if(k){' % (k, T, T, rd(ins, ops[0]))
        if m in ('shl', 'sal'):
            s += '%s r=(%s)((u64)a<<k);' % (T, T)
            if live & (CF | OF):
                s += 'cf=((u64)a<<k)>>%d&1;' % N
            if live & OF:
                s += 'of=((r>>%d)&1)^cf;' % (N - 1)
            s += zsp(live, n)
        elif m == 'shr':
            s += '%s r=(%s)((u64)a>>k);' % (T, T)
            if live & CF:
                s += 'cf=((u64)a>>(k-1))&1;'
            if live & OF:
                s += 'of=(a>>%d)&1;' % (N - 1)
            s += zsp(live, n)
        elif m == 'sar':
            s += '%s r=(%s)((i64)(i%d)a>>k);' % (T, T, N)
            if live & CF:
                s += 'cf=((i64)(i%d)a>>(k-1))&1;' % N
            if live & OF:
                s += 'of=0;'
            s += zsp(live, n)
        elif m == 'rol':
            s += 'u32 q=k%%%d;%s r=(%s)(((u64)a<<q)|((u64)a>>(%d-q)));' % (N, T, T, N)
            if live & (CF | OF):
                s += 'cf=r&1;of=((r>>%d)&1)^cf;' % (N - 1)
        elif m == 'ror':
            s += 'u32 q=k%%%d;%s r=(%s)(((u64)a>>q)|((u64)a<<(%d-q)));' % (N, T, T, N)
            if live & (CF | OF):
                s += 'cf=(r>>%d)&1;of=((r>>%d)^(r>>%d))&1;' % (N - 1, N - 1, N - 2)
        elif m == 'rcl':
            s += 'u32 q=k%%%d;%s r=a;while(q--){u32 t=(r>>%d)&1;r=(%s)((r<<1)|cf);cf=t;}of=((r>>%d)&1)^cf;' % (N + 1, T, N - 1, T, N - 1)
        else:
            s += 'u32 q=k%%%d;%s r=a;while(q--){u32 t=r&1;r=(%s)((r>>1)|((u32)cf<<%d));cf=t;}of=((r>>%d)^(r>>%d))&1;' % (N + 1, T, T, N - 1, N - 1, N - 2)
        return s + wr(ins, ops[0], 'r') + '}}'
    if m in ('shrd', 'shld'):
        if n != 4:
            raise Unsupported('shrd16')
        s = '{u32 k=%s&31u,a=%s,b=%s;if(k){' % (rd(ins, ops[2]), rd(ins, ops[0]), rd(ins, ops[1]))
        if m == 'shrd':
            s += 'u32 r=(a>>k)|(b<<(32-k));' + ('cf=(a>>(k-1))&1;' if live & CF else '')
        else:
            s += 'u32 r=(a<<k)|(b>>(32-k));' + ('cf=(a>>(32-k))&1;' if live & CF else '')
        if live & OF:
            s += 'of=((a^r)>>31)&1;'
        return s + zsp(live, 4) + wr(ins, ops[0], 'r') + '}}'
    if m == 'bt' and ops[0].type == X86_OP_REG:
        return 'cf=(%s>>(%s&%d))&1;' % (rd(ins, ops[0]), rd(ins, ops[1]), n * 8 - 1)
    if m == 'bswap':
        r = ins.reg_name(ops[0].reg)
        return '%s=BSWAP(%s);' % (r, r)
    if m == 'xchg':
        return '{u32 a=%s,b=%s;%s%s}' % (rd(ins, ops[0]), rd(ins, ops[1]), wr(ins, ops[0], 'b'), wr(ins, ops[1], 'a'))
    if m == 'push':
        if 0x66 in ins.prefix:
            return '{u32 t=%s;esp-=2;M16(esp)=(u16)t;}' % rd(ins, ops[0])
        v = '0x%xu' % (ops[0].imm & 0xffffffff) if ops[0].type == X86_OP_IMM else rd(ins, ops[0])
        return '{u32 t=%s;esp-=4;M32(esp)=t;}' % v
    if m == 'pop':
        if 0x66 in ins.prefix:
            return '{u32 t=M16(esp);esp+=2;%s}' % wr(ins, ops[0], 't')
        return '{u32 t=M32(esp);esp+=4;%s}' % wr(ins, ops[0], 't')
    if m in ('pushal', 'pushad'):
        return '{u32 s=esp;' + ''.join('esp-=4;M32(esp)=%s;' % ('s' if r == 'esp' else r) for r in R32) + '}'
    if m in ('popal', 'popad'):
        return ''.join('%sesp+=4;' % ('' if r == 'esp' else r + '=M32(esp);') for r in reversed(R32))
    if m in ('pushfd', 'pushf'):
        return '{u32 t=R.eflags|cf|(pf<<2)|(zf<<6)|(sf<<7)|((u32)(R.df<0)<<10)|(of<<11)|2;esp-=4;M32(esp)=t;}'
    if m in ('popfd', 'popf'):
        return '{u32 t=M32(esp);esp+=4;cf=t&1;pf=(t>>2)&1;zf=(t>>6)&1;sf=(t>>7)&1;of=(t>>11)&1;R.df=(t&0x400)?-1:1;R.eflags=t&0x240000u;}'
    if m == 'enter' and ops[1].imm == 0:
        return 'esp-=4;M32(esp)=ebp;ebp=esp;esp-=%du;' % ops[0].imm
    if m == 'leave':
        return 'esp=ebp;ebp=M32(esp);esp+=4;'
    if m == 'cdq':
        return 'edx=(u32)((i32)eax>>31);'
    if m == 'cwde':
        return 'eax=(u32)(i32)(i16)eax;'
    if m == 'cbw':
        return wreg('ax', '(u32)(i32)(i8)eax')
    if m == 'cwd':
        return wreg('dx', '(eax&0x8000u)?0xffffu:0u')
    if m == 'sahf':
        return 'cf=(eax>>8)&1;pf=(eax>>10)&1;zf=(eax>>14)&1;sf=(eax>>15)&1;'
    if m == 'lahf':
        return wreg('ah', '(cf|(pf<<2)|(zf<<6)|(sf<<7)|2)')
    if m == 'clc':
        return 'cf=0;'
    if m == 'stc':
        return 'cf=1;'
    if m == 'cmc':
        return 'cf=!cf;'
    if m == 'cld':
        return 'R.df=1;'
    if m == 'std':
        return 'R.df=-1;'
    if m == 'nop':
        return ';'
    if m == 'xlatb':
        return wreg('al', 'M8(ebx+(eax&0xffu))')
    if m == 'cpuid':
        return 'rt_cpuid(&eax,&ebx,&ecx,&edx);'
    g = re.match(r'(movs|stos|lods|cmps|scas)([bwd])$', m)
    if g:
        w = {'b': 1, 'w': 2, 'd': 4}[g.group(2)]
        k, b = g.group(1), w * 8
        d = '(u32)(R.df*%d)' % w
        acc = {1: 'al', 2: 'ax', 4: 'eax'}[w]
        T = 'u%d' % b
        if k == 'movs':
            return 'rep_movs(&edi,&esi,&ecx,%d);' % w if pre else 'M%d(edi)=M%d(esi);esi+=%s;edi+=%s;' % (b, b, d, d)
        if k == 'stos':
            return 'rep_stos(&edi,&ecx,eax,%d);' % w if pre else 'M%d(edi)=(%s)eax;edi+=%s;' % (b, T, d)
        if k == 'lods':
            one = '%sesi+=%s;' % (wreg(acc, 'M%d(esi)' % b), d)
            return 'while(ecx){ecx--;%s}' % one if pre else one
        a, bb = ('M%d(esi)' % b, 'M%d(edi)' % b) if k == 'cmps' else ('(%s)eax' % T, 'M%d(edi)' % b)
        one = '%s a=%s,b=%s,r=(%s)(a-b);cf=a<b;of=((a^b)&(a^r))>>%d&1;%s' % (T, a, bb, T, b - 1, zsp(ALL, w))
        one += ('esi+=%s;' % d if k == 'cmps' else '') + 'edi+=%s;' % d
        if not pre:
            return '{%s}' % one
        return 'while(ecx){ecx--;%s if(%szf)break;}' % (one, '' if pre == 'repne' else '!')
    raise Unsupported(m)


# ---------------------------------------------------------------- Analysis
class Image:
    """The program and its libraries in one address space. The libraries all want the same address,
    so each one is relocated; the loader of the runtime does the same."""

    def __init__(self, path, libraries=()):
        self.im = bytearray()
        self.ranges, self.relocs, self.imports, self.entries, self.libraries = [], [], {}, [], []
        self.sha, self.entry = self.add(path, BASE)
        base = DLL_BASE
        for p in libraries:
            sha, entry = self.add(p, base)
            self.libraries.append((os.path.basename(p).upper(), base, entry, sha))
            base = BASE + len(self.im)
        self.im = bytes(self.im)
        self.relocs.sort()
        self.relset = set(self.relocs)
        self.md = Cs(CS_ARCH_X86, CS_MODE_32)
        self.md.detail = True
        self.cache = {}

    def add(self, path, base):
        with open(path, 'rb') as f:
            file = f.read()
        pe = pefile.PE(data=file)
        im = bytearray(pe.get_memory_mapped_image())
        im += b'\0' * ((pe.OPTIONAL_HEADER.SizeOfImage - len(im)) if base == BASE else -len(im) % 0x10000)
        delta = base - pe.OPTIONAL_HEADER.ImageBase
        s = pe.sections[0]
        text = (base + s.VirtualAddress, base + s.VirtualAddress + s.Misc_VirtualSize)
        if hasattr(pe, 'DIRECTORY_ENTRY_BASERELOC'):
            places = [base + e.rva for r in pe.DIRECTORY_ENTRY_BASERELOC for e in r.entries if e.type == 3]
        else:
            assert base == pe.OPTIONAL_HEADER.ImageBase
            data = [(base + x.VirtualAddress, base + x.VirtualAddress + min(x.Misc_VirtualSize, x.SizeOfRawData))
                    for x in pe.sections if x.Name.strip(b'\0') in (b'.rdata', b'.data')]
            places = relocs.find(bytes(im), base, text, data, [base + pe.OPTIONAL_HEADER.AddressOfEntryPoint])
        for a in places:
            self.relocs.append(a)
            if delta:
                rva = a - base
                v = int.from_bytes(im[rva:rva + 4], 'little') + delta
                im[rva:rva + 4] = (v & 0xffffffff).to_bytes(4, 'little')
        self.ranges.append(text)
        for d in pe.DIRECTORY_ENTRY_IMPORT:
            for i in d.imports:
                self.imports[i.address + delta] = i.name.decode()
        if hasattr(pe, 'DIRECTORY_ENTRY_EXPORT'):
            self.entries += [base + x.address for x in pe.DIRECTORY_ENTRY_EXPORT.symbols]
        self.im += b'\0' * (base - BASE - len(self.im)) + im
        return hashlib.sha256(file).hexdigest(), base + pe.OPTIONAL_HEADER.AddressOfEntryPoint

    def u32(self, a):
        return int.from_bytes(self.im[a - BASE:a - BASE + 4], 'little')

    def code(self, a):
        return any(lo <= a < hi for lo, hi in self.ranges)

    def ins(self, a):
        if a not in self.cache:
            x = None
            if self.code(a):
                x = next(self.md.disasm(self.im[a - BASE:a - BASE + 16], a, 1), None)
            self.cache[a] = x
        return self.cache[a]

    def thunk(self, a):
        x = self.ins(a)
        if x is not None and x.mnemonic == 'jmp' and x.operands[0].type == X86_OP_MEM:
            m = x.operands[0].mem
            if not m.base and not m.index:
                return self.imports.get(m.disp & 0xffffffff)
        return None


class Func:
    pass


def analyse(img, entry):
    f = Func()
    f.entry, f.ins, f.tables = entry, {}, {}
    f.calls, f.consts, f.bad = set(), set(), set()
    f.leaders = {entry}
    todo = [entry]
    while todo:
        a = todo.pop()
        while a not in f.ins and a != PARTS.get(entry):
            x = img.ins(a)
            if x is None:
                f.bad.add(a)
                break
            f.ins[a] = x
            pre, m = norm(x)
            nx = a + x.size
            i = bisect.bisect_left(img.relocs, a)
            while i < len(img.relocs) and img.relocs[i] < nx:
                v = img.u32(img.relocs[i])
                if img.code(v):
                    f.consts.add(v)
                i += 1
            if m in ('ret', 'retf', 'iretd', 'hlt', 'int3', 'int1', 'into'):
                break
            if m == 'jmp':
                o = x.operands[0]
                if o.type == X86_OP_IMM:
                    todo.append(o.imm & 0xffffffff)
                    f.leaders.add(o.imm & 0xffffffff)
                elif o.type == X86_OP_MEM and o.mem.index and o.mem.scale == 4 and not o.mem.base:
                    T, t = o.mem.disp & 0xffffffff, []
                    p = T
                    # include tables with a negative index (Borland block copies)
                    q = T - 4
                    while q in img.relset and img.code(img.u32(q)) and T - q <= 64 and q >= nx:
                        t.insert(0, (q, img.u32(q)))
                        q -= 4
                    if p not in img.relset:                  # some tables start at index 1
                        p += 4
                    while p in img.relset and img.code(img.u32(p)):
                        t.append((p, img.u32(p)))
                        p += 4
                    f.tables[a] = t
                    for _, v in t:
                        todo.append(v)
                        f.leaders.add(v)
                break
            if m == 'call':
                o = x.operands[0]
                if o.type == X86_OP_IMM:
                    f.calls.add(o.imm & 0xffffffff)
            elif m[0] == 'j' or m.startswith('loop'):
                t = x.operands[0].imm & 0xffffffff
                todo.append(t)
                f.leaders.add(t)
            a = nx
    return f


def successors(f, a):
    x = f.ins[a]
    _, m = norm(x)
    nx = a + x.size
    if m in ('ret', 'retf', 'iretd', 'hlt', 'int3', 'int1', 'into'):
        return []
    if m == 'jmp':
        o = x.operands[0]
        if o.type == X86_OP_IMM:
            return [o.imm & 0xffffffff]
        return [v for _, v in f.tables.get(a, [])]
    if m[0] == 'j' or m.startswith('loop'):
        return [x.operands[0].imm & 0xffffffff, nx]
    return [nx]


def liveness(f, flagret, flagin, entries):
    """Live flags after each instruction (backward data flow)"""
    livein, order = collections.defaultdict(int), sorted(f.ins, reverse=True)
    liveout = {}
    ch = True
    while ch:
        ch = False
        for a in order:
            x = f.ins[a]
            _, m = norm(x)
            out = 0
            for s in successors(f, a):
                out |= livein[s]
            if m == 'ret':
                out = ALL if f.entry in flagret else 0
            if m == 'jmp' and x.operands[0].type == X86_OP_IMM:
                t = x.operands[0].imm & 0xffffffff
                if t not in f.ins and f.entry in flagret:
                    out |= ALL
            if m == 'call':
                inn = 0
                if x.operands[0].type == X86_OP_IMM and (x.operands[0].imm & 0xffffffff) in flagin:
                    inn = ALL
            else:
                r, w, _ = fx(x)
                inn = r | (out & ~w)
            liveout[a] = out
            if inn != livein[a]:
                livein[a] = inn
                ch = True
    return livein, liveout


def main():
    img = Image(sys.argv[1], sys.argv[3:])
    if img.sha not in GAMES:
        sys.exit('Unknown version of the program: ' + img.sha)
    HOOKS.update(GAMES[img.sha])
    if GAMES[img.sha] is not ULTRA_PINBALL:
        PARTS.clear()
        CHANGES.clear()
    out = sys.argv[2]
    os.makedirs(out, exist_ok=True)
    seeds = {img.entry} | set(PARTS) | {e for _, _, e, _ in img.libraries} | ({e for e in img.entries if img.code(e)} if img.libraries else set())
    for r in img.relocs:
        if not img.code(r) and img.code(img.u32(r)):
            seeds.add(img.u32(r))
    funcs, todo = {}, list(seeds)
    while todo:
        a = todo.pop()
        if a in funcs or not img.code(a) or img.thunk(a):
            continue
        f = funcs[a] = analyse(img, a)
        todo += f.calls
        tb = {v for t in f.tables.values() for _, v in t} | {x.operands[0].mem.disp & 0xffffffff for x in (f.ins[k] for k in f.tables)}
        todo += [c for c in f.consts if c not in tb and c not in f.ins]
        # pointers located in the code segment (exception/type tables, pointer lists)
    # relocations in code outside any reached instruction -> data tables with code pointers
    covered = set()
    for f in funcs.values():
        for a, x in f.ins.items():
            covered.update(range(a, a + x.size))
        for t in f.tables.values():
            covered.update(p for p, _ in t)
    extra = {img.u32(r) for r in img.relocs if img.code(r) and r not in covered and img.code(img.u32(r))}
    todo = list(extra)
    while todo:
        a = todo.pop()
        if a in funcs or not img.code(a) or img.thunk(a):
            continue
        f = funcs[a] = analyse(img, a)
        todo += f.calls
    funcs = {a: f for a, f in funcs.items() if f.ins}        # the rest was data that looks like a pointer
    # functions whose callers read flags after the call
    flagret, flagin = set(), set()
    while True:
        n = (len(flagret), len(flagin))
        for f in funcs.values():
            li, lo = liveness(f, flagret, flagin, None)
            f.li, f.lo = li, lo
            if li[f.entry]:
                flagin.add(f.entry)
            for a, x in f.ins.items():
                if norm(x)[1] == 'call' and lo[a] and x.operands[0].type == X86_OP_IMM:
                    flagret.add(x.operands[0].imm & 0xffffffff)
        if n == (len(flagret), len(flagin)):
            break
    print('Functions:', len(funcs), 'returning flags:', [hex(x) for x in sorted(flagret)][:40], 'taking flags:', len(flagin))

    used_imports = set(img.imports.values())
    hdr = ['#pragma once', '#include "cpu.h"', '#define EXE_SHA256 "%s"' % img.sha]
    for i in sorted(used_imports):
        hdr.append('void hle_%s(void);' % i)
    for a in sorted(funcs):
        hdr.append('void f_%x(void);' % a)
    open(os.path.join(out, 'funcs.h'), 'w', newline='\n').write('\n'.join(hdr) + '\n')
    unsup = collections.Counter()
    chunks, cur, size, tot = [], [], 0, 0
    for a in sorted(funcs):
        s = gen(img, funcs, funcs[a], flagret, flagin, unsup)
        cur.append(s)
        size += len(s)
        if size > 600000:
            chunks.append(cur)
            cur, size = [], 0
    chunks.append(cur)
    for old in os.listdir(out):
        if re.match(r'code_\d+\.c$', old):
            os.remove(os.path.join(out, old))
    for i, c in enumerate(chunks):
        open(os.path.join(out, 'code_%02d.c' % i), 'w', newline='\n').write('#include "funcs.h"\n' + ''.join(c))
    t = ['#include "funcs.h"', 'const rt_func rt_funcs[]={']
    t += ['{0x%x,f_%x},' % (a, a) for a in sorted(funcs)]
    t += ['{0,0}};', 'const rt_import rt_imports[]={']
    t += ['{0x%x,"%s",hle_%s},' % (a, n, n) for a, n in sorted(img.imports.items())]
    t += ['{0,0,0}};', 'const char rt_exe_sha256[]=EXE_SHA256;', 'const u32 rt_entry=0x%xu;' % img.entry]
    t += ['const rt_library rt_libraries[]={']
    t += ['{"%s",0x%xu,0x%xu,"%s"},' % x for x in img.libraries]
    t += ['{0,0,0,0}};']
    open(os.path.join(out, 'tables.c'), 'w', newline='\n').write('\n'.join(t) + '\n')
    print('Files:', len(chunks), 'unsupported (traps only):', dict(unsup.most_common(40)))


SAVE = 'SAVE();'
LOAD = 'LOAD();'


def gen(img, funcs, f, flagret, flagin, unsup):
    o = ['void f_%x(void){REGS;' % f.entry]
    if f.entry in flagin:
        o.append('LOADF();')
    order = sorted(f.ins)
    if order[0] != f.entry:
        o.append('goto L_%x;' % f.entry)
        f.leaders.add(f.entry)
    exitf = 'SAVEF();' if f.entry in flagret else ''

    def goto(t, live=0):
        if t in f.ins:
            return 'goto L_%x;' % t
        if t == PARTS.get(f.entry):
            return '{esp+=4;%sreturn;}' % SAVE
        return '{rt_bad(0x%xu);return;}' % t

    prev_end = None
    for a in order:
        x = f.ins[a]
        pre, m = norm(x)
        nx = a + x.size
        if prev_end is not None and prev_end != a:
            o.append(goto(prev_end))
        lab = 'L_%x:;' % a if a in f.leaders or prev_end != a else ''
        # jump into the middle of an instruction / fallthrough targets without a label
        prev_end = nx
        live = f.lo[a]
        try:
            if m == 'ret':
                k = x.operands[0].imm if x.operands else 0
                s = 'esp+=%du;%s%sreturn;' % (4 + k, exitf, SAVE)
                prev_end = None
            elif m == 'jmp':
                p = x.operands[0]
                prev_end = None
                if p.type == X86_OP_IMM:
                    s = goto(p.imm & 0xffffffff)
                elif a in f.tables:
                    s = 'switch(%s){' % ea(x, p)
                    s += ''.join('case 0x%xu:goto L_%x;' % (q, v) for q, v in f.tables[a])
                    s += '}rt_bad(0x%xu);return;' % a
                else:
                    im = None
                    if p.type == X86_OP_MEM and not p.mem.base and not p.mem.index:
                        im = img.imports.get(p.mem.disp & 0xffffffff)
                    s = SAVE + ('hle_%s();return;' % im if im else 'rt_call(%s);return;' % rd(x, p))
            elif m == 'call':
                p = x.operands[0]
                push = 'esp-=4;M32(esp)=0x%xu;' % nx
                if p.type == X86_OP_IMM:
                    t = p.imm & 0xffffffff
                    th = img.thunk(t)
                    fi = 'SAVEF();' if t in flagin else ''
                    fo = 'LOADF();' if t in flagret else ''
                    if th:
                        s = push + SAVE + 'hle_%s();' % th + LOAD
                    elif t in funcs:
                        s = push + fi + SAVE + 'f_%x();' % t + LOAD + fo
                    else:
                        s = 'rt_bad(0x%xu);' % t
                else:
                    im = None
                    if p.type == X86_OP_MEM and not p.mem.base and not p.mem.index:
                        im = img.imports.get(p.mem.disp & 0xffffffff)
                    if p.size != 4:
                        raise Unsupported('far call')
                    s = '{u32 t=%s;' % rd(x, p) + push + SAVE + ('hle_%s();' % im if im else 'rt_call(t);') + LOAD + '}'
            elif m == 'jecxz':
                s = 'if(!ecx)' + goto(x.operands[0].imm & 0xffffffff)
            elif m in ('loop', 'loope', 'loopne'):
                c = {'loop': '', 'loope': '&&zf', 'loopne': '&&!zf'}[m]
                s = 'ecx--;if(ecx%s)' % c + goto(x.operands[0].imm & 0xffffffff)
            elif cond_of(m) in COND and m[0] == 'j':
                s = 'if(%s)' % COND[cond_of(m)][1] + goto(x.operands[0].imm & 0xffffffff)
            elif m in ('retf', 'iretd', 'hlt', 'int3', 'int1', 'into', 'jcxz'):
                prev_end = None if m != 'jcxz' else nx
                raise Unsupported(m)
            else:
                s = emit(x, live)
        except (Unsupported, KeyError) as e:
            unsup[str(e)] += 1
            s = '{SAVE();rt_bad(0x%xu);LOAD();}' % a
            if prev_end is None:
                s += 'return;'
        if a in HOOKS:
            s = 'SAVE();' + ''.join(h + '();' for h in HOOKS[a].split()) + (LOAD if a in CHANGES else '') + s
        o.append(lab + s)
    if prev_end is not None:
        o.append(goto(prev_end))
    # make sure all fallthrough gotos have labels
    body = '\n'.join(o)
    need = set(re.findall(r'goto L_([0-9a-f]+);', body))
    have = set(re.findall(r'(?m)^L_([0-9a-f]+):', body))
    if need - have:
        idx = {('%x' % a): None for a in f.ins}
        for miss in need - have:
            assert miss in idx, (hex(f.entry), miss)
            f.leaders.add(int(miss, 16))
        return gen(img, funcs, f, flagret, flagin, collections.Counter())
    return body + '\n}\n'


if __name__ == '__main__':
    main()
