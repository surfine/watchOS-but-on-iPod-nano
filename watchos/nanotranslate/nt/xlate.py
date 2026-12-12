"""NanoTranslate AOT core: armv7k Thumb-2 functions -> ARMv6KZ ARM-mode assembly.

Model (see docs/DESIGN.md):
  * Every original function keeps its address. Its first bytes become an entry
    stub (Thumb `bx pc` -> ARM `ldr pc,[pc,#-4]`), so data that holds code
    pointers (ObjC IMPs, block invokes, vtables, callbacks) stays valid.
  * Translated code lives in a new region (__NT_TEXT). Direct calls between
    translated functions are direct BLs; everything else goes through the
    original address, i.e. through the stub.
  * AAPCS16 / armv7k data layout and calling convention are untouched: the
    translation is instruction for instruction, same registers, same stack.
  * Thumb functions that only use ARMv6 Thumb-1 encodings run in place, natively.

The output is GNU assembler text for `arm-none-eabi-as -march=armv6kz -mfpu=vfpv2`,
which rejects any ARMv7/VFPv3 instruction: the assembler is the first oracle.
"""
import os
import re
import struct
from capstone import Cs, CS_ARCH_ARM, CS_MODE_THUMB, CS_MODE_ARM
from capstone import arm as A

R = {getattr(A, f"ARM_REG_R{i}"): i for i in range(13)}
R.update({A.ARM_REG_SP: 13, A.ARM_REG_LR: 14, A.ARM_REG_PC: 15})
FLAGS = 16  # pseudo register for NZCV(+Q,GE)
ALL = set(range(17))
CALLER_SAVED = {0, 1, 2, 3, 12, 14, FLAGS}
RET_LIVE = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 13}
TAIL_LIVE = RET_LIVE | {14}
NAMES = [f"r{i}" for i in range(13)] + ["sp", "lr", "pc"]
SLIDE_SYM = "NT_SLIDE"   # absolute symbol (=0) that marks slide-relative literals
INV = {"eq": "ne", "ne": "eq", "hs": "lo", "lo": "hs", "cs": "cc", "cc": "cs", "mi": "pl", "pl": "mi",
       "vs": "vc", "vc": "vs", "hi": "ls", "ls": "hi", "ge": "lt", "lt": "ge", "gt": "le", "le": "gt"}
CC_NAMES = {A.ARM_CC_EQ: "eq", A.ARM_CC_NE: "ne", A.ARM_CC_HS: "hs", A.ARM_CC_LO: "lo", A.ARM_CC_MI: "mi",
            A.ARM_CC_PL: "pl", A.ARM_CC_VS: "vs", A.ARM_CC_VC: "vc", A.ARM_CC_HI: "hi", A.ARM_CC_LS: "ls",
            A.ARM_CC_GE: "ge", A.ARM_CC_LT: "lt", A.ARM_CC_GT: "gt", A.ARM_CC_LE: "le"}
CONDS = set(INV) | {"al"}


class Unsupported(Exception):
    pass


# NEON f32 lanes lowered to VFPv2 run with FPSCR.FZ=DN=1, RMode=RN (NEON's "standard
# FPSCR"). False = plain VFP ops under the caller's FPSCR; only for the E-12 measurement.
NEON_FP_FPSCR = True


def a32_imm_ok(v):
    v &= 0xFFFFFFFF
    return any((((v << r) | (v >> (32 - r))) & 0xFFFFFFFF) <= 0xFF for r in range(0, 32, 2))


def a32_imm_encodable(op, v):
    """Can GAS encode `op ..., #v` in ARM mode (including its own op-swapping aliases)?"""
    base = op[:-1] if op.endswith("s") and op not in ("cmps",) and len(op) == 4 and op[:3] in (
        "mov", "mvn", "and", "bic", "add", "sub", "adc", "sbc", "rsb", "orr", "eor") else op
    if a32_imm_ok(v):
        return True
    if base in ("mov", "mvn", "and", "bic", "adc", "sbc"):
        return a32_imm_ok(~v)
    if base in ("add", "sub", "cmp", "cmn"):
        return a32_imm_ok(-v)
    return False


def split_imm(v):
    """Split a 32-bit constant into <=4 ARM rotated-imm8 chunks (for add/sub/orr/bic)."""
    v &= 0xFFFFFFFF
    out, i = [], 0
    while v:
        while i < 32 and not (v >> i) & 3:
            i += 2
        chunk = v & (0xFF << i) & 0xFFFFFFFF
        out.append(chunk)
        v &= ~chunk & 0xFFFFFFFF
    return out


def strip_cond(mn):
    """'addeq' -> ('add', 'eq'). Only strips a trailing condition that capstone put
    there for an IT-block instruction (the caller passes the known cond)."""
    return mn


IT16_FLAG_OPS = {"lsls", "lsrs", "asrs", "rors", "adds", "subs", "adcs", "sbcs", "movs", "mvns", "ands",
                 "eors", "orrs", "bics", "muls", "rsbs", "negs"}


class Insn:
    __slots__ = ("cs", "addr", "size", "mn", "base", "cond", "ops", "op_str", "use", "defs", "in_it",
                 "uflags", "raw", "arm")

    def __init__(self, cs, in_it, it_cond, arm=False):
        self.arm = arm
        self.cs = cs
        self.addr = cs.address
        self.size = cs.size
        self.raw = bytes(cs.bytes)
        mn = cs.mnemonic
        for q in (".w", ".n"):
            if mn.endswith(q):
                mn = mn[:-2]
            mn = mn.replace(q + ".", ".")
        self.mn = mn
        self.in_it = in_it
        if arm:
            self.cond = CC_NAMES.get(cs.cc, "al")
        elif in_it:
            self.cond = it_cond
        elif cs.id == A.ARM_INS_B and cs.cc in CC_NAMES:
            self.cond = CC_NAMES[cs.cc]
        else:
            self.cond = "al"
        # base mnemonic without the IT condition (capstone appends it)
        head, dot, tail = mn.partition(".")
        if self.cond != "al" and head.endswith(self.cond):
            head = head[: -len(self.cond)]
        # A 16-bit Thumb data-processing instruction sets the flags only outside an IT
        # block (ARM ARM A6.3). Capstone decodes one instruction at a time here, so it
        # cannot know and still prints e.g. "lsls"; inside IT it is a plain "lsl".
        it_noflags = in_it and cs.size == 2 and head in IT16_FLAG_OPS
        if it_noflags:
            head = head[:-1]
        self.base = head + dot + tail
        self.op_str = cs.op_str
        self.ops = cs.operands
        self.uflags = cs.update_flags and not it_noflags
        rr, ww = cs.regs_access()
        self.use = {R[r] for r in rr if r in R}
        self.defs = {R[r] for r in ww if r in R}
        if A.ARM_REG_CPSR in rr or A.ARM_REG_APSR in rr or self.cond != "al":
            self.use.add(FLAGS)
        if it_noflags:
            pass
        elif A.ARM_REG_CPSR in ww or A.ARM_REG_APSR in ww or (self.uflags and self.base.split(".")[0] not in ("vmrs",)):
            self.defs.add(FLAGS)
        if self.base.startswith("vmrs") and "apsr" in self.op_str.lower():
            self.defs.add(FLAGS)
        self.use.discard(15)

    @property
    def op(self):
        return self.base.split(".")[0]

    def __repr__(self):
        return f"{self.addr:#x}: {self.cs.mnemonic} {self.op_str}"


def _uncond(ins):
    op = ins.op
    if ins.cond != "al":
        return False
    if op in ("b", "bx", "tbb", "tbh", "udf", "trap"):
        return True
    if op in ("bl", "blx"):
        return False
    if 15 in ins.defs or (op in ("pop", "ldm", "ldmia", "ldmdb") and "pc" in ins.op_str):
        return True
    return False


def _infer_table_len(ins, prev):
    """Entries of a tbb/tbh that has no data-in-code record, from what bounds the index
    just before it: `and(s) rI, rX, #2^k-1` -> 2^k, or `cmp rI, #N` + `bhi/bhs` -> N+1."""
    m = [x for x in ins.ops if x.type == A.ARM_OP_MEM][0]
    idx = R.get(m.mem.index)
    guarded = False
    for p in reversed(prev[-16:]):
        if p.op in ("bhi", "bhs", "bcs") or (p.op == "b" and p.cond in ("hi", "hs", "cs")):
            guarded = True
            continue
        if idx in p.defs or (p.op in ("cmp",) and p.ops and R.get(p.ops[0].reg) == idx):
            if p.op in ("and", "ands") and p.ops[-1].type == A.ARM_OP_IMM:
                v = p.ops[-1].imm & 0xFFFFFFFF
                if v and (v + 1) & v == 0:
                    return v + 1
            if p.op == "cmp" and guarded and p.ops[-1].type == A.ARM_OP_IMM:
                return p.ops[-1].imm + 1
            return None
        if p.op in ("b", "bx", "pop") and p.cond == "al":
            return None
    return None


def _table_targets(read, ins, ranges, arm, prev=()):
    """Targets of tbb/tbh (Thumb) or `ldr pc,[pc,rX,lsl #2]` + jt32 (ARM)."""
    base = ins.addr + 4
    if ins.op in ("tbb", "tbh"):
        rng = [r for r in ranges if r[0] == base]
        if not rng:
            n = _infer_table_len(ins, list(prev))
            if not n:
                raise Unsupported(f"{ins}: table without data-in-code entry")
            size = n * (1 if ins.op == "tbb" else 2)
            rng = [(base, base + size, 2 if ins.op == "tbb" else 3)]
            ranges.append(rng[0])
        s, e, k = rng[0]
        tb = read(s, e - s)
        ents = list(tb) if ins.op == "tbb" else list(struct.unpack(f"<{len(tb) // 2}H", tb))
        return [base + 2 * x for x in ents]
    return None


def is_arm_jt_jump(ins):
    """ARM `add pc, rA, rB` (LLVM BR_JTadd): rB = table address, rA = table[i]."""
    return (ins.arm and ins.op == "add" and ins.cond == "al" and len(ins.ops) == 3
            and all(x.type == A.ARM_OP_REG for x in ins.ops) and ins.ops[0].reg == A.ARM_REG_PC
            and A.ARM_REG_PC not in (ins.ops[1].reg, ins.ops[2].reg) and ins.ops[2].shift.type == 0)


def arm_jt_table(read, ins, ranges):
    """(table start, [targets]) of an ARM jt32 jump: 32-bit offsets from the table start,
    which LLVM puts right after the `add pc` and marks as data-in-code kind 4."""
    base = ins.addr + 4
    rng = [r for r in ranges if r[0] == base and r[2] == 4]
    if not rng:
        return None
    s, e, _ = rng[0]
    ents = struct.unpack(f"<{(e - s) // 4}I", read(s, e - s))
    return base, [(base + x) & 0xFFFFFFFF for x in ents]


def decode_function(read, start, end, dic, arm=False, entries=(), start_is_entry=True):
    """Recursive-descent decode of [start,end) as Thumb (or ARM): follows fallthrough
    and static branch targets, so literal pools and data islands in the middle of a
    function are never decoded. Returns (sorted insns, data ranges)."""
    md = Cs(CS_ARCH_ARM, CS_MODE_ARM if arm else CS_MODE_THUMB)
    md.detail = True
    code = read(start, end - start)
    ranges = [(s, e, k) for s, e, k in dic if s < end and e > start]
    in_data = lambda a: any(s <= a < e for s, e, k in ranges)
    got = {}
    # A function-starts entry can be a constant table that hand-written assembly put
    # in front of its code (libsystem_m): then only the referenced entries are code.
    work = ([(start, [])] if start_is_entry or not entries else []) + [(e, []) for e in entries]
    while work:
        pc, itc = work.pop()
        while start <= pc < end and pc not in got and not in_data(pc):
            o = pc - start
            try:
                cs = next(md.disasm(code[o:o + 4], pc, count=1))
            except StopIteration:
                raise Unsupported(f"undecodable halfword at {pc:#x}")
            if arm:
                ins = Insn(cs, False, None, arm=True)
            elif itc:
                ins = Insn(cs, True, itc[0])
                itc = itc[1:]
            else:
                ins = Insn(cs, False, None)
                if cs.size == 2 and ins.op.startswith("it") and set(ins.op[2:]) <= {"t", "e"}:
                    first = cs.op_str.strip()
                    itc = [first] + [first if ch == "t" else INV[first] for ch in ins.op[2:]]
            got[pc] = ins
            op = ins.op
            ts = []
            if op in ("b", "cbz", "cbnz"):
                ts = [ins.ops[-1].imm]
            elif op in ("tbb", "tbh"):
                ts = _table_targets(read, ins, ranges, arm, [got[a] for a in sorted(got) if a < pc])
            elif arm and is_arm_jt_jump(ins):
                jt = arm_jt_table(read, ins, ranges)
                ts = jt[1] if jt else []
            for t in ts:
                if start <= t < end:
                    work.append((t, []))
            if _uncond(ins):
                break
            pc += cs.size
    return [got[a] for a in sorted(got)], ranges


