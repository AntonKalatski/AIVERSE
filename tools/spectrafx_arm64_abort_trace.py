"""GDB Python: observe original AArch64 main's abort edges without recompiling.

Run after 'start', on the exact debug-original-O3 executable. Decode direct
conditional branches and report only taken edges into direct abort calls.
A conditional branch immediately before abort can also fail by falling through.
Do not change flags, registers, variables or execution flow. Shared abort sites
and optimized source line tables are not sufficient to identify the assertion.
"""
import gdb
import re

frame = gdb.selected_frame()
arch = frame.architecture()
if "aarch64" not in arch.name():
    raise gdb.GdbError("AArch64 debugger required")
# GDB resolves function bounds from the debug symbol, not a hardcoded address.
# 'disassemble main' also works on PIE after the inferior has started.
assembly = gdb.execute("disassemble main", to_string=True)
instructions = {}
for line in assembly.splitlines():
    match = re.match(r"^\s*(?:=>\s*)?(0x[0-9a-fA-F]+)\s+<[^>]*>:\s*(.*)$", line)
    if match:
        instructions[int(match[1], 16)] = match[2].split("//", 1)[0].strip()
if not instructions:
    raise gdb.GdbError("no main instructions decoded")
abort_sites = {
    address for address, op in instructions.items()
    if re.match(r"bl?\s+", op) and re.search(r"<(?:__GI_)?abort(?:@plt)?>", op)
}
if not abort_sites:
    raise gdb.GdbError("no direct abort calls in main")
print("Direct main abort sites:", ", ".join(hex(a) for a in sorted(abort_sites)))

def reg(name):
    value = int(gdb.parse_and_eval("$" + name))
    if name.startswith("w"):
        value &= 0xffffffff
    return value

def condition(code):
    cpsr = reg("cpsr")
    n, z, c, v = (bool(cpsr & (1 << bit)) for bit in (31, 30, 29, 28))
    return {
        "eq": z, "ne": not z, "cs": c, "hs": c, "cc": not c, "lo": not c,
        "mi": n, "pl": not n, "vs": v, "vc": not v, "hi": c and not z,
        "ls": not c or z, "ge": n == v, "lt": n != v,
        "gt": not z and n == v, "le": z or n != v, "al": True,
    }[code]

def taken(op):
    fields = re.split(r"[\s,]+", op)
    mnemonic = fields[0]
    if mnemonic.startswith("b."):
        return condition(mnemonic[2:])
    if mnemonic in ("cbz", "cbnz"):
        zero = reg(fields[1]) == 0
        return zero if mnemonic == "cbz" else not zero
    if mnemonic in ("tbz", "tbnz"):
        bit = int(fields[2].lstrip("#"), 0)
        zero = not bool(reg(fields[1]) & (1 << bit))
        return zero if mnemonic == "tbz" else not zero
    raise ValueError(mnemonic)

def target(op):
    match = re.search(r"\b0x([0-9a-fA-F]+)\s*<", op)
    return int(match[1], 16) if match else None

# Resolve a small unconditional branch chain, as GCC may share abort blocks.
def leads_to_abort(address):
    seen = set()
    while address in instructions and address not in seen:
        if address in abort_sites:
            return True
        seen.add(address)
        op = instructions[address]
        if not re.match(r"b\s+", op):
            return False
        address = target(op)
    return False

hits = []
class AbortEdge(gdb.Breakpoint):
    def __init__(self, address, op, taken_fails, fallthrough_fails):
        super().__init__("*" + hex(address), internal=True)
        self.silent = True
        self.address, self.op = address, op
        self.taken_fails, self.fallthrough_fails = taken_fails, fallthrough_fails
    def stop(self):
        try:
            branch_taken = taken(self.op)
        except Exception as error:
            print("TRACE decode failure:", self.op, error)
            return True
        if not (self.taken_fails if branch_taken else self.fallthrough_fails):
            return False
        dest = target(self.op) if branch_taken else self.address + 4
        hits.append((self.address, dest))
        print("ABORT EDGE: pc=%#x %s taken=%s destination=%#x cpsr=%#x" %
              (self.address, self.op, branch_taken, dest, reg("cpsr")))
        print(gdb.execute("info line *" + hex(self.address), to_string=True).strip())
        print(gdb.execute("x/12i $pc-32", to_string=True))
        print(gdb.execute("info registers x0 x1 x2 x20 x27 sp cpsr", to_string=True))
        print(gdb.execute("info registers s0 s1 s2 s3 s8 s9", to_string=True))
        return False

probes = []
for address, op in instructions.items():
    if not re.match(r"(?:b\.[a-z]+|cbz|cbnz|tbz|tbnz)\s+", op):
        continue
    dest = target(op)
    t, f = leads_to_abort(dest), leads_to_abort(address + 4)
    if t or f:
        probes.append(AbortEdge(address, op, t, f))
if not probes:
    raise gdb.GdbError("no conditional abort edges resolved")
print("Installed %d debugger-only abort edge probes" % len(probes))
gdb.execute("continue")
print("Observed abort edges:", hits)
if not hits:
    print("No direct main abort edge observed; failure may be in an out-of-line suite or a more complex block.")
