"""Finds the places in a program that hold addresses, for programs without a relocation table."""
from capstone import CS_ARCH_X86, CS_GRP_CALL, CS_GRP_JUMP, CS_MODE_32, Cs
from capstone.x86 import X86_OP_IMM, X86_OP_MEM

STOP = {'jmp', 'ret', 'retf', 'int3', 'hlt', 'iretd'}
ALIGN = {0x90, 0xcc, 0xc3}


def find(im, base, text, data, seeds):
    """im: mapped image, text: (start, end) of the code, data: [(start, end)] of initialised data,
    seeds: known entry points. Returns the addresses of all 32-bit pointers into the image."""
    lo, hi = text
    end = base + len(im)
    md = Cs(CS_ARCH_X86, CS_MODE_32)
    md.detail = True

    def u32(a):
        return int.from_bytes(im[a - base:a - base + 4], 'little')

    def code(a):
        return lo <= a < hi

    seen, relocs, tables, pointers = {}, set(), {}, set()

    def table(t, entries, back):
        """Jump table at t. back: also entries before it (block copies with a negative index)."""
        n = 0 if code(u32(t)) and t not in seen else 1       # some tables start at index 1
        while t + 4 * n + 4 <= hi and code(u32(t + 4 * n)) and (n < 2 or t + 4 * n not in tables) and t + 4 * n not in seen:
            relocs.add(t + 4 * n)
            entries.append(u32(t + 4 * n))
            n += 1
        k = 4
        while back and k <= 64 and code(u32(t - k)) and t - k not in seen and t - k not in relocs:
            relocs.add(t - k)
            entries.append(u32(t - k))
            k += 4
        tables[t] = n

    def walk(todo):
        while todo:
            a = todo.pop()
            while code(a) and a not in seen:
                x = next(md.disasm(im[a - base:a - base + 16], a, 1), None)
                if x is None:
                    break
                seen[a] = x.size
                branch = x.group(CS_GRP_JUMP) or x.group(CS_GRP_CALL)
                for o in x.operands:
                    if o.type == X86_OP_IMM and branch:
                        todo.append(o.imm & 0xffffffff)
                        continue
                    if o.type == X86_OP_IMM and o.size == 4 and x.imm_size == 4:
                        v, off = o.imm & 0xffffffff, x.imm_offset
                    elif o.type == X86_OP_MEM and x.disp_size == 4:
                        v, off = o.mem.disp & 0xffffffff, x.disp_offset
                    else:
                        continue
                    if not base + 0x1000 <= v < end:
                        continue
                    relocs.add(a + off)
                    if code(v) and o.type == X86_OP_IMM:
                        pointers.add(v)
                    elif code(v) and x.mnemonic.endswith('jmp') and o.mem.index and v not in tables:
                        table(v, todo, True)
                if x.mnemonic in STOP:
                    break
                a += x.size

    walk(list(seeds))
    for s, e in data:                                        # function tables, exception tables
        for a in range(s, e - 3, 4):
            if code(u32(a)):
                pointers.add(u32(a))
    inside, ends = set(), set()

    def starts(v):
        return v in seen or v in ends or im[v - base - 1] in ALIGN or v % 16 == 0 or im[v - base:v - base + 3] == b'\x55\x8b\xec'

    for _ in range(99):
        ends = {a + n for a, n in seen.items()}
        new = [v for v in sorted(pointers) if v not in seen and starts(v)]
        if not new:
            break
        walk(new)
        inside = {a + i for a, n in seen.items() for i in range(1, n)}
        pointers -= inside
    for s, e in data:
        for a in range(s, e - 3, 4):
            v = u32(a)
            if code(v) and starts(v) and v not in inside:
                relocs.add(a)
            elif base + 0x1000 <= v < end and not code(v):
                relocs.add(a)
    return relocs