class FunctionXlator:
    def __init__(self, read, start, end, dic, image, known_xlated, label_of, natives=(), arm=False, entries=(),
                 redirect=None, start_is_entry=True):
        self.read, self.start, self.end, self.image = read, start, end, image
        self.redirect = redirect or {}  # linker branch island -> its final target (bit 0 = Thumb)
        self.arm = arm
        self.insns, self.dic = decode_function(read, start, end, dic, arm, entries, start_is_entry)
        self.by_addr = {i.addr: i for i in self.insns}
        self.jt = {}   # ARM jt32 jump address -> (table start, targets)
        for i in self.insns:
            if arm and is_arm_jt_jump(i):
                t = arm_jt_table(read, i, self.dic)
                if t:
                    self.jt[i.addr] = t
        self.jt_base = {v[0]: k for k, v in self.jt.items()}   # table start -> jump address
        self.known = known_xlated  # set of original function starts that will be translated
        self.label_of = label_of
        self.out = []
        self.lit_since = 0
        self.notes = []
        self.drename = {}
        self.dbank = set()
        self.dused = set()
        self.uid = 0

    # ---------- analysis ----------
    def targets(self, i):
        """Static control-flow targets inside this function + kind."""
        op = i.op
        if op in ("b", "cbz", "cbnz") or (op.startswith("b") and op[1:] in CONDS):
            t = i.ops[-1].imm
            return [t]
        if op in ("tbb", "tbh"):
            return self.jump_table(i)
        if i.addr in self.jt:
            return list(self.jt[i.addr][1])
        return []

    def jump_table(self, i):
        base = i.addr + 4
        rng = [r for r in self.dic if r[0] == base]
        if not rng:
            raise Unsupported(f"{i}: table without data-in-code entry")
        s, e, k = rng[0]
        tb = self.read(s, e - s)
        if i.op == "tbb":
            ents = list(tb)
        else:
            ents = list(struct.unpack(f"<{len(tb) // 2}H", tb))
        return [base + 2 * x for x in ents]

    def is_uncond_transfer(self, i):
        op = i.op
        if i.cond != "al":
            return False
        if op == "b" or op in ("tbb", "tbh") or op == "bx":
            return True
        if 15 in i.defs or (op in ("pop", "ldm", "ldmia") and "pc" in i.op_str):
            return op not in ("bl", "blx")
        if op in ("udf", "trap"):
            return True
        return False

    def is_call(self, i):
        return i.op in ("bl", "blx")

    def liveness(self):
        n = len(self.insns)
        idx = {ins.addr: k for k, ins in enumerate(self.insns)}
        succ = [[] for _ in range(n)]
        exit_live = [set() for _ in range(n)]
        for k, ins in enumerate(self.insns):
            ts = self.targets(ins)
            local = [t for t in ts if t in idx]
            external = [t for t in ts if t not in idx]
            for t in local:
                succ[k].append(idx[t])
            if external:
                exit_live[k] |= TAIL_LIVE
            op = ins.op
            is_local_br = op in ("b", "cbz", "cbnz", "tbb", "tbh") or ins.addr in self.jt
            if not is_local_br and not self.is_call(ins) and (15 in ins.defs or op == "bx"):
                exit_live[k] |= TAIL_LIVE  # return or indirect jump: callee-saved + results live
            if not self.is_uncond_transfer(ins):
                nx = ins.addr + ins.size
                if nx in idx:
                    succ[k].append(idx[nx])
                else:
                    exit_live[k] |= ALL
        use, kill = [], []
        for ins in self.insns:
            u, d = set(ins.use), set(ins.defs)
            if self.is_call(ins):
                u |= {0, 1, 2, 3, 13}
                d |= CALLER_SAVED
            if ins.op in ("bx", "blx") and ins.ops and ins.ops[0].type == A.ARM_OP_REG:
                u.add(R[ins.ops[0].reg])
            if ins.cond != "al":
                d = set()  # may-def only
            use.append(u)
            kill.append(d)
        live_in = [set() for _ in range(n)]
        live_out = [set() for _ in range(n)]
        changed = True
        while changed:
            changed = False
            for k in range(n - 1, -1, -1):
                lo = set(exit_live[k])
                for s in succ[k]:
                    lo |= live_in[s]
                li = use[k] | (lo - kill[k])
                if lo != live_out[k] or li != live_in[k]:
                    live_out[k], live_in[k] = lo, li
                    changed = True
        self.live_out = live_out
        self.live_in = live_in
        self.idx = idx
        self.succ = succ

    def check_jt_bases(self):
        """An ARM jt32 base register will hold the *translated* table address. Allow
        that only if every explicit read it reaches is the table load or the jump of
        the same table. A function exit or a call that it reaches with the value
        unchanged is not a read: the register is a compiler temporary (LLVM only emits
        data-in-code kind 4 for its own BR_JT), so it is not a result or an argument."""
        for k, ins in enumerate(self.insns):
            if not (ins.arm and ins.op == "add" and len(ins.ops) == 3 and ins.ops[1].type == A.ARM_OP_REG
                    and ins.ops[1].reg == A.ARM_REG_PC and ins.ops[2].type == A.ARM_OP_IMM):
                continue
            tb = (ins.addr + 8 + ins.ops[2].imm) & 0xFFFFFFFF
            if tb not in self.jt_base:
                continue
            rt = R[ins.ops[0].reg]
            jumps = {a for a, (b, _) in self.jt.items() if b == tb}
            ok_dst = {R[self.by_addr[a].ops[1].reg] for a in jumps}
            seen, work = set(), list(self.succ[k])
            while work:
                j = work.pop()
                if j in seen:
                    continue
                seen.add(j)
                x = self.insns[j]
                u = set(x.use)
                if x.op in ("bx", "blx") and x.ops and x.ops[0].type == A.ARM_OP_REG:
                    u.add(R[x.ops[0].reg])
                if rt in u:
                    mem = [o for o in x.ops if o.type == A.ARM_OP_MEM]
                    good = (x.addr in jumps or
                            (x.op == "ldr" and x.cond == "al" and mem and not x.cs.writeback and
                             R.get(x.ops[0].reg) in ok_dst and rt in (R.get(mem[0].mem.base), R.get(mem[0].mem.index))))
                    if not good:
                        raise Unsupported(f"{ins}: jump-table base read by {x}")
                if rt in x.defs and x.cond == "al" and x.addr not in jumps:
                    continue
                work += self.succ[j]

    def scratch(self, ins, avoid=(), count=1):
        """Registers free to clobber at `ins`; returns (regs, spill)."""
        k = self.idx[ins.addr]
        busy = self.live_out[k] | ins.use | ins.defs | set(avoid) | {13, 15}
        cand = [r for r in (12, 3, 2, 1, 0, 14) if r not in busy]
        if len(cand) >= count:
            return cand[:count], False
        return [r for r in (12, 11, 10, 9, 8) if r not in (set(avoid) | ins.use | ins.defs)][:count], True

    def vfp_rename(self):
        used = set()
        import re
        for ins in self.insns:
            for m in re.finditer(r"\b([sdq])(\d+)\b", ins.op_str):
                kind, n = m.group(1), int(m.group(2))
                if kind == "s":
                    used.add(n // 2)
                elif kind == "d":
                    used.add(n)
                else:
                    used |= {2 * n, 2 * n + 1}
            rng = re.search(r"\{\s*d(\d+)\s*-\s*d(\d+)\s*\}", ins.op_str)
            if rng:
                used |= set(range(int(rng.group(1)), int(rng.group(2)) + 1))
        self.dused = used
        high = sorted(d for d in used if d >= 16)
        if not high:
            return
        free = [d for d in range(0, 8) if d not in used]
        # most-used high registers get a real register; the rest live in the per-thread
        # D bank (TPIDRURW -> 16 x 8 bytes for d16-d31, then 3 x 8 bytes of save slots)
        uses = {d: 0 for d in high}
        for ins in self.insns:
            for m in re.finditer(r"\bd(\d+)\b", ins.op_str):
                if int(m.group(1)) in uses:
                    uses[int(m.group(1))] += 1
        ranked = sorted(high, key=lambda d: -uses[d])
        self.drename = dict(zip(ranked, free))
        self.dbank = set(ranked[len(free):])
        self.notes.append("d-rename " + ",".join(f"d{a}->d{b}" for a, b in self.drename.items()))
        if self.dbank:
            self.notes.append("d-bank " + ",".join(f"d{a}" for a in sorted(self.dbank)))

    def banked_regs(self, ins):
        if not self.dbank:
            return []
        if re.search(r"\{\s*d(\d+)\s*-\s*d(\d+)\s*\}", ins.op_str):
            lo, hi = map(int, re.search(r"\{\s*d(\d+)\s*-\s*d(\d+)\s*\}", ins.op_str).groups())
            if any(lo <= d <= hi for d in self.dbank):
                raise Unsupported(f"{ins}: register range through the D bank")
        named = {int(m.group(1)) for m in re.finditer(r"\bd(\d+)\b", ins.op_str)}
        for m in re.finditer(r"\bq(\d+)\b", ins.op_str):   # NEON Q = D pair
            named |= {2 * int(m.group(1)), 2 * int(m.group(1)) + 1}
        return sorted(named & self.dbank)

    def with_dbank(self, ins, banked):
        """Run one instruction that names d16-d31 registers kept in the per-thread bank:
        borrow D registers the instruction does not name, fill them from the bank, run
        it renamed, write them back and restore the borrowed values. The bank address
        comes from TPIDRURW (c13,c0,2), which the ARMv6 kernel gives every thread."""
        named = set()
        for m in re.finditer(r"\b([sdq])(\d+)\b", self.fix_ops(ins.op_str)):
            n = int(m.group(2))
            if m.group(1) == "q":   # q names are not renamed by fix_ops: rename each half
                named |= {self.drename.get(2 * n, 2 * n), self.drename.get(2 * n + 1, 2 * n + 1)}
            else:
                named.add(n // 2 if m.group(1) == "s" else n)
        victims = [d for d in list(range(7, -1, -1)) + list(range(15, 7, -1)) if d not in named][:len(banked)]
        (t,), spill = self.scratch(ins)
        if spill and (13 in ins.use or "sp" in ins.op_str):
            raise Unsupported(f"{ins}: D bank needs a register and the instruction uses sp")
        def bank_ops(pre):
            if spill:
                self.emit(f"push {{{NAMES[t]}}}")
            self.emit(f"mrc p15, 0, {NAMES[t]}, c13, c0, 2")
            for i, (b, v) in enumerate(zip(banked, victims)):
                if pre:
                    self.emit(f"vstr d{v}, [{NAMES[t]}, #{128 + 8 * i}]")
                    self.emit(f"vldr d{v}, [{NAMES[t]}, #{8 * (b - 16)}]")
                else:
                    self.emit(f"vstr d{v}, [{NAMES[t]}, #{8 * (b - 16)}]")
                    self.emit(f"vldr d{v}, [{NAMES[t]}, #{128 + 8 * i}]")
            if spill:
                self.emit(f"pop {{{NAMES[t]}}}")
        bank_ops(True)
        saved = dict(self.drename)
        self.drename.update(zip(banked, victims))
        try:
            self.one(ins)
        finally:
            self.drename = saved
        bank_ops(False)

    # ---------- emission helpers ----------
    def emit(self, s):
        self.out.append("\t" + s)
        self.lit_since += 4 * (1 + s.count("\n"))

    def label(self, a):
        return f"L{a:x}"

    def new_label(self):
        self.uid += 1
        return f"Lnt{self.start:x}_{self.uid}"

    def fix_ops(self, s):
        import re
        if self.drename:
            def rep(m):
                n = int(m.group(1))
                return f"d{self.drename.get(n, n)}"
            s = re.sub(r"\{\s*d(\d+)\s*-\s*d(\d+)\s*\}",
                       lambda m: "{" + ", ".join(f"d{x}" for x in range(int(m.group(1)), int(m.group(2)) + 1)) + "}", s)
            s = re.sub(r"\bd(\d+)\b", rep, s)
        return s.replace("apsr_nzcv", "APSR_nzcv")

    def with_cond(self, cond, lines, flag_safe=True):
        """Emit `lines` (list of instruction strings without condition) under cond."""
        if cond == "al":
            for l in lines:
                self.emit(l)
            return
        if len(lines) == 1 and flag_safe and "{c}" in lines[0]:
            self.emit(lines[0].replace("{c}", cond))
            return
        skip = self.new_label()
        self.emit(f"b{INV[cond]} {skip}")
        for l in lines:
            self.emit(l.replace("{c}", ""))
        self.out.append(f"{skip}:")

    def const(self, reg, value, c=""):
        self.emit(f"ldr{c} {NAMES[reg]}, ={value & 0xFFFFFFFF:#x}")

    def caddr(self, reg, value, c=""):
        """Constant that is an address inside the original image (a folded PC value, a
        branch to untranslated code). It moves with the cache slide: the literal is
        written as SLIDE_SYM+value so the linker (--emit-relocs) keeps an R_ARM_ABS32
        against SLIDE_SYM there, which becomes one slide relocation (WO-08)."""
        self.emit(f"ldr{c} {NAMES[reg]}, ={SLIDE_SYM}+{value & 0xFFFFFFFF:#x}")

    def pc(self, ins, align):
        if self.arm:
            return ins.addr + 8
        p = ins.addr + 4
        return p & ~3 if align else p

    def spill_wrap(self, regs, spill, body, ins):
        if spill:
            self.emit("push {" + ", ".join(NAMES[r] for r in sorted(regs)) + "}")
        body()
        if spill:
            self.emit("pop {" + ", ".join(NAMES[r] for r in sorted(regs)) + "}")

    # ---------- translation ----------
    def translate(self, fname):
        self.vfp_rename()
        self.liveness()
        if self.jt:
            self.check_jt_bases()
        self.out.append(f"\t.p2align 2\n\t.globl {fname}\n{fname}:")
        skip_until = None
        k = 0
        n = len(self.insns)
        while k < n:
            ins = self.insns[k]
            self.out.append(f"{self.label(ins.addr)}:\t@ {ins.cs.mnemonic} {ins.op_str}")
            try:
                banked = self.banked_regs(ins)
                if banked:
                    self.with_dbank(ins, banked)
                    k += 1
                    consumed = 1
                else:
                    consumed = self.pattern(k)
                if banked:
                    pass
                elif consumed:
                    k += consumed
                else:
                    self.one(ins)
                    k += 1
            except Unsupported:
                raise
            except Exception as e:  # translator bug or unhandled form: demote, keep going
                raise Unsupported(f"{ins}: internal {type(e).__name__}: {e}")
            last = self.insns[k - 1]
            if not self.is_uncond_transfer(last):
                nx = last.addr + last.size
                if k >= n or self.insns[k].addr != nx:
                    if nx in self.by_addr:
                        self.emit(f"b {self.label(nx)}")
                    elif nx in self.known:   # falls through into the next (translated) function
                        self.emit(f"b {self.label_of(nx)}")
                    else:
                        self.caddr(12, nx if self.arm else nx | 1)
                        self.emit("bx ip")
            if self.lit_since > 700:
                if self.is_uncond_transfer(ins) or (k < n and self.is_uncond_transfer(self.insns[k - 1])):
                    self.out.append("\t.ltorg")
                else:
                    l = self.new_label()
                    self.out.append(f"\tb {l}\n\t.ltorg\n{l}:")
                self.lit_since = 0
        self.out.append("\t.ltorg")
        return "\n".join(self.out)

    def pattern(self, k):
        """Multi-instruction idioms. Returns number of insns consumed, or 0."""
        ins = self.insns[k]
        # movw rX,#lo ; movt rX,#hi ; add rX, pc   (PIC address of data)
        if ins.op == "movw" and ins.cond == "al" and k + 1 < len(self.insns):
            j = self.insns[k + 1]
            rx = R[ins.ops[0].reg]
            if j.op == "movt" and j.cond == "al" and R[j.ops[0].reg] == rx:
                v = (ins.ops[1].imm & 0xFFFF) | ((j.ops[1].imm & 0xFFFF) << 16)
                if k + 2 < len(self.insns):
                    a = self.insns[k + 2]
                    if a.op == "add" and a.cond == "al" and a.size == 2 and len(a.ops) == 2 and \
                            R.get(a.ops[0].reg) == rx and a.ops[1].reg == A.ARM_REG_PC:
                        self.out.append(f"{self.label(j.addr)}:\n{self.label(a.addr)}:")
                        self.caddr(rx, v + a.addr + 4)
                        return 3
                self.out.append(f"{self.label(j.addr)}:")
                self.const(rx, v)
                return 2
        return 0

    def ext_target(self, t):
        """Assembler expression for a branch target outside this function."""
        if t in self.known:
            return self.label_of(t), True
        return None, False

    def one(self, ins):
        op, c = ins.op, ins.cond
        cs = "" if c == "al" else c
        o = ins.op_str
        # ---- IT disappears
        if ins.size == 2 and op.startswith("it") and set(op[2:]) <= {"t", "e"} and not ins.in_it:
            return
        # ---- branches
        if op == "b" or (op.startswith("b") and op[1:] in CONDS and len(op) == 3):
            t = ins.ops[-1].imm
            if self.start <= t < self.end and t in self.by_addr:
                self.emit(f"b{cs} {self.label(t)}")
                return
            tmode = None
            if t in self.redirect:  # skip the island: it is Thumb-2 code itself
                r = self.redirect[t]
                t, tmode = r & ~1, bool(r & 1)
            lab, ok = self.ext_target(t)
            if ok:
                self.emit(f"b{cs} {lab}")
            else:
                thumb = (not self.arm) if tmode is None else tmode
                self.caddr(12, t | 1 if thumb else t, cs)
                self.emit(f"bx{cs} ip")
            return
        if op in ("cbz", "cbnz"):
            r = NAMES[R[ins.ops[0].reg]]
            t = ins.ops[1].imm
            dest = self.label(t) if t in self.by_addr else None
            if dest is None:
                raise Unsupported(f"{ins}: cbz out of function")
            k = self.idx[ins.addr]
            cc = "eq" if op == "cbz" else "ne"
            if FLAGS not in self.live_out[k]:
                self.emit(f"cmp {r}, #0")
                self.emit(f"b{cc} {dest}")
            else:
                (s,), spill = self.scratch(ins)
                stay, go = self.new_label(), self.new_label()
                if spill:   # every register is live: borrow one on the stack
                    self.emit(f"push {{{NAMES[s]}}}")
                self.emit(f"mrs {NAMES[s]}, cpsr")
                self.emit(f"cmp {r}, #0")
                self.emit(f"b{cc} {go}")
                self.emit(f"msr cpsr_f, {NAMES[s]}")
                if spill:
                    self.emit(f"pop {{{NAMES[s]}}}")
                self.emit(f"b {stay}")
                self.out.append(f"{go}:")
                self.emit(f"msr cpsr_f, {NAMES[s]}")
                if spill:
                    self.emit(f"pop {{{NAMES[s]}}}")
                self.emit(f"b {dest}")
                self.out.append(f"{stay}:")
            return
        if op in ("tbb", "tbh"):
            m = [x for x in ins.ops if x.type == A.ARM_OP_MEM][0]
            if m.mem.base != A.ARM_REG_PC:
                raise Unsupported(f"{ins}: table base not pc")
            idx = NAMES[R[m.mem.index]]
            if c != "al":
                raise Unsupported(f"{ins}: conditional table branch")
            self.emit(f"add pc, pc, {idx}, lsl #2")
            self.emit("mov r0, r0")
            for t in self.jump_table(ins):
                if t not in self.by_addr:
                    raise Unsupported(f"{ins}: table target {t:#x} not an instruction")
                self.emit(f"b {self.label(t)}")
            return
        if op in ("bl", "blx") and ins.ops[0].type == A.ARM_OP_IMM:
            t = ins.ops[0].imm
            arm_target = (op == "blx") != self.arm  # the call switches instruction set
            if t in self.redirect:
                r = self.redirect[t]
                t, arm_target = r & ~1, not (r & 1)
            lab, ok = self.ext_target(t)
            if ok:
                self.emit(f"bl{cs} {lab}")
            else:
                self.caddr(12, t if arm_target else t | 1, cs)
                self.emit(f"blx{cs} ip")
            return
        if op in ("bx", "blx"):
            self.emit(f"{op}{cs} {self.fix_ops(o)}")
            return
        if op == "mov" and ins.ops[0].type == A.ARM_OP_REG and ins.ops[0].reg == A.ARM_REG_PC:
            src = NAMES[R[ins.ops[1].reg]]
            self.emit(f"orr{cs} ip, {src}, #1")
            self.emit(f"bx{cs} ip")
            return
        # ---- syscalls / traps
        if op == "svc":
            self.emit(f"svc{cs} {o}")
            return
        if op in ("udf", "trap"):
            self.emit(".word 0xe7ffdefe")
            return
        if op == "bkpt":
            self.emit(f"bkpt {o}")
            return
        if op == "nop":
            self.emit(f"mov{cs} r0, r0")
            return
        if op in ("dmb", "dsb", "isb"):
            # Single-core ARM1176, user mode: ordering is program order for this core.
            # CP15 barrier ops would need an SBZ register; a uniprocessor needs none.
            self.out.append(f"\t@ {op}: uniprocessor, no-op")
            return
        if op in ("pli",):
            self.out.append("\t@ pli dropped")
            return
        if ins.addr in self.jt:   # ARM jt32: same code, table of offsets to the translated targets
            tb, ts = self.jt[ins.addr]
            self.emit(f"add pc, {self.fix_ops(o.split(',', 1)[1].strip())}")
            self.out.append(f"LJT{tb:x}:")
            for t in ts:
                if t not in self.by_addr:
                    raise Unsupported(f"{ins}: table target {t:#x} not an instruction")
                self.out.append(f"\t.word {self.label(t)} - LJT{tb:x}")
            self.lit_since += 4 * len(ts)
            return
        if 15 in ins.defs and op in ("pop", "ldm", "ldmia", "ldmdb", "ldr"):
            self.emit(f"{ins.base.replace(op, op + cs, 1) if cs else ins.base} {self.fix_ops(o)}")
            return
        # ---- PC readers
        reads_pc = any((x.type == A.ARM_OP_REG and x.reg == A.ARM_REG_PC) or
                       (x.type == A.ARM_OP_MEM and x.mem.base == A.ARM_REG_PC) for x in ins.ops)
        if reads_pc or op == "adr":
            return self.pc_reader(ins)
        # ---- ARMv7-only integer ops
        h = getattr(self, "v7_" + op, None)
        if h:
            return h(ins)
        if op in ("ldrd", "strd"):
            return self.ldrd_strd(ins)
        if op in ("ldrh", "strh", "ldrsh", "ldrsb", "ldrsbt", "ldrht") and ins.size == 4:
            return self.halfword_mem(ins)
        if op in ("ldrex", "strex", "ldrexb", "strexb", "ldrexh", "strexh", "ldrexd", "strexd"):
            return self.exclusive(ins)
        if op in ("addw", "subw"):
            return self.addw(ins)
        if op in ("orn", "orns"):
            return self.orn(ins)
        if op.startswith("v"):
            return self.vfp(ins)
        if ins.size == 4:
            for x in ins.ops:
                if x.type == A.ARM_OP_IMM and op in ("and", "ands", "orr", "orrs", "eor", "eors", "bic", "bics",
                                                    "add", "adds", "adc", "adcs", "sub", "subs", "sbc", "sbcs",
                                                    "rsb", "rsbs", "mov", "movs", "mvn", "mvns", "cmp", "cmn",
                                                    "tst", "teq"):
                    v = x.imm & 0xFFFFFFFF
                    if not a32_imm_encodable(op, v):
                        return self.imm_expand(ins, v)
        self.emit(f"{ins.base.replace(ins.op, ins.op + cs, 1) if cs else ins.base} {self.fix_ops(o)}")

    # ----- handlers -----
    def pc_reader(self, ins):
        op, cs = ins.op, ("" if ins.cond == "al" else ins.cond)
        rd = R.get(ins.ops[0].reg) if ins.ops and ins.ops[0].type == A.ARM_OP_REG else None
        if op == "adr" or (op in ("add", "addw", "sub", "subw") and len(ins.ops) == 3 and ins.ops[1].reg == A.ARM_REG_PC
                           and ins.ops[2].type == A.ARM_OP_IMM):
            imm = ins.ops[-1].imm
            if op in ("sub", "subw"):
                imm = -imm
            v = (self.pc(ins, True) + imm) & 0xFFFFFFFF
            if v in self.jt_base:   # base of an ARM jt32 table: point at the translated table
                self.emit(f"ldr{cs} {NAMES[rd]}, =LJT{v:x}")
                return
            self.caddr(rd, v, cs)
            return
        if op == "add" and len(ins.ops) == 2 and ins.ops[1].reg == A.ARM_REG_PC:  # add rX, pc
            pcv = self.pc(ins, False)
            (s,), spill = self.scratch(ins, avoid={rd})
            def body():
                self.caddr(s, pcv, cs)
                self.emit(f"add{cs} {NAMES[rd]}, {NAMES[rd]}, {NAMES[s]}")
            self.spill_wrap({s}, spill, body, ins)
            return
        if (op == "add" and len(ins.ops) == 3 and ins.ops[1].type == A.ARM_OP_REG and ins.ops[1].reg == A.ARM_REG_PC
                and ins.ops[2].type == A.ARM_OP_REG and not ins.uflags):   # add rd, pc, rm{, shift}
            pcv = self.pc(ins, False)
            rest = self.fix_ops(ins.op_str.split(",", 2)[2].strip())
            (t,), spill = self.scratch(ins, avoid={rd})
            def body():
                self.caddr(t, pcv, cs)
                self.emit(f"add{cs} {NAMES[rd]}, {NAMES[t]}, {rest}")
            self.spill_wrap({t}, spill, body, ins)
            return
        if op == "mov" and ins.ops[1].type == A.ARM_OP_REG and ins.ops[1].reg == A.ARM_REG_PC:
            self.caddr(rd, self.pc(ins, False), cs)
            return
        mem = [x for x in ins.ops if x.type == A.ARM_OP_MEM]
        if mem and mem[0].mem.base == A.ARM_REG_PC and mem[0].mem.index == 0:
            addr = self.pc(ins, True) + mem[0].mem.disp
            if op in ("ldr",):
                v = struct.unpack("<I", self.read(addr, 4))[0]
                self.const(rd, v, cs)
                return
            if op in ("ldrb", "ldrh", "ldrsb", "ldrsh"):
                n = 1 if op.endswith("b") else 2
                v = int.from_bytes(self.read(addr, n), "little", signed=op.startswith("ldrs"))
                self.const(rd, v, cs)
                return
            if op == "ldrd":
                lo, hi = struct.unpack("<II", self.read(addr, 8))
                self.const(rd, lo, cs)
                self.const(R[ins.ops[1].reg], hi, cs)
                return
            if op == "vldr":
                reg = self.fix_ops(ins.op_str.split(",")[0].strip())
                if reg.startswith("s"):
                    v = struct.unpack("<I", self.read(addr, 4))[0]
                    self.emit(f"vldr{cs} {reg}, ={v:#x}")
                else:
                    lo, hi = struct.unpack("<II", self.read(addr, 8))
                    self.emit(f"vldr{cs} {reg}, ={(hi << 32) | lo:#x}")
                return
            if op == "pld":
                return
        if (mem and mem[0].mem.base == A.ARM_REG_PC and mem[0].mem.index and op in ("ldr", "ldrb", "ldrh", "ldrsb", "ldrsh")
                and "!" not in ins.op_str):   # ldr rd, [pc, rm{, lsl #n}]: a table right after the code
            pcv = self.pc(ins, True)
            (t,), spill = self.scratch(ins, avoid={rd})
            ops = self.fix_ops(ins.op_str).replace("[pc,", f"[{NAMES[t]},")
            def body():
                self.caddr(t, pcv, cs)
                self.emit(f"{op}{cs} {ops}")
            self.spill_wrap({t}, spill, body, ins)
            return
        raise Unsupported(f"{ins}: PC-relative form")

    def v7_movw(self, ins):
        self.const(R[ins.ops[0].reg], ins.ops[1].imm & 0xFFFF, "" if ins.cond == "al" else ins.cond)

    def v7_movt(self, ins):
        rd = NAMES[R[ins.ops[0].reg]]
        hi = (ins.ops[1].imm & 0xFFFF) << 16
        lines = [f"bic{{c}} {rd}, {rd}, #0xff000000", f"bic{{c}} {rd}, {rd}, #0x00ff0000"]
        for ch in split_imm(hi):
            lines.append(f"orr{{c}} {rd}, {rd}, #{ch:#x}")
        if ins.cond == "al":
            for l in lines:
                self.emit(l.replace("{c}", ""))
        else:
            for l in lines:
                self.emit(l.replace("{c}", ins.cond))

    def _bitfield_args(self, ins):
        regs = [R[x.reg] for x in ins.ops if x.type == A.ARM_OP_REG]
        imms = [x.imm for x in ins.ops if x.type == A.ARM_OP_IMM]
        return regs, imms

    def v7_ubfx(self, ins, signed=False):
        (rd, rn), (lsb, w) = self._bitfield_args(ins)
        sh = "asr" if signed else "lsr"
        lines = []
        if lsb + w < 32:
            lines.append(f"lsl{{c}} {NAMES[rd]}, {NAMES[rn]}, #{32 - lsb - w}")
            lines.append(f"{sh}{{c}} {NAMES[rd]}, {NAMES[rd]}, #{32 - w}")
        else:
            lines.append(f"{sh}{{c}} {NAMES[rd]}, {NAMES[rn]}, #{lsb}" if lsb else f"mov{{c}} {NAMES[rd]}, {NAMES[rn]}")
        for l in lines:
            self.emit(l.replace("{c}", "" if ins.cond == "al" else ins.cond))

    def v7_sbfx(self, ins):
        self.v7_ubfx(ins, signed=True)

    def v7_bfc(self, ins):
        (rd,), (lsb, w) = self._bitfield_args(ins)
        mask = ((1 << w) - 1) << lsb
        for ch in split_imm(mask):
            self.emit(f"bic{'' if ins.cond == 'al' else ins.cond} {NAMES[rd]}, {NAMES[rd]}, #{ch:#x}")

    def v7_bfi(self, ins):
        (rd, rn), (lsb, w) = self._bitfield_args(ins)
        mask = ((1 << w) - 1) << lsb
        (s,), spill = self.scratch(ins, avoid={rd, rn})
        c = "" if ins.cond == "al" else ins.cond
        def body():   # shift rn out first: rd may be rn
            self.emit(f"lsl{c} {NAMES[s]}, {NAMES[rn]}, #{32 - w}")
            for ch in split_imm(mask):
                self.emit(f"bic{c} {NAMES[rd]}, {NAMES[rd]}, #{ch:#x}")
            self.emit(f"orr{c} {NAMES[rd]}, {NAMES[rd]}, {NAMES[s]}, lsr #{32 - w - lsb}" if 32 - w - lsb else
                      f"orr{c} {NAMES[rd]}, {NAMES[rd]}, {NAMES[s]}")
        self.spill_wrap({s}, spill, body, ins)

    def v7_mls(self, ins):
        rd, rn, rm, ra = (R[x.reg] for x in ins.ops)
        c = "" if ins.cond == "al" else ins.cond
        if rd != ra:
            self.emit(f"mul{c} {NAMES[rd]}, {NAMES[rn]}, {NAMES[rm]}")
            self.emit(f"sub{c} {NAMES[rd]}, {NAMES[ra]}, {NAMES[rd]}")
            return
        (s,), spill = self.scratch(ins, avoid={rd, rn, rm, ra})
        def body():
            self.emit(f"mul{c} {NAMES[s]}, {NAMES[rn]}, {NAMES[rm]}")
            self.emit(f"sub{c} {NAMES[rd]}, {NAMES[ra]}, {NAMES[s]}")
        self.spill_wrap({s}, spill, body, ins)

    def v7_rbit(self, ins):
        self._helper(ins, "__nt_rbit", 1)

    def v7_udiv(self, ins):
        self._helper(ins, "__nt_udiv", 2)

    def v7_sdiv(self, ins):
        self._helper(ins, "__nt_sdiv", 2)

    def _helper(self, ins, name, nargs):
        """rd = helper(rn[, rm]); every other register and the flags preserved."""
        regs = [R[x.reg] for x in ins.ops]
        rd, args = regs[0], regs[1:1 + nargs]
        if 13 in regs or 15 in regs:
            raise Unsupported(f"{ins}: helper with sp/pc")
        c = ins.cond
        body = []
        # save r0-r3, ip, lr; the helper preserves flags itself (__nt_* below)
        body.append("push {r0, r1, r2, r3, ip, lr}")
        # load args from the saved frame so overlapping registers are read pre-clobber
        slot = {0: 0, 1: 4, 2: 8, 3: 12, 12: 16, 14: 20}
        for k, r in enumerate(args):
            if r in slot:
                body.append(f"ldr r{k}, [sp, #{slot[r]}]")
            else:
                body.append(f"mov r{k}, {NAMES[r]}")
        body.append(f"bl {name}")
        if rd in slot:
            body.append(f"str r0, [sp, #{slot[rd]}]")
            body.append("pop {r0, r1, r2, r3, ip, lr}")
        else:
            body.append(f"mov {NAMES[rd]}, r0")
            body.append("pop {r0, r1, r2, r3, ip, lr}")
        self.with_cond(c, body, flag_safe=False)

    def ldrd_strd(self, ins):
        regs = [x for x in ins.ops if x.type == A.ARM_OP_REG]
        mem = [x for x in ins.ops if x.type == A.ARM_OP_MEM][0]
        r1, r2 = R[regs[0].reg], R[regs[1].reg]
        base = R[mem.mem.base]
        d = mem.mem.disp
        wb = ins.cs.writeback
        post = len([x for x in ins.ops if x.type == A.ARM_OP_IMM]) > 0 or "]," in ins.op_str
        c = "" if ins.cond == "al" else ins.cond
        ok_pair = r1 % 2 == 0 and r2 == r1 + 1 and r1 != 14 and abs(d) <= 255
        if ok_pair:
            self.emit(f"{ins.op}{c} {self.fix_ops(ins.op_str)}")
            return
        ld = ins.op == "ldrd"
        o1 = "ldr" if ld else "str"
        if post:
            imm = [x.imm for x in ins.ops if x.type == A.ARM_OP_IMM]
            imm = imm[0] if imm else 0
            if ld and base in (r1, r2):
                raise Unsupported(f"{ins}: post-index ldrd into base")
            self.emit(f"{o1}{c} {NAMES[r2]}, [{NAMES[base]}, #4]")
            self.emit(f"{o1}{c} {NAMES[r1]}, [{NAMES[base]}], #{imm}")
            return
        if wb:  # pre-index with writeback
            if ld and base in (r1, r2):
                raise Unsupported(f"{ins}: pre-index ldrd into base")
            self.emit(f"{o1}{c} {NAMES[r1]}, [{NAMES[base]}, #{d}]!")
            self.emit(f"{o1}{c} {NAMES[r2]}, [{NAMES[base]}, #4]")
            return
        if ld and r1 == base:
            self.emit(f"ldr{c} {NAMES[r2]}, [{NAMES[base]}, #{d + 4}]")
            self.emit(f"ldr{c} {NAMES[r1]}, [{NAMES[base]}, #{d}]")
        else:
            self.emit(f"{o1}{c} {NAMES[r1]}, [{NAMES[base]}, #{d}]")
            self.emit(f"{o1}{c} {NAMES[r2]}, [{NAMES[base]}, #{d + 4}]")

    def halfword_mem(self, ins):
        mem = [x for x in ins.ops if x.type == A.ARM_OP_MEM][0]
        c = "" if ins.cond == "al" else ins.cond
        shifted = mem.shift.value if hasattr(mem, "shift") else 0
        if abs(mem.mem.disp) <= 255 and not (mem.mem.index and (shifted or mem.shift.type)):
            self.emit(f"{ins.op}{c} {self.fix_ops(ins.op_str)}")
            return
        rt = R[ins.ops[0].reg]
        base = R[mem.mem.base]
        if ins.cs.writeback:
            raise Unsupported(f"{ins}: halfword writeback with wide offset")
        loads = ins.op.startswith("ldr")
        if loads and rt != base and rt != 13:
            s, spill = rt, False
        else:
            (s,), spill = self.scratch(ins, avoid={rt, base})
        def body():
            if mem.mem.index:
                sh = mem.shift.value
                self.emit(f"add{c} {NAMES[s]}, {NAMES[base]}, {NAMES[R[mem.mem.index]]}, lsl #{sh}")
            else:
                d = mem.mem.disp + (4 if spill and base == 13 else 0)
                op = "add" if d >= 0 else "sub"
                chunks = split_imm(abs(d))
                self.emit(f"{op}{c} {NAMES[s]}, {NAMES[base]}, #{chunks[0]:#x}")
                for ch in chunks[1:]:
                    self.emit(f"{op}{c} {NAMES[s]}, {NAMES[s]}, #{ch:#x}")
            self.emit(f"{ins.op}{c} {NAMES[rt]}, [{NAMES[s]}]")
        self.spill_wrap({s}, spill, body, ins)

    def exclusive(self, ins):
        c = "" if ins.cond == "al" else ins.cond
        mem = [x for x in ins.ops if x.type == A.ARM_OP_MEM][0]
        regs = [R[x.reg] for x in ins.ops if x.type == A.ARM_OP_REG]
        if ins.op in ("ldrexd", "strexd"):
            pair = regs[-2:]
            if pair[0] % 2 or pair[1] != pair[0] + 1 or pair[0] == 14:
                return self.exclusive_pair(ins, c, mem, regs)
        if mem.mem.disp:   # ARMv6 LDREX/STREX take no offset: form the address first
            base = R[mem.mem.base]
            (t,), spill = self.scratch(ins, avoid=set(regs) | {base})
            head = self.fix_ops(ins.op_str.split("[")[0].rstrip().rstrip(","))
            disp = mem.mem.disp + (4 if spill and base == 13 else 0)   # push moved sp
            def body():
                self.emit(f"add{c} {NAMES[t]}, {NAMES[base]}, #{disp:#x}")
                self.emit(f"{ins.op}{c} {head}, [{NAMES[t]}]")
            self.spill_wrap({t}, spill, body, ins)
            return
        self.emit(f"{ins.op}{c} {self.fix_ops(ins.op_str)}")

    def exclusive_pair(self, ins, c, mem, regs):
        """ARMv6K LDREXD/STREXD need Rt even and Rt2 = Rt+1 (Thumb-2 takes any two).
        Go through an even pair the instruction does not name: a dead one if liveness
        finds it, else one saved on the stack around the sequence."""
        if mem.mem.disp:
            raise Unsupported(f"{ins}: exclusive pair with offset")
        base = R[mem.mem.base]
        if base in (13, 15):
            raise Unsupported(f"{ins}: exclusive pair on sp")
        named = set(regs) | {base}
        k = self.idx[ins.addr]
        busy = self.live_out[k] | ins.use | ins.defs | named
        pairs = [(p, p + 1) for p in (0, 2, 4, 6, 8, 10)]
        free = [p for p in pairs if not set(p) & busy]
        spill = not free
        if spill:
            free = [p for p in pairs if not set(p) & named]
        lo, hi = free[0]
        nb = NAMES[base]
        if spill:
            self.emit(f"push{c} {{{NAMES[lo]}, {NAMES[hi]}}}")
        if ins.op == "ldrexd":
            rt, rt2 = regs
            self.emit(f"ldrexd{c} {NAMES[lo]}, {NAMES[hi]}, [{nb}]")
            self.emit(f"mov{c} {NAMES[rt]}, {NAMES[lo]}")
            self.emit(f"mov{c} {NAMES[rt2]}, {NAMES[hi]}")
        else:
            rd, rt, rt2 = regs
            self.emit(f"mov{c} {NAMES[lo]}, {NAMES[rt]}")
            self.emit(f"mov{c} {NAMES[hi]}, {NAMES[rt2]}")
            self.emit(f"strexd{c} {NAMES[rd]}, {NAMES[lo]}, {NAMES[hi]}, [{nb}]")
        if spill:
            self.emit(f"pop{c} {{{NAMES[lo]}, {NAMES[hi]}}}")

    def addw(self, ins):
        rd, rn = R[ins.ops[0].reg], R[ins.ops[1].reg]
        imm = ins.ops[2].imm
        op = "add" if ins.op == "addw" else "sub"
        c = "" if ins.cond == "al" else ins.cond
        ch = split_imm(imm) or [0]
        self.emit(f"{op}{c} {NAMES[rd]}, {NAMES[rn]}, #{ch[0]:#x}")
        for x in ch[1:]:
            self.emit(f"{op}{c} {NAMES[rd]}, {NAMES[rd]}, #{x:#x}")

    def orn(self, ins):
        rd, rn = R[ins.ops[0].reg], R[ins.ops[1].reg]
        c = "" if ins.cond == "al" else ins.cond
        s = "s" if ins.uflags else ""
        last = ins.ops[2]
        if last.type == A.ARM_OP_IMM:
            v = ~last.imm & 0xFFFFFFFF
            if a32_imm_ok(v):
                self.emit(f"orr{s}{c} {NAMES[rd]}, {NAMES[rn]}, #{v:#x}")
                return
            if s:   # ORNS #imm sets C from the immediate expansion; not modelled
                raise Unsupported(f"{ins}: orns imm")
            (t,), spill = self.scratch(ins, avoid={rd, rn})
            def body():
                self.const(t, v, c)
                self.emit(f"orr{c} {NAMES[rd]}, {NAMES[rn]}, {NAMES[t]}")
            self.spill_wrap({t}, spill, body, ins)
            return
        rest = ins.op_str.split(",", 2)[2].strip()
        if rd != rn and rd not in {R[last.reg]}:
            self.emit(f"mvn{c} {NAMES[rd]}, {rest}")
            self.emit(f"orr{s}{c} {NAMES[rd]}, {NAMES[rn]}, {NAMES[rd]}")
            return
        (t,), spill = self.scratch(ins, avoid={rd, rn})
        def body():
            self.emit(f"mvn{c} {NAMES[t]}, {rest}")
            self.emit(f"orr{s}{c} {NAMES[rd]}, {NAMES[rn]}, {NAMES[t]}")
        self.spill_wrap({t}, spill, body, ins)

    def imm_expand(self, ins, v):
        op = ins.op
        c = "" if ins.cond == "al" else ins.cond
        regs = [R[x.reg] for x in ins.ops if x.type == A.ARM_OP_REG]
        if op in ("mov", "movs", "mvn", "mvns") and op in ("mov", "mvn"):
            self.const(regs[0], v if op == "mov" else ~v, c)
            return
        (t,), spill = self.scratch(ins, avoid=set(regs))
        def body():
            self.const(t, v, c)
            ops = ", ".join(NAMES[r] for r in regs)
            self.emit(f"{op}{c} {ops}, {NAMES[t]}")
        self.spill_wrap({t}, spill, body, ins)

    def free_d(self):
        """A D register (d0-d7, caller-saved) the function never touches."""
        for d in range(8):
            if d not in self.dused and d not in self.drename.values():
                return d
        raise Unsupported("no free caller-saved D register for a temporary")

    def vcvt_fixed(self, ins, o):
        """VFPv3 fixed-point vcvt -> VFPv2 integer convert + exact power-of-two scale."""
        c = "" if ins.cond == "al" else ins.cond
        dst, src, fb = [x.strip() for x in o.split(",")]
        fbits = int(fb.lstrip("#"), 0)
        _, to, frm = ins.base.split(".")  # vcvt.<to>.<from>
        t = self.free_d()
        if to in ("f32", "f64"):  # fixed -> float: int convert (one rounding), then * 2^-fbits (exact)
            prec = to
            tmp = f"s{2 * t}" if prec == "f32" else f"d{t}"
            scale = 2.0 ** -fbits
            bits = struct.unpack("<I", struct.pack("<f", scale))[0] if prec == "f32" else \
                struct.unpack("<Q", struct.pack("<d", scale))[0]
            if frm not in ("s32", "u32"):
                raise Unsupported(f"{ins}: 16-bit fixed-point vcvt")
            if src.startswith("d"):   # f64: the fixed-point value is the low word of Dm
                src = f"s{2 * int(src[1:])}"
            self.emit(f"vcvt{c}.{prec}.{frm} {dst}, {src}")
            self.emit(f"vldr{c} {tmp}, ={bits:#x}")
            self.emit(f"vmul{c}.{prec} {dst}, {dst}, {tmp}")
            return
        # float -> fixed: * 2^fbits (exact unless it overflows, where both saturate), then
        # round-toward-zero convert, which is what VFPv3 fixed-point vcvt does
        prec = frm
        if to not in ("s32", "u32"):
            raise Unsupported(f"{ins}: 16-bit fixed-point vcvt")
        tmp = f"s{2 * t}" if prec == "f32" else f"d{t}"
        scale = 2.0 ** fbits
        bits = struct.unpack("<I", struct.pack("<f", scale))[0] if prec == "f32" else \
            struct.unpack("<Q", struct.pack("<d", scale))[0]
        self.emit(f"vldr{c} {tmp}, ={bits:#x}")
        self.emit(f"vmul{c}.{prec} {tmp}, {src}, {tmp}")
        if prec == "f32":
            self.emit(f"vcvt{c}.{to}.{prec} {dst}, {tmp}")
            return
        # f64: result in the low word of Dd, zero- or sign-extended to 64 bits (ARM ARM VCVT)
        self.emit(f"vcvt{c}.{to}.f64 s{2 * t}, {tmp}")
        (lo, hi), spill = self.scratch(ins, count=2)
        def body():
            self.emit(f"vmov{c} {NAMES[lo]}, s{2 * t}")
            self.emit(f"asr{c} {NAMES[hi]}, {NAMES[lo]}, #31" if to == "s32" else f"mov{c} {NAMES[hi]}, #0")
            self.emit(f"vmov{c} {dst}, {NAMES[lo]}, {NAMES[hi]}")
        self.spill_wrap({lo, hi}, spill, body, ins)

    def neon_ldst1_lane(self, ins, o):
        """vld1.N {Dd[x]} (one lane), vld1.N {Dd[], ...} (all lanes) and vst1.N {Dd[x]},
        [Rn(:align)]{!| , Rm}: one integer ldr/ldrh/ldrb or str/strh/strb plus lane moves
        (ARM ARM VLD1 single element / to all lanes, VST1 single element). Writeback
        adds the element size. The access may be unaligned (SCTLR.U=1, K-3)."""
        n = int(ins.base.split(".")[1])
        regs, _, rest = o.partition("}")
        lanes = []
        for part in regs.strip("{ ").split(","):
            m = re.fullmatch(r"d(\d+)\[(\d*)\]", part.strip())
            if not m:
                raise Unsupported(f"{ins}: lane form")
            d = int(self.fix_ops(f"d{m.group(1)}")[1:])
            lanes.append((d, int(m.group(2)) if m.group(2) else None))
        alllanes = lanes[0][1] is None
        if not alllanes and len(lanes) != 1:
            raise Unsupported(f"{ins}: lane form")
        addr = rest.strip(", ")
        wb = addr.endswith("!")
        post_reg = addr.split("],")[1].strip() if "]," in addr else None
        basereg = addr.split("]")[0].strip("[").split(":")[0].strip()
        base = NAMES.index(basereg) if basereg in NAMES else {"sb": 9, "sl": 10, "fp": 11, "ip": 12}[basereg]
        if base == 13:
            raise Unsupported(f"{ins}: sp base")
        post = NAMES.index(post_reg) if post_reg in NAMES else {"sb": 9, "sl": 10, "fp": 11, "ip": 12}.get(post_reg)
        sfx = {8: "b", 16: "h", 32: ""}[n]
        load = ins.op == "vld1"
        skip = None
        if ins.cond != "al":
            skip = self.new_label()
            self.emit(f"b{INV[ins.cond]} {skip}")
        def body(t, u):
            B = NAMES[base]
            if alllanes:
                self.emit(f"ldr{sfx} {t}, [{B}]")
                if n == 16:
                    self.emit(f"orr {t}, {t}, {t}, lsl #16")
                elif n == 8:
                    self.emit(f"orr {t}, {t}, {t}, lsl #8")
                    self.emit(f"orr {t}, {t}, {t}, lsl #16")
                for d, _ in lanes:
                    self.emit(f"vmov d{d}, {t}, {t}")
                return
            d, x = lanes[0]
            sreg = f"s{2 * d + (x * n) // 32}"
            sh = (x * n) % 32
            if not load:
                self.emit(f"vmov {t}, {sreg}")
                if sh:
                    self.emit(f"lsr {t}, {t}, #{sh}")
                self.emit(f"str{sfx} {t}, [{B}]")
                return
            self.emit(f"ldr{sfx} {t}, [{B}]")
            if n == 32:
                self.emit(f"vmov {sreg}, {t}")
                return
            self.emit(f"vmov {u}, {sreg}")
            if n == 16:
                self.emit(f"pkhbt {u}, {u}, {t}, lsl #16" if sh else f"pkhtb {u}, {u}, {t}")
            else:
                self.emit(f"bic {u}, {u}, #{0xff << sh:#x}")
                self.emit(f"orr {u}, {u}, {t}, lsl #{sh}")
            self.emit(f"vmov {sreg}, {u}")
        self._ints(ins, 2, body, avoid={base} | ({post} if post is not None else set()))
        if post is not None:
            self.emit(f"add {NAMES[base]}, {NAMES[base]}, {NAMES[post]}")
        elif wb:
            self.emit(f"add {NAMES[base]}, {NAMES[base]}, #{n // 8}")
        if skip:
            self.out.append(f"{skip}:")

    def neon_ldst1(self, ins, o):
        """vld1/vst1 {dA,...}, [rN(:align)]{!| , rM} -> integer word loads/stores + vmov.
        Element size does not matter on a little-endian core. Words may be unaligned:
        the ARM1176 does that in hardware with SCTLR.U=1 (kernel ticket K-3)."""
        if "[" in o.partition("}")[0]:
            return self.neon_ldst1_lane(ins, o)
        c = "" if ins.cond == "al" else ins.cond
        skip = None
        if c:   # inside an IT block: branch around the whole sequence (it keeps the flags)
            skip = self.new_label()
            self.emit(f"b{INV[c]} {skip}")
        regs, _, rest = o.partition("}")
        dl = []
        for part in regs.strip("{ ").split(","):
            part = part.strip()
            if "-" in part:
                a, b = part.split("-")
                dl += list(range(int(a.strip()[1:]), int(b.strip()[1:]) + 1))
            elif part.startswith("d") and "[" not in part:
                dl.append(int(part[1:]))
            else:
                raise Unsupported(f"{ins}: lane form")
        addr = rest.strip(", ")
        wb = addr.endswith("!")
        post_reg = None
        if "]," in addr:
            post_reg = addr.split("],")[1].strip()
        basereg = addr.split("]")[0].strip("[").split(":")[0].strip()
        base = NAMES.index(basereg) if basereg in NAMES else {"sb": 9, "sl": 10, "fp": 11, "ip": 12}[basereg]
        avoid = {base} | ({NAMES.index(post_reg)} if post_reg in NAMES else set())
        (t1, t2), spill = self.scratch(ins, avoid=avoid, count=2)
        load = ins.op == "vld1"
        def body():
            off = 4 * len([1]) * 0 + (8 if spill and base == 13 else 0)
            for k, d in enumerate(dl):
                o2 = off + 8 * k
                if load:
                    self.emit(f"ldr {NAMES[t1]}, [{NAMES[base]}, #{o2}]")
                    self.emit(f"ldr {NAMES[t2]}, [{NAMES[base]}, #{o2 + 4}]")
                    self.emit(f"vmov {self.fix_ops(f'd{d}')}, {NAMES[t1]}, {NAMES[t2]}")
                else:
                    self.emit(f"vmov {NAMES[t1]}, {NAMES[t2]}, {self.fix_ops(f'd{d}')}")
                    self.emit(f"str {NAMES[t1]}, [{NAMES[base]}, #{o2}]")
                    self.emit(f"str {NAMES[t2]}, [{NAMES[base]}, #{o2 + 4}]")
        if base == 13 and (wb or post_reg):
            raise Unsupported(f"{ins}: sp writeback")
        self.spill_wrap({t1, t2}, spill, body, ins)
        if post_reg:
            self.emit(f"add {NAMES[base]}, {NAMES[base]}, {post_reg}")
        elif wb:
            self.emit(f"add {NAMES[base]}, {NAMES[base]}, #{8 * len(dl)}")
        if skip:
            self.out.append(f"{skip}:")

    # ---------- NEON vectors lowered lane by lane (WO-06, WO-06b) ----------
    # A Q register is the D pair (2n, 2n+1); D n is the S pair (2n, 2n+1) and is only
    # touched through its 32-bit halves, so d16-d31 work after vfp_rename / the D bank.
    def _nv(self, tok):
        """Operand -> ('d', [D numbers after renaming]) | ('x', (D, lane)) | ('r', reg)."""
        tok = tok.strip()
        m = re.fullmatch(r"([dq])(\d+)(?:\[(\d)\])?", tok)
        if not m:
            reg = {"sb": 9, "sl": 10, "fp": 11, "ip": 12}.get(tok, NAMES.index(tok) if tok in NAMES else None)
            if reg is None or reg >= 13:
                raise Unsupported(f"NEON operand {tok}")
            return "r", reg
        kind, n, lane = m.group(1), int(m.group(2)), m.group(3)
        ds = [n] if kind == "d" else [2 * n, 2 * n + 1]
        ds = [self.drename.get(d, d) for d in ds]
        if any(d >= 16 for d in ds):
            raise Unsupported(f"NEON operand {tok}: d16-d31 not renamed")
        if lane is not None:
            return "x", (ds[0], int(lane))
        return "d", ds

    def _ints(self, ins, count, body, avoid=()):
        regs, spill = self.scratch(ins, avoid=avoid, count=count)
        if len(regs) < count:
            raise Unsupported(f"{ins}: no {count} integer temporaries")
        self.spill_wrap(set(regs), spill, lambda: body(*[NAMES[r] for r in regs]), ins)

    def neon_lower(self, ins):
        """Lower NEON vector forms (WO-06, WO-06b, WO-06c); False if not one of them."""
        op, base = ins.op, ins.base
        size = base.split(".")[1] if "." in base else ""
        if op in ("vmul", "vadd", "vsub", "vmla", "vmls") and size == "f32":
            pass
        elif op in ("vadd", "vsub") and size in ("i8", "i16", "i32", "i64"):
            op = "vaddsub_int"
        elif op == "vneg" and size in ("f32", "s8", "s16", "s32"):
            pass
        elif op == "vabs" and size == "f32":
            pass
        elif op in ("vand", "vorr", "veor", "vbic", "vorn", "vmvn", "vbsl", "vbit", "vbif") and base == op:
            op = "bitwise"
        elif base in ("vcvt.f32.s32", "vcvt.f32.u32", "vcvt.s32.f32", "vcvt.u32.f32") and "#" not in ins.op_str:
            pass
        elif op == "vext" or (op == "vtrn" and size in ("16", "32")):
            pass
        elif op in ("vdup", "vmovn", "vmovl", "vshll", "vrev64"):
            pass
        elif op in ("vmull", "vmlal", "vmlsl") and size in ("u8", "s8", "u16", "s16") and "[" not in ins.op_str:
            op = "vmull"
        elif op in ("vmul", "vmla", "vmls") and size in ("i16", "i32") and "[" not in ins.op_str:
            op = "vmul_int"
        elif op in ("vshr", "vsra") and size in ("u16", "s16", "u32", "s32", "u64", "s64") and "#" in ins.op_str \
                and not (op == "vsra" and size[1:] == "64"):
            op = "vshr"
        elif op in ("vrshrn", "vshrn") and size in ("i16", "i32"):
            op = "vshrn"
        elif op == "vaddhn" and size in ("i16", "i32"):
            pass
        elif op in ("vorr", "vbic") and size in ("i16", "i32") and "#" in ins.op_str:
            op = "bitimm"
        else:
            return False
        p = [x.strip() for x in ins.op_str.split(",")]
        if p[0][:1] not in ("d", "q"):   # vadd.f32 s0, ... is scalar VFP, not NEON
            return False
        skip = None
        if ins.cond != "al":   # inside an IT block: branch around the sequence (it keeps the flags)
            skip = self.new_label()
            self.emit(f"b{INV[ins.cond]} {skip}")
        done = getattr(self, "neon_" + op)(ins, ins.base.split(".")[1] if "." in ins.base else "", p) is not False
        if skip:
            if not done:
                raise Unsupported(f"{ins}: conditional NEON")
            self.out.append(f"{skip}:")
        return done

    def neon_vdup(self, ins, size, p):
        n = int(size)
        kind, dst = self._nv(p[0])
        sk, src = self._nv(p[1])
        if kind != "d":
            return False
        if sk == "x" and n == 32:   # bit copies between S registers (VMOV.F32 is a pure move)
            s = 2 * src[0] + src[1]
            outs = [2 * d + h for d in dst for h in (0, 1)]
            for t in [x for x in outs if x != s]:
                self.emit(f"vmov.f32 s{t}, s{s}")
            return
        if sk == "r" and n == 32:
            for d in dst:
                self.emit(f"vmov d{d}, {NAMES[src]}, {NAMES[src]}")
            return
        def body(t):
            if sk == "r":
                r = NAMES[src]
                if n == 16:
                    self.emit(f"lsl {t}, {r}, #16")
                else:
                    self.emit(f"and {t}, {r}, #255")
            else:
                dm, lane = src
                per = 32 // n
                self.emit(f"vmov {t}, s{2 * dm + lane // per}")
                k = lane % per
                if n == 16:
                    self.emit(f"lsl {t}, {t}, #16" if k == 0 else f"lsr {t}, {t}, #16")
                else:
                    if k:
                        self.emit(f"lsr {t}, {t}, #{8 * k}")
                    self.emit(f"and {t}, {t}, #255")
            if n == 16:   # value in the top half (from lsl) or the bottom half (from lsr)
                lo_src = sk == "r" or src[1] % 2 == 0
                self.emit(f"orr {t}, {t}, {t}, lsr #16" if lo_src else f"orr {t}, {t}, {t}, lsl #16")
            else:
                self.emit(f"orr {t}, {t}, {t}, lsl #8")
                self.emit(f"orr {t}, {t}, {t}, lsl #16")
            for d in dst:
                self.emit(f"vmov d{d}, {t}, {t}")
        self._ints(ins, 1, body, avoid={src} if sk == "r" else ())

    def neon_vmovn(self, ins, size, p):
        n = int(size[1:])
        _, (dd,) = self._nv(p[0])
        _, src = self._nv(p[1])
        def body(a, b, c):
            for h, sd in enumerate(src):   # half h of the result comes from source D sd
                self.emit(f"vmov {a}, {b}, d{sd}")
                if n == 64:
                    pass
                elif n == 32:
                    self.emit(f"pkhbt {a}, {a}, {b}, lsl #16")
                else:   # i16: low byte of each halfword
                    for r in (a, b):
                        self.emit(f"uxtb16 {r}, {r}")
                        self.emit(f"orr {r}, {r}, {r}, lsr #8")
                    self.emit(f"pkhbt {a}, {a}, {b}, lsl #16")
                if h == 0:
                    self.emit(f"mov {c}, {a}")
            self.emit(f"vmov d{dd}, {c}, {a}")
        self._ints(ins, 3, body)

    def neon_vmovl(self, ins, size, p):
        return self._widen(ins, size[0], int(size[1:]), p, 0)

    def neon_vshll(self, ins, size, p):
        return self._widen(ins, size[0], int(size[1:]), p, int(p[2].lstrip("#"), 0))

    def _widen(self, ins, sign, n, p, imm):
        """vmovl / vshll: each element of Dm widened to 2n bits, then shifted left by imm."""
        _, dst = self._nv(p[0])
        _, (dm,) = self._nv(p[1])
        signed = sign == "s"
        sh = "asr" if signed else "lsr"
        def word(w, x, y):
            """32-bit source word w -> result words (lo, hi), using temporaries x, y."""
            if n == 32:
                if imm == 32:
                    self.emit(f"mov {x}, #0")
                    return x, w
                if imm:
                    self.emit(f"lsl {x}, {w}, #{imm}")
                    self.emit(f"{sh} {w}, {w}, #{32 - imm}")
                else:
                    self.emit(f"mov {x}, {w}")
                    self.emit(f"asr {w}, {w}, #31" if signed else f"mov {w}, #0")
                return x, w
            if n == 16:
                self.emit(f"lsl {x}, {w}, #16")
                if imm < 16:
                    self.emit(f"{sh} {x}, {x}, #{16 - imm}")
                self.emit(f"{sh} {w}, {w}, #16")
                if imm:
                    self.emit(f"lsl {w}, {w}, #{imm}")
                return x, w
            ext = "sxtb16" if signed else "uxtb16"   # n == 8: halfword lanes
            self.emit(f"{ext} {x}, {w}")             # bytes 0, 2
            self.emit(f"{ext} {y}, {w}, ror #8")     # bytes 1, 3
            self.emit(f"pkhbt {w}, {x}, {y}, lsl #16")
            self.emit(f"pkhtb {y}, {y}, {x}, asr #16")
            if imm:
                mask = ((1 << imm) - 1) << 16    # bits of lane 0 that the shift moves into lane 1
                for r in (w, y):
                    self.emit(f"lsl {r}, {r}, #{imm}")
                    self.emit(f"bic {r}, {r}, #{mask:#x}")
            return w, y
        def body(a, b, x, y):
            self.emit(f"vmov {a}, {b}, d{dm}")   # read all of Dm first: Qd may contain it
            lo, hi = word(a, x, y)
            self.emit(f"vmov d{dst[0]}, {lo}, {hi}")
            lo, hi = word(b, x, y)
            self.emit(f"vmov d{dst[1]}, {lo}, {hi}")
        self._ints(ins, 4, body)

    def neon_vneg(self, ins, size, p):
        _, dst = self._nv(p[0])
        _, src = self._nv(p[1])
        lane = {"s8": 8, "s16": 16}.get(size)
        def body(a, b, k, u):
            if lane:   # SWAR negate, no GE side effect: -x = ((~x & ~K) + (K >> (n-1))) ^ (~x & K)
                self.const(NAMES.index(k), 0x80808080 if lane == 8 else 0x80008000)
            for dd, sd in zip(dst, src):
                self.emit(f"vmov {a}, {b}, d{sd}")
                for r in (a, b):
                    if size == "f32":
                        self.emit(f"eor {r}, {r}, #0x80000000")
                    elif size == "s32":
                        self.emit(f"rsb {r}, {r}, #0")
                    else:
                        self.emit(f"mvn {r}, {r}")
                        self.emit(f"and {u}, {r}, {k}")
                        self.emit(f"bic {r}, {r}, {k}")
                        self.emit(f"add {r}, {r}, {k}, lsr #{lane - 1}")
                        self.emit(f"eor {r}, {r}, {u}")
                self.emit(f"vmov d{dd}, {a}, {b}")
        self._ints(ins, 4 if lane else 2, body if lane else (lambda a, b: body(a, b, None, None)))

    def neon_vrev64(self, ins, size, p):
        _, dst = self._nv(p[0])
        _, src = self._nv(p[1])
        def body(a, b):
            for dd, sd in zip(dst, src):
                self.emit(f"vmov {a}, {b}, d{sd}")
                for r in (a, b):
                    if size == "8":
                        self.emit(f"rev {r}, {r}")
                    elif size == "16":
                        self.emit(f"ror {r}, {r}, #16")
                self.emit(f"vmov d{dd}, {b}, {a}")
        self._ints(ins, 2, body)

    def neon_vmul(self, ins, size, p):
        return self._f32_vec(ins, "vmul", p)

    def neon_vadd(self, ins, size, p):
        return self._f32_vec(ins, "vadd", p)

    def neon_vsub(self, ins, size, p):
        return self._f32_vec(ins, "vsub", p)

    # ----- WO-06c. Semantics follow the ARM ARM pseudocode and QEMU 9.1.2
    # target/arm/tcg/translate-neon.c (trans_VEXT, trans_VTRN, gen_neon_trn_u16,
    # DO_2MISC_FP_VEC VCVT_FS/VCVT_SF) and vec_helper.c (gvec_fmla_s = mul, then add:
    # not fused), all under the standard FPSCR.
    def neon_vmla(self, ins, size, p):
        return self._f32_vec(ins, "vmla", p)

    def neon_vmls(self, ins, size, p):
        return self._f32_vec(ins, "vmls", p)

    def neon_vcvt(self, ins, size, p):
        """vcvt.f32.{s,u}32 / vcvt.{s,u}32.f32 on vectors: one VFPv2 convert per lane.
        int -> float rounds to nearest (standard FPSCR, so inside the window); float -> int
        is VCVT (not VCVTR): round toward zero, saturating, NaN -> 0, as in VFP."""
        _, dst = self._nv(p[0])
        _, src = self._nv(p[1])
        lanes = [(2 * d + h, 2 * m + h) for d, m in zip(dst, src) for h in (0, 1)]
        return self._fp_window(ins, lambda: [self.emit(f"{ins.base} s{a}, s{b}") for a, b in lanes])

    def neon_vabs(self, ins, size, p):   # vabs.f32: clear the sign bit (no FP arithmetic)
        _, dst = self._nv(p[0])
        _, src = self._nv(p[1])
        def body(a, b):
            for dd, sd in zip(dst, src):
                self.emit(f"vmov {a}, {b}, d{sd}")
                self.emit(f"bic {a}, {a}, #0x80000000")
                self.emit(f"bic {b}, {b}, #0x80000000")
                self.emit(f"vmov d{dd}, {a}, {b}")
        self._ints(ins, 2, body)

    def neon_vaddsub_int(self, ins, size, p):
        """vadd/vsub.i8/i16/i32/i64. Narrow lanes use the SWAR identities (Hacker's Delight
        2-18) so no carry crosses a lane and GE is untouched:
          a + b = ((a & ~H) + (b & ~H)) ^ ((a ^ b) & H)
          a - b = ((a | H) - (b & ~H)) ^ ((a ^ ~b) & H),  H = top bit of every lane."""
        n = int(size[1:])
        sub = ins.op == "vsub"
        _, dst = self._nv(p[0])
        _, src1 = self._nv(p[1])
        _, src2 = self._nv(p[2])
        if n == 64:
            flags_live = FLAGS in self.live_out[self.idx[ins.addr]]
            def body64(a0, a1, b0, b1, f):
                if flags_live:
                    self.emit(f"mrs {f}, cpsr")
                for dd, sn, sm in zip(dst, src1, src2):
                    self.emit(f"vmov {a0}, {a1}, d{sn}")
                    self.emit(f"vmov {b0}, {b1}, d{sm}")
                    self.emit(f"{'subs' if sub else 'adds'} {a0}, {a0}, {b0}")
                    self.emit(f"{'sbc' if sub else 'adc'} {a1}, {a1}, {b1}")
                    self.emit(f"vmov d{dd}, {a0}, {a1}")
                if flags_live:
                    self.emit(f"msr cpsr_f, {f}")
            return self._ints(ins, 5, body64)
        def body(a, b, h, t):
            if n < 32:
                self.const(NAMES.index(h), 0x80808080 if n == 8 else 0x80008000)
            for dd, sn, sm in zip(dst, src1, src2):
                for w in (0, 1):
                    self.emit(f"vmov {a}, s{2 * sn + w}")
                    self.emit(f"vmov {b}, s{2 * sm + w}")
                    if n == 32:
                        self.emit(f"{'sub' if sub else 'add'} {a}, {a}, {b}")
                    elif not sub:
                        self.emit(f"eor {t}, {a}, {b}")
                        self.emit(f"and {t}, {t}, {h}")
                        self.emit(f"bic {a}, {a}, {h}")
                        self.emit(f"bic {b}, {b}, {h}")
                        self.emit(f"add {a}, {a}, {b}")
                        self.emit(f"eor {a}, {a}, {t}")
                    else:
                        self.emit(f"mvn {t}, {b}")
                        self.emit(f"eor {t}, {t}, {a}")
                        self.emit(f"and {t}, {t}, {h}")
                        self.emit(f"orr {a}, {a}, {h}")
                        self.emit(f"bic {b}, {b}, {h}")
                        self.emit(f"sub {a}, {a}, {b}")
                        self.emit(f"eor {a}, {a}, {t}")
                    self.emit(f"vmov s{2 * dd + w}, {a}")
        self._ints(ins, 4 if n < 32 else 2, body if n < 32 else (lambda a, b: body(a, b, None, None)))

    def neon_bitwise(self, ins, size, p):
        """vand/vorr/veor/vbic/vorn/vmvn and the bit selects, d or q, word by word:
          vbsl d,n,m: m ^ ((m ^ n) & d)   vbit: d ^ ((d ^ n) & m)   vbif: n ^ ((n ^ d) & m)"""
        op = ins.op
        regs = [self._nv(x)[1] for x in p]
        def body(a, b, c):
            for k in range(len(regs[0])):
                for w in (0, 1):
                    s_ = [2 * r[k] + w for r in regs]
                    self.emit(f"vmov {a}, s{s_[1]}")
                    if op == "vmvn":
                        self.emit(f"mvn {a}, {a}")
                    else:
                        self.emit(f"vmov {b}, s{s_[2]}")
                        if op in ("vand", "vorr", "veor", "vbic"):
                            self.emit(f"{op[1:4]} {a}, {a}, {b}")
                        elif op == "vorn":
                            self.emit(f"mvn {b}, {b}")
                            self.emit(f"orr {a}, {a}, {b}")
                        else:
                            self.emit(f"vmov {c}, s{s_[0]}")
                            x, y, sel = {"vbsl": (b, a, c), "vbit": (c, a, b), "vbif": (a, c, b)}[op]
                            # result = x ^ ((x ^ y) & sel)
                            self.emit(f"eor {y}, {y}, {x}")
                            self.emit(f"and {y}, {y}, {sel}")
                            self.emit(f"eor {a}, {x}, {y}")
                    self.emit(f"vmov s{s_[0]}, {a}")
        self._ints(ins, 3, body)

    def neon_vext(self, ins, size, p):
        """vext.N Vd, Vn, Vm, #imm: bytes [imm*N/8, +len) of <Vm:Vn> (QEMU trans_VEXT).
        Vn and Vm go to a stack buffer and Vd is read back with word loads at the byte
        offset; these may be unaligned (SCTLR.U=1, kernel ticket K-3)."""
        _, dst = self._nv(p[0])
        _, n = self._nv(p[1])
        _, m = self._nv(p[2])
        off = int(p[3].lstrip("#"), 0) * (int(size) // 8 if size else 1)
        src = n + m
        def body(a, b):
            self.emit(f"sub sp, sp, #{8 * len(src)}")
            for k, d in enumerate(src):
                self.emit(f"vstr d{d}, [sp, #{8 * k}]")
            for k, d in enumerate(dst):
                self.emit(f"ldr {a}, [sp, #{off + 8 * k}]")
                self.emit(f"ldr {b}, [sp, #{off + 8 * k + 4}]")
                self.emit(f"vmov d{d}, {a}, {b}")
            self.emit(f"add sp, sp, #{8 * len(src)}")
        self._ints(ins, 2, body)   # spilled registers are pushed above the buffer

    def neon_vtrn(self, ins, size, p):
        """vtrn.32: swap Vd[2k+1] <-> Vm[2k]. vtrn.16, per word (QEMU gen_neon_trn_u16):
        d' = (d & 0xffff) | (m << 16),  m' = (m & 0xffff0000) | (d >> 16)."""
        _, dd = self._nv(p[0])
        _, mm = self._nv(p[1])
        def body(a, b):
            for x, y in zip(dd, mm):
                if size == "32":
                    self.emit(f"vmov {a}, s{2 * x + 1}")
                    self.emit(f"vmov {b}, s{2 * y}")
                    self.emit(f"vmov s{2 * y}, {a}")
                    self.emit(f"vmov s{2 * x + 1}, {b}")
                    continue
                for w in (0, 1):
                    self.emit(f"vmov {a}, s{2 * x + w}")
                    self.emit(f"vmov {b}, s{2 * y + w}")
                    self.emit(f"pkhbt {a}, {a}, {b}, lsl #16")   # d'; a's top half is lost
                    self.emit(f"vmov {b}, s{2 * x + w}")          # reload d for m'
                    self.emit(f"vmov s{2 * x + w}, {a}")
                    self.emit(f"vmov {a}, s{2 * y + w}")
                    self.emit(f"pkhtb {a}, {a}, {b}, asr #16")   # (m & 0xffff0000) | (d >> 16)
                    self.emit(f"vmov s{2 * y + w}, {a}")
        self._ints(ins, 2, body)

    def neon_vmull(self, ins, size, p):
        """vmull/vmlal/vmlsl.{u,s}{8,16} Qd, Dn, Dm (ARM ARM VMULL integer). 8-bit lanes:
        uxtb16/sxtb16 split each word into lanes (0,2) and (1,3), smulbb/smultt give the
        16-bit products (|a*b| < 2^16, exact in the low half). 16-bit lanes: smulbb/smultt
        (signed) or mul on the zero-extended halves (unsigned). Accumulate per lane
        without letting a carry cross lanes."""
        acc = {"vmull": None, "vmlal": "add", "vmlsl": "sub"}[ins.op]
        sign, n = size[0], int(size[1:])
        _, dst = self._nv(p[0])
        _, (dn,) = self._nv(p[1])
        _, (dm,) = self._nv(p[2])
        ext = "sxtb16" if sign == "s" else "uxtb16"
        def out_word(val, sreg, a, b):
            """write val (two 16-bit lanes, or one 32-bit lane) to sreg, accumulating"""
            if acc and n == 8:
                self.emit(f"vmov {a}, {sreg}")
                self.emit(f"lsr {b}, {a}, #16")
                self.emit(f"{acc} {a}, {a}, {val}")
                self.emit(f"{acc} {b}, {b}, {val}, lsr #16")
                self.emit(f"pkhbt {val}, {a}, {b}, lsl #16")
            elif acc:
                self.emit(f"vmov {a}, {sreg}")
                self.emit(f"{acc} {val}, {a}, {val}" if acc == "add" else f"sub {val}, {a}, {val}")
            self.emit(f"vmov {sreg}, {val}")
        outs = [f"s{2 * d + h}" for d in dst for h in (0, 1)]   # 4 result words
        if n == 8:
            def body(x, a, u, b, t):
                # the sources are read in full before any result word is written (Qd may hold them)
                self.emit(f"vmov {a}, {b}, d{dn}")
                self.emit(f"vmov {u}, {t}, d{dm}")
                self.emit(f"push {{{t}}}")       # high source words, needed for words 2, 3
                self.emit(f"push {{{b}}}")
                for half in (0, 1):
                    if half:
                        self.emit(f"pop {{{a}}}")
                        self.emit(f"pop {{{u}}}")
                    self.emit(f"{ext} {x}, {a}")
                    self.emit(f"{ext} {a}, {a}, ror #8")
                    self.emit(f"{ext} {b}, {u}, ror #8")
                    self.emit(f"{ext} {u}, {u}")
                    self.emit(f"smultt {t}, {x}, {u}")    # lane 2
                    self.emit(f"smulbb {x}, {x}, {u}")    # lane 0
                    self.emit(f"smultt {u}, {a}, {b}")    # lane 3
                    self.emit(f"smulbb {a}, {a}, {b}")    # lane 1
                    self.emit(f"pkhbt {x}, {x}, {a}, lsl #16")
                    self.emit(f"pkhbt {t}, {t}, {u}, lsl #16")
                    out_word(x, outs[2 * half], a, b)
                    out_word(t, outs[2 * half + 1], a, b)
            return self._ints(ins, 5, body)
        def body16(x, y, a, b):
            self.emit(f"vmov {x}, {y}, d{dn}")
            self.emit(f"vmov {a}, {b}, d{dm}")
            self.emit(f"push {{{b}}}")       # one register per push: a list is stored
            self.emit(f"push {{{y}}}")       # in register-number order, not this order
            for half in (0, 1):
                if half:
                    self.emit(f"pop {{{x}}}")
                    self.emit(f"pop {{{a}}}")
                if sign == "s":
                    self.emit(f"smultt {y}, {x}, {a}")
                    self.emit(f"smulbb {x}, {x}, {a}")
                else:
                    self.emit(f"lsr {y}, {x}, #16")
                    self.emit(f"lsr {b}, {a}, #16")
                    self.emit(f"mul {y}, {b}, {y}")
                    self.emit(f"uxth {x}, {x}")
                    self.emit(f"uxth {a}, {a}")
                    self.emit(f"mul {x}, {a}, {x}")
                out_word(x, outs[2 * half], a, b)
                out_word(y, outs[2 * half + 1], a, b)
        self._ints(ins, 4, body16)

    def neon_vmul_int(self, ins, size, p):
        """vmul/vmla/vmls.i16/.i32 (lane products modulo 2^n; smulbb/smultt low halves)."""
        acc = {"vmul": None, "vmla": "add", "vmls": "sub"}[ins.op]
        _, dst = self._nv(p[0])
        _, src1 = self._nv(p[1])
        _, src2 = self._nv(p[2])
        n = int(size[1:])
        def body(a, b, c, t):
            for dd, sn, sm in zip(dst, src1, src2):
                for w in (0, 1):
                    self.emit(f"vmov {a}, s{2 * sn + w}")
                    self.emit(f"vmov {b}, s{2 * sm + w}")
                    if n == 32:
                        self.emit(f"mul {a}, {b}, {a}")
                    else:
                        self.emit(f"smultt {c}, {a}, {b}")
                        self.emit(f"smulbb {a}, {a}, {b}")
                        self.emit(f"pkhbt {a}, {a}, {c}, lsl #16")
                    if acc:
                        self.emit(f"vmov {b}, s{2 * dd + w}")
                        if n == 32:
                            self.emit(f"{acc} {a}, {b}, {a}")
                        else:
                            self.emit(f"lsr {t}, {b}, #16")
                            self.emit(f"{acc} {t}, {t}, {a}, lsr #16")
                            self.emit(f"{acc} {a}, {b}, {a}")
                            self.emit(f"pkhbt {a}, {a}, {t}, lsl #16")
                    self.emit(f"vmov s{2 * dd + w}, {a}")
        self._ints(ins, 4, body)

    def neon_vshr(self, ins, size, p):
        """vshr/vsra.{u,s}{16,32,64} #n (n in 1..esize; ARM ARM VSHR, VSRA)."""
        sh = "asr" if size[0] == "s" else "lsr"
        e = int(size[1:])
        _, dst = self._nv(p[0])
        _, src = self._nv(p[1])
        n = int(p[2].lstrip("#"), 0)
        acc = ins.op == "vsra"
        if e == 64:
            def body64(lo, hi):
                for dd, sd in zip(dst, src):
                    self.emit(f"vmov {lo}, {hi}, d{sd}")
                    if n < 32:
                        self.emit(f"lsr {lo}, {lo}, #{n}")
                        self.emit(f"orr {lo}, {lo}, {hi}, lsl #{32 - n}")
                        self.emit(f"{sh} {hi}, {hi}, #{n}")
                    else:
                        self.emit(f"{sh} {lo}, {hi}, #{n - 32}" if n > 32 else f"mov {lo}, {hi}")
                        self.emit(f"asr {hi}, {hi}, #31" if sh == "asr" else f"mov {hi}, #0")
                    self.emit(f"vmov d{dd}, {lo}, {hi}")
            return self._ints(ins, 2, body64)
        def body(a, b, c):
            for dd, sd in zip(dst, src):
                for w in (0, 1):
                    self.emit(f"vmov {a}, s{2 * sd + w}")
                    if e == 32:
                        self.emit(f"{sh} {a}, {a}, #{n}")
                    else:
                        self.emit(f"lsl {b}, {a}, #16")
                        self.emit(f"{sh} {b}, {b}, #{16 + n}")
                        self.emit(f"{sh} {a}, {a}, #{16 + n}")
                        self.emit(f"pkhbt {a}, {b}, {a}, lsl #16")
                    if acc:
                        self.emit(f"vmov {b}, s{2 * dd + w}")
                        if e == 32:
                            self.emit(f"add {a}, {a}, {b}")
                        else:
                            self.emit(f"lsr {c}, {b}, #16")
                            self.emit(f"add {c}, {c}, {a}, lsr #16")
                            self.emit(f"add {a}, {a}, {b}")
                            self.emit(f"pkhbt {a}, {a}, {c}, lsl #16")
                    self.emit(f"vmov s{2 * dd + w}, {a}")
        self._ints(ins, 3, body)

    def neon_vshrn(self, ins, size, p):
        """vshrn/vrshrn.i16/.i32 Dd, Qm, #n: (x [+ 2^(n-1)]) >> n, low half kept. The sum
        is formed per lane in 32 bits, so the rounding carry is not lost (ARM ARM VRSHRN)."""
        n = int(p[2].lstrip("#"), 0)
        rnd = (1 << (n - 1)) if ins.op == "vrshrn" else 0
        def lane(x):
            if rnd:
                self.emit(f"add {x}, {x}, #{rnd:#x}")
            self.emit(f"lsr {x}, {x}, #{n}")
        return self._narrow_q(ins, p, lane)

    def neon_vaddhn(self, ins, size, p):
        """vaddhn.i16/.i32 Dd, Qn, Qm: high half of each lane sum (ARM ARM VADDHN)."""
        half = int(size[1:]) // 2
        return self._narrow_q(ins, p, lambda x: self.emit(f"lsr {x}, {x}, #{half}"), two=True)

    def _narrow_q(self, ins, p, lane, two=False):
        """Narrow Qm (or the lane sums Qn + Qm) to Dd. Each wide lane is zero-extended
        into a register (two 16-bit lanes: uxth / uxtah and lsr / add ..., lsr #16, so a
        lane sum keeps its carry), lane(x) leaves the result in x's low half, and the
        halves are packed. Every source word is read before Dd is written."""
        _, (dd,) = self._nv(p[0])
        _, qa = self._nv(p[1])
        qb = self._nv(p[2])[1] if two else None
        e2 = int(ins.base.split(".")[1][1:])
        srcs = [2 * d + h for d in qa for h in (0, 1)]
        srcb = [2 * d + h for d in qb for h in (0, 1)] if two else None
        def body(x, y, t, r0, r1):
            res = [r0, r1]
            for k in range(4):        # wide source word k -> quarter (bytes) or half k of Dd
                out = res[k // 2]
                self.emit(f"vmov {x}, s{srcs[k]}")
                if two:
                    self.emit(f"vmov {y}, s{srcb[k]}")
                if e2 == 32:          # one lane per word
                    if two:
                        self.emit(f"add {x}, {x}, {y}")
                    lane(x)
                    self.emit(f"uxth {out}, {x}" if k % 2 == 0 else f"orr {out}, {out}, {x}, lsl #16")
                    continue
                self.emit(f"uxth {t}, {x}")              # lane 0
                if two:
                    self.emit(f"uxtah {t}, {t}, {y}")
                self.emit(f"lsr {x}, {x}, #16")         # lane 1
                if two:
                    self.emit(f"add {x}, {x}, {y}, lsr #16")
                lane(t)
                lane(x)
                self.emit(f"and {t}, {t}, #255")
                self.emit(f"and {x}, {x}, #255")
                self.emit(f"orr {t}, {t}, {x}, lsl #8")
                self.emit(f"mov {out}, {t}" if k % 2 == 0 else f"orr {out}, {out}, {t}, lsl #16")
            self.emit(f"vmov d{dd}, {r0}, {r1}")
        self._ints(ins, 5, body)

    def neon_bitimm(self, ins, size, p):
        """vorr/vbic.i16/.i32 Dd/Qd, #imm: the immediate repeats in every lane."""
        _, dst = self._nv(p[0])
        v = int(p[1].lstrip("#"), 0)
        pat = v | (v << 16) if size == "i16" else v
        pat &= 0xFFFFFFFF
        iop = "orr" if ins.op == "vorr" else "bic"
        def body(a, k):
            enc = a32_imm_ok(pat)
            if not enc:
                self.const(NAMES.index(k), pat)
            for d in dst:
                for w in (0, 1):
                    self.emit(f"vmov {a}, s{2 * d + w}")
                    self.emit(f"{iop} {a}, {a}, #{pat:#x}" if enc else f"{iop} {a}, {a}, {k}")
                    self.emit(f"vmov s{2 * d + w}, {a}")
        self._ints(ins, 2, body)

    def _f32_vec(self, ins, op, p):
        """NEON f32 arithmetic -> one VFPv2 op per lane. NEON always computes with the
        'standard FPSCR' (flush-to-zero, default NaN, round to nearest), whatever the
        FPSCR says; VFP obeys FPSCR. So the lane ops run inside an FPSCR window with
        FZ=DN=1, RMode=RN, and the caller's mode bits are put back afterwards; the
        cumulative exception flags the lane ops raise are kept (DESIGN §3, E-12)."""
        _, dst = self._nv(p[0])
        _, n = self._nv(p[1])
        mk, m = self._nv(p[2])
        lanes = []
        for i, dd in enumerate(dst):
            for h in (0, 1):
                sm = 2 * m[0] + m[1] if mk == "x" else 2 * m[i] + h
                lanes.append((2 * dd + h, 2 * n[i] + h, sm))
        if mk == "x":   # by scalar: the lane that overwrites the scalar goes last
            s = 2 * m[0] + m[1]
            lanes.sort(key=lambda l: l[0] == s)
        def ops():
            for sd, sn, sm in lanes:
                self.emit(f"{op}.f32 s{sd}, s{sn}, s{sm}")
        return self._fp_window(ins, ops)

    def _fp_window(self, ins, ops):
        """Run VFP lane ops under NEON's standard FPSCR: FZ=DN=1, RMode=RN; the caller's
        mode bits come back afterwards, the cumulative flags the ops raised stay."""
        if not NEON_FP_FPSCR:
            ops()
            return
        def body(t, u):
            self.emit(f"vmrs {t}, fpscr")
            self.emit(f"bic {u}, {t}, #0x00c00000")     # RMode = round to nearest
            self.emit(f"orr {u}, {u}, #0x03000000")     # FZ | DN
            self.emit(f"vmsr fpscr, {u}")
            ops()
            self.emit(f"vmrs {u}, fpscr")
            self.emit(f"bic {u}, {u}, #0x03c00000")
            self.emit(f"and {t}, {t}, #0x03c00000")
            self.emit(f"orr {u}, {u}, {t}")
            self.emit(f"vmsr fpscr, {u}")
        self._ints(ins, 2, body)

    def fused_f64(self, ins, o):
        """VFPv4 vfma/vfms/vfnma/vfnms.f64 -> __nt_fma64 (exact product, one rounding).
        The helper keeps every register and the flags; r0 carries the negation bits."""
        if ins.cond != "al":
            raise Unsupported(f"{ins}: conditional fused multiply-add")
        dd, dn, dm = [x.strip() for x in o.split(",")]
        neg = {"vfma": 0, "vfms": 1, "vfnma": 3, "vfnms": 2}[ins.op]
        self.emit("push {r0, lr}")
        self.emit("sub sp, sp, #24")
        self.emit(f"vstr {dd}, [sp]")
        self.emit(f"vstr {dn}, [sp, #8]")
        self.emit(f"vstr {dm}, [sp, #16]")
        self.emit(f"mov r0, #{neg}")
        self.emit("bl __nt_fma64")
        self.emit(f"vldr {dd}, [sp]")
        self.emit("add sp, sp, #24")
        self.emit("pop {r0, lr}")

    def vfp(self, ins):
        op = ins.op
        c = "" if ins.cond == "al" else ins.cond
        o = self.fix_ops(ins.op_str)
        if op in ("vmov",) and "#" in o and ins.base.startswith("vmov.f"):
            reg, imm = [x.strip() for x in o.split(",", 1)]
            f = float(imm.lstrip("#"))
            if reg.startswith("s"):
                bits = struct.unpack("<I", struct.pack("<f", f))[0]
            else:
                bits = struct.unpack("<Q", struct.pack("<d", f))[0]
            self.emit(f"vldr{c} {reg}, ={bits:#x}")
            return
        if op == "vmov" and ins.base.startswith("vmov.i") and "#" in o:  # NEON vmov.iN dX, #imm
            reg, imm = [x.strip() for x in ins.op_str.split(",", 1)]
            size = int(ins.base.split(".i")[1])
            val = int(imm.lstrip("#"), 0) & ((1 << size) - 1)
            pat = 0
            for k in range(64 // size):
                pat |= val << (k * size)
            dregs = [int(reg[1:])] if reg.startswith("d") else [2 * int(reg[1:]), 2 * int(reg[1:]) + 1]
            for d in dregs:
                self.emit(f"vldr{c} {self.fix_ops(f'd{d}')}, ={pat:#x}")
            return
        if op == "vorr" and ins.base == "vorr":
            p = [x.strip() for x in ins.op_str.split(",")]
            if len(p) == 3 and p[1] == p[2] and p[0][0] in "dq":
                if p[0][0] == "d":
                    pairs = [(int(p[0][1:]), int(p[1][1:]))]
                else:
                    a, b = int(p[0][1:]), int(p[1][1:])
                    pairs = [(2 * a, 2 * b), (2 * a + 1, 2 * b + 1)]
                for x, y in pairs:
                    self.emit(f"vmov{c}.f64 {self.fix_ops(f'd{x}')}, {self.fix_ops(f'd{y}')}")
                return
        if op in ("veor", "vsub") and ins.base in ("veor", "vsub.i8", "vsub.i16", "vsub.i32", "vsub.i64"):
            p = [x.strip() for x in ins.op_str.split(",")]
            if len(p) == 3 and p[0] == p[1] == p[2] and p[0][0] in "dq":   # zeroing idiom
                n = int(p[0][1:])
                for d in ([n] if p[0][0] == "d" else [2 * n, 2 * n + 1]):
                    self.emit(f"vldr{c} {self.fix_ops(f'd{d}')}, =0")
                return
        if op in ("vorr", "vand", "veor", "vbic", "vorn", "vmvn") and ins.base == op:
            p = [self.fix_ops(x.strip()) for x in ins.op_str.split(",")]
            if all(x.startswith("d") and x[1:].isdigit() and int(x[1:]) < 16 for x in p) and len(p) in (2, 3):
                # 64-bit bitwise op as two 32-bit integer ops on the halves
                (a, b), spill = self.scratch(ins, count=2)
                iop = {"vorr": "orr", "vand": "and", "veor": "eor", "vbic": "bic", "vorn": "orn", "vmvn": "mvn"}[op]
                if iop == "orn":
                    iop = None
                def body():
                    for h in (0, 1):
                        sd, sn = f"s{2 * int(p[0][1:]) + h}", f"s{2 * int(p[1][1:]) + h}"
                        self.emit(f"vmov{c} {NAMES[a]}, {sn}")
                        if op == "vmvn":
                            self.emit(f"mvn{c} {NAMES[a]}, {NAMES[a]}")
                        else:
                            sm = f"s{2 * int(p[2][1:]) + h}"
                            self.emit(f"vmov{c} {NAMES[b]}, {sm}")
                            if iop:
                                self.emit(f"{iop}{c} {NAMES[a]}, {NAMES[a]}, {NAMES[b]}")
                            else:
                                self.emit(f"mvn{c} {NAMES[b]}, {NAMES[b]}")
                                self.emit(f"orr{c} {NAMES[a]}, {NAMES[a]}, {NAMES[b]}")
                        self.emit(f"vmov{c} {sd}, {NAMES[a]}")
                self.spill_wrap({a, b}, spill, body, ins)
                return
        if op in ("vld1", "vst1"):
            return self.neon_ldst1(ins, o)
        if op == "vcvt" and "#" in o:
            return self.vcvt_fixed(ins, o)
        if self.neon_lower(ins):
            return
        if set(ins.cs.groups) & {A.ARM_GRP_NEON, A.ARM_GRP_CRYPTO} or re.search(r"\bq\d", o):
            raise Unsupported(f"{ins}: NEON")
        if op in ("vfma", "vfms", "vfnma", "vfnms") and ins.base.endswith(".f64"):
            return self.fused_f64(ins, o)
        if op in ("vfma", "vfms", "vfnma", "vfnms", "vcvtb", "vcvtt"):
            raise Unsupported(f"{ins}: VFPv4/fp16 op")
        mn = ins.base
        if c:
            head, dot, tail = mn.partition(".")
            mn = head + c + dot + tail
        self.emit(f"{mn} {o}")


RUNTIME_S = r"""
@ NanoTranslate runtime helpers (ARMv6, ARM mode). Preserve every register but r0
@ and the flags; called with lr saved by the call site.
	.syntax unified
	.arm
	.p2align 2
	.globl __nt_udiv
__nt_udiv:	@ r0 = r0 / r1 (unsigned); r1 == 0 -> 0, as ARMv7 UDIV
	@ clz aligns the divisor under the dividend's top bit (s = clz(d) - clz(n)), then
	@ jumps into an unrolled restoring division at step s: s+1 steps of 3 instructions.
	push {r1, r2, r3, r4}
	mrs r4, cpsr
	cmp r0, r1
	movlo r0, #0		@ also covers r0 == 0 with r1 != 0
	blo 9f
	cmp r1, #0
	moveq r0, #0
	beq 9f
	clz r2, r1
	clz r3, r0
	sub r2, r2, r3		@ s: 0..31, r1 << s does not overflow
	rsb r2, r2, #31
	add r2, r2, r2, lsl #1	@ (31 - s) * 3 instructions to skip
	mov r3, #0
	add pc, pc, r2, lsl #2
	mov r0, r0
	cmp r0, r1, lsl #31
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #31
	cmp r0, r1, lsl #30
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #30
	cmp r0, r1, lsl #29
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #29
	cmp r0, r1, lsl #28
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #28
	cmp r0, r1, lsl #27
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #27
	cmp r0, r1, lsl #26
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #26
	cmp r0, r1, lsl #25
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #25
	cmp r0, r1, lsl #24
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #24
	cmp r0, r1, lsl #23
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #23
	cmp r0, r1, lsl #22
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #22
	cmp r0, r1, lsl #21
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #21
	cmp r0, r1, lsl #20
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #20
	cmp r0, r1, lsl #19
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #19
	cmp r0, r1, lsl #18
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #18
	cmp r0, r1, lsl #17
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #17
	cmp r0, r1, lsl #16
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #16
	cmp r0, r1, lsl #15
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #15
	cmp r0, r1, lsl #14
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #14
	cmp r0, r1, lsl #13
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #13
	cmp r0, r1, lsl #12
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #12
	cmp r0, r1, lsl #11
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #11
	cmp r0, r1, lsl #10
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #10
	cmp r0, r1, lsl #9
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #9
	cmp r0, r1, lsl #8
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #8
	cmp r0, r1, lsl #7
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #7
	cmp r0, r1, lsl #6
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #6
	cmp r0, r1, lsl #5
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #5
	cmp r0, r1, lsl #4
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #4
	cmp r0, r1, lsl #3
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #3
	cmp r0, r1, lsl #2
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #2
	cmp r0, r1, lsl #1
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #1
	cmp r0, r1, lsl #0
	adc r3, r3, r3
	subhs r0, r0, r1, lsl #0
	mov r0, r3
9:	msr cpsr_f, r4
	pop {r1, r2, r3, r4}
	bx lr

	.globl __nt_sdiv
__nt_sdiv:	@ r0 = r0 / r1 (signed, truncating); r1 == 0 -> 0
	push {r1, r4, r5, lr}
	mrs r4, cpsr
	eor r5, r0, r1
	cmp r0, #0
	rsblt r0, r0, #0
	cmp r1, #0
	rsblt r1, r1, #0
	bl __nt_udiv
	cmp r5, #0
	rsblt r0, r0, #0
	msr cpsr_f, r4
	pop {r1, r4, r5, lr}
	bx lr

	.globl __nt_rbit
__nt_rbit:	@ r0 = bit-reversed r0
	push {r1, r2, r3}
	mrs r3, cpsr
	mov r1, r0
	mov r0, #0
	mov r2, #32
1:	lsrs r1, r1, #1
	adc r0, r0, r0
	subs r2, r2, #1
	bne 1b
	msr cpsr_f, r3
	pop {r1, r2, r3}
	bx lr

	.globl __nt_fma64
__nt_fma64:	@ fused f64 multiply-add: [sp] addend -> result, [sp+8] op1, [sp+16] op2;
	@ r0 bit 0 negates op1, bit 1 the addend (caller saves r0, lr). Keeps all else + flags.
	push {r1, r2, r3, r4, r5, r12, lr}
	mrs r4, cpsr
	add r1, sp, #28
	vmrs r2, fpscr
	mov r5, sp
	bic sp, sp, #7	@ C code assumes an 8-byte aligned stack
	bl nt_fma64_c
	mov sp, r5
	msr cpsr_fs, r4
	pop {r1, r2, r3, r4, r5, r12, lr}
	bx lr
""" + open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "runtime_fma64.s")).read()   # tools/build_runtime.sh


def island_target(read, addr):
    """Linker Thumb branch island: ldr.w ip,[pc,#4]; add ip,pc; bx ip; .word off."""
    b = read(addr, 12)
    if b[:4] == bytes.fromhex("dff804c0") and b[4:8] == bytes.fromhex("fc446047"):
        off = struct.unpack("<I", b[8:12])[0]
        return (addr + 8 + off) & 0xFFFFFFFF  # add ip,pc at addr+4 reads pc = addr+8
    return None


ARM_V7_ONLY = {"movw", "movt", "bfi", "bfc", "ubfx", "sbfx", "mls", "rbit", "sdiv", "udiv",
               "dmb", "dsb", "isb", "pli", "ldrht", "strht", "ldrsbt", "ldrsht"}


def arm_native_ok(insns):
    """True if an ARM-mode function only uses ARMv6KZ + VFPv2 encodings."""
    import re
    for i in insns:
        g = set(i.cs.groups)
        if g & {A.ARM_GRP_NEON, A.ARM_GRP_VFP3, A.ARM_GRP_VFP4, A.ARM_GRP_FPARMV8, A.ARM_GRP_V7,
                A.ARM_GRP_V8, A.ARM_GRP_DIVIDE, A.ARM_GRP_CRYPTO}:
            return False
        if i.op in ARM_V7_ONLY:
            return False
        if re.search(r"\bd(1[6-9]|2\d|3[01])\b|\bq\d", i.op_str):
            return False
    return True


def thumb1_native_ok(insns):
    """True if every instruction is an ARMv6 Thumb-1 encoding with the same meaning."""
    for i in insns:
        if i.in_it:
            return False
        if i.size == 2:
            if i.op in ("cbz", "cbnz") or (i.op.startswith("it") and set(i.op[2:]) <= {"t", "e"}):
                return False
            continue
        if i.op in ("bl", "blx") and i.ops[0].type == A.ARM_OP_IMM:
            hw2 = int.from_bytes(i.raw[2:4], "little")
            if (hw2 >> 13) & 1 and (hw2 >> 11) & 1:  # J1 = J2 = 1: same as ARMv6 BL/BLX
                continue
        return False
    return True


def entry_stub(addr, target):
    """Bytes for a Thumb entry stub at original `addr` jumping to ARM `target`.
    4-aligned: bx pc; nop; ldr pc,[pc,#-4]; .word target           (12 bytes)
    2-aligned: nop; bx pc; ldr pc,[pc,#-4]; .word target           (14 bytes)"""
    bxpc, nop = struct.pack("<H", 0x4778), struct.pack("<H", 0x46C0)
    arm = struct.pack("<II", 0xE51FF004, target)
    return (bxpc + nop + arm) if addr % 4 == 0 else (nop + bxpc + arm)


def arm_entry_stub(target):
    """ARM-mode function entry: ldr pc,[pc,#-4]; .word target (8 bytes)."""
    return struct.pack("<II", 0xE51FF004, target)
