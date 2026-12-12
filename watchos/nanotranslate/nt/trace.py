"""Map translated addresses back to original instructions, for debugging a failing
differential case: `explain(man, pcs)` prints each PC as `xlate 0x3f001234 = orig
0x20823c9a  add r0, r2` using the L<orig> labels kept in the ELF symbol table."""
import bisect, subprocess


class XMap:
    def __init__(self, elf):
        rows = []
        out = subprocess.run(["arm-none-eabi-nm", "-n", elf], capture_output=True, text=True).stdout
        for line in out.splitlines():
            parts = line.split()
            if len(parts) != 3:
                continue
            v, t, n = parts
            rows.append((int(v, 16), n))
        rows.sort()
        self.addrs = [a for a, _ in rows]
        self.names = [n for _, n in rows]

    def where(self, pc):
        k = bisect.bisect_right(self.addrs, pc) - 1
        if k < 0:
            return None
        n = self.names[k]
        off = pc - self.addrs[k]
        if n.startswith("L") and not n.startswith("Lnt"):
            try:
                return f"orig {int(n[1:], 16):#x}+{off}"
            except ValueError:
                pass
        return f"{n}+{off}"
