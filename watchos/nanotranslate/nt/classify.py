"""Classify one decoded armv7k Thumb instruction by what an ARMv6 (ARM1176JZF-S,
ARMv6KZ + VFPv2, no Thumb-2, no NEON) translation has to do with it.

Classes, first match wins:
  neon        Advanced SIMD; ARM1176 has none -> helper / scalarised sequence
  vfp_v3plus  VFPv3/v4-only: vmov #imm, vcvt fixed-point, vfma family, half
              precision, or any d16-d31 operand -> sequence or memory-backed bank
  vfp_v2      VFPv2 op on d0-d15 -> 1:1 ARM-mode VFP
  branch      changes PC -> address mapping (static target or runtime lookup)
  pc_rel      reads PC (adr, literal load, add rX,pc) -> materialise original address
  v7_seq      ARMv7-only integer op -> short ARMv6 sequence (movw/movt, bfi, ubfx,
              mls, rbit, sdiv/udiv helper, barriers -> cp15, ldrd odd pair...)
  imm_expand  data-processing immediate that ARM's rotated imm8 cannot encode
  it          the IT instruction itself (vanishes: becomes ARM condition codes)
  svc         system call trap
  t16_same    16-bit Thumb-1 instruction outside an IT block (same meaning on v6)
  a32_direct  everything else: one ARM-mode ARMv6 instruction, same semantics
"""
from capstone import arm as A

V7_SEQ = {
    "movw", "movt", "bfi", "bfc", "ubfx", "sbfx", "mls", "rbit", "sdiv", "udiv",
    "dmb", "dsb", "isb", "pli", "tbb", "tbh", "cbz", "cbnz",
    "ldrex", "strex", "ldrexb", "strexb", "ldrexh", "strexh", "ldrexd", "strexd", "clrex",
}
BRANCH = {"b", "bl", "blx", "bx", "cbz", "cbnz", "tbb", "tbh"}
DP_IMM = {"and", "ands", "orr", "orrs", "eor", "eors", "bic", "bics", "orn", "orns",
          "add", "adds", "adc", "adcs", "sub", "subs", "sbc", "sbcs", "rsb", "rsbs",
          "mov", "movs", "mvn", "mvns", "cmp", "cmn", "tst", "teq", "addw", "subw"}
HIGH_D = {f"d{i}" for i in range(16, 32)}
NEON_GROUPS = {A.ARM_GRP_NEON, A.ARM_GRP_CRYPTO}
VFP3P = {A.ARM_GRP_VFP3, A.ARM_GRP_VFP4, A.ARM_GRP_FPARMV8}
VFP_GROUPS = {A.ARM_GRP_VFP2, A.ARM_GRP_VFP3, A.ARM_GRP_VFP4, A.ARM_GRP_FPARMV8, A.ARM_GRP_DPVFP}


def a32_imm_ok(v):
    v &= 0xFFFFFFFF
    for r in range(0, 32, 2):
        if ((v << r) | (v >> (32 - r))) & 0xFFFFFFFF <= 0xFF:
            return True
    return False


def base(mn):
    m = mn.split(".")[0]
    return m


def classify(insn, in_it):
    mn = insn.mnemonic
    m = base(mn)
    groups = set(insn.groups)
    regs_txt = insn.op_str
    if groups & NEON_GROUPS or " q" in " " + regs_txt.replace("{", " ") or m in ("vld1", "vst1", "vld2", "vst2", "vld3", "vst3", "vld4", "vst4"):
        return "neon"
    if groups & VFP_GROUPS or m.startswith("v") or m in ("fmstat",):
        toks = set(t.strip("{}[]!, ") for t in regs_txt.replace("-", ",").split(","))
        hi = bool(toks & HIGH_D)
        if m in ("vldmia", "vstmia", "vldmdb", "vstmdb", "vpush", "vpop") and "-" in regs_txt:
            lo_hi = regs_txt.split("{")[-1].split("}")[0].split("-")
            try:
                hi = hi or int(lo_hi[1].strip()[1:]) >= 16
            except (ValueError, IndexError):
                pass
        if hi or groups & VFP3P or m in ("vfma", "vfms", "vfnma", "vfnms", "vcvtb", "vcvtt") \
                or (m == "vmov" and "#" in regs_txt) or (m == "vcvt" and "#" in regs_txt):
            return "vfp_v3plus"
        return "vfp_v2"
    if insn.size == 2 and m.startswith("it") and set(m[2:]) <= {"t", "e"}:
        return "it"
    reads_pc = False
    writes_pc = False
    try:
        rr, ww = insn.regs_access()
        reads_pc = A.ARM_REG_PC in rr
        writes_pc = A.ARM_REG_PC in ww
    except Exception:
        reads_pc = "pc" in regs_txt
    for o in insn.operands:
        if (o.type == A.ARM_OP_REG and o.reg == A.ARM_REG_PC) or \
           (o.type == A.ARM_OP_MEM and o.mem.base == A.ARM_REG_PC):
            reads_pc = True
    if m in BRANCH or writes_pc or (m in ("pop", "ldm", "ldmia", "ldmdb") and "pc" in regs_txt):
        return "branch"
    if m in ("svc",):
        return "svc"
    if reads_pc or m == "adr":
        return "pc_rel"
    if m in V7_SEQ:
        return "v7_seq"
    if insn.size == 4:
        # Thumb-2 memory forms ARM cannot encode in one instruction
        if m in ("ldrd", "strd"):
            ops = [o for o in insn.operands if o.type == A.ARM_OP_REG]
            if len(ops) >= 2:
                r1, r2 = ops[0].reg - A.ARM_REG_R0, ops[1].reg - A.ARM_REG_R0
                if r1 % 2 or r2 != r1 + 1 or r1 == 14:
                    return "v7_seq"
            for o in insn.operands:
                if o.type == A.ARM_OP_MEM and abs(o.mem.disp) > 255:
                    return "v7_seq"
        if m in ("ldrh", "strh", "ldrsh", "ldrsb", "ldrht", "ldrsht"):
            for o in insn.operands:
                if o.type == A.ARM_OP_MEM and (abs(o.mem.disp) > 255 or o.shift.value):
                    return "v7_seq"
        if m in DP_IMM:
            for o in insn.operands:
                if o.type == A.ARM_OP_IMM and not (a32_imm_ok(o.imm) or a32_imm_ok(~o.imm) or a32_imm_ok(-o.imm)):
                    return "imm_expand"
        return "a32_direct"
    # 16-bit
    if in_it:
        return "a32_direct"  # same op, but flag-setting differs inside IT: translate
    return "t16_same"
