#!/usr/bin/env python3
"""Instruction-consumption parity check.

For each opcode in the `AllInstructions` table, check that the decompiler path
and the execute path in `src/common/Coding/Instructions.h` consume the same
operand bytes, and that the decompiler consumption matches what the compiler
emits in `src/common/Coding/ScriptCompiler.cpp`.

Operator opcodes are emitted generically by `Asm1(a.Tok, Op, ...)` / `Asm2(...)`
(ScriptCompiler.cpp:2244, :2349), so their emitted size follows from the number
of refs the shared case body resolves.
"""

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PRIV = ROOT / "src/common/Coding/ScriptingPriv.h"
INSTR = ROOT / "src/common/Coding/Instructions.h"
COMPILER = ROOT / "src/common/Coding/ScriptCompiler.cpp"
VARIANT = ROOT / "include/lgi/common/Variant.h"

SIZE = {"u8": 1, "i8": 1, "u16": 2, "i16": 2, "u32": 4, "i32": 4,
        "r": 4, "fn": 8, "dbl": 8, "flt": 4}

MANUAL = {  # emissions that do not use an Asm helper
    "ICallMethod": {"fixed": 8 + 4 + 2, "args": "u16"},
    "ICallScript": {"fixed": 4 + 2 + 4 + 2, "args": "u16"},
}
EXTRA = {"ICast": 1, "IJump": 4, "IJumpZero": 4}  # type byte; patched jump delta
BASE = {"Asm0": 0, "Asm1": 4, "Asm2": 8, "Asm3": 12, "Asm4": 16, "AsmN": 0}


def enum_values(text, name):
    body = re.search(rf"enum {name}\s*\{{(.*?)\n\}}", text, re.S).group(1)
    out, value = {}, 0
    for line in body.splitlines():
        line = line.strip()
        if not line or line.startswith("//"):
            continue
        m = re.match(r"(\w+)(?:\s*=\s*(\d+))?,?", line)
        if m:
            if m.group(2):
                value = int(m.group(2))
            out[m.group(1)] = value
            value += 1
    return out


def opcodes():
    block = re.search(r"#define AllInstructions(.*?)\n\n", PRIV.read_text(), re.S).group(1)
    ops = enum_values(VARIANT.read_text(), "LOperator")
    out = []
    for m in re.finditer(r"_i\((\w+),\s+(\w+),", block):
        name, op = m.group(1), m.group(2)
        out.append((name, int(op) if op.isdigit() else ops[op], not op.isdigit()))
    return sorted(out, key=lambda x: x[1])


def walk(body):
    """Yield (branch, line) for each statement; branch is 'decomp', 'execute', or 'both'."""
    stack = []
    for raw in body.splitlines():
        line = raw.strip()
        if line.startswith("#"):
            cond = line[1:].strip()
            if cond.startswith(("if", "ifdef", "ifndef")):
                if "VM_DECOMP" in cond:
                    stack.append("decomp")
                elif "VM_EXECUTE" in cond:
                    stack.append("execute")
                else:
                    stack.append(None)
            elif cond == "else" and stack:
                stack[-1] = "execute" if stack[-1] == "decomp" else "decomp"
            elif cond == "endif" and stack:
                stack.pop()
            continue
        if line and "Log->Print" not in line:
            yield next((s for s in stack if s), None) or "both", line


def consumption(body):
    fixed = {"decomp": 0, "execute": 0}
    per_arg = {"decomp": set(), "execute": set()}
    arg_field = {"decomp": None, "execute": None}
    loops = {"decomp": False, "execute": False}
    for branch, line in walk(body):
        paths = ("decomp", "execute") if branch == "both" else (branch,)
        if re.match(r"(for|while)\s*\(", line):
            for path in paths:
                loops[path] = True
            continue
        if re.search(r"\bc\.\w+\[\d+\]", line):
            continue
        bytes_ = sum(line.count(f"c.{f}++") * SIZE[f] for f in SIZE) + line.count("Resolve()") * SIZE["r"]
        for path in paths:
            if not bytes_:
                continue
            if loops[path]:
                per_arg[path].add(bytes_)
            else:
                fixed[path] += bytes_
                for f in ("u16", "u32"):
                    if line.count(f"c.{f}++"):
                        arg_field[path] = f
    # Alternative loop bodies in the same path must consume the same bytes per arg.
    for path in per_arg:
        if len(per_arg[path]) > 1:
            raise ValueError(f"{body[:40]}: conflicting per-arg consumption {sorted(per_arg[path])}")
        per_arg[path] = next(iter(per_arg[path]), 0)
    return fixed, per_arg, arg_field


def case_blocks():
    text = INSTR.read_text()
    names = {n for n, _, _ in opcodes()}
    blocks, commented = {}, []
    pos = 0
    while True:
        m = re.search(r"^\t?case (\w+):", text[pos:], re.M)
        if not m:
            break
        start = pos + m.start()
        end = text.index("\n}", start)
        for label in re.findall(r"case (\w+):", text[start:end]):
            if label in names:
                blocks.setdefault(label, text[start:end])
        pos = end
    for m in re.finditer(r"^\s*//\s*case (I\w+):", text, re.M):
        commented.append(m.group(1))
    return blocks, commented


def emission_sizes():
    text = COMPILER.read_text()
    out = {}
    for m in re.finditer(r"Asm(\d|N)\([^,]*,\s*(I\w+)[^)]*\)", text):
        helper, op = m.group(1), m.group(2)
        args = "ref" if helper == "N" else None
        out.setdefault(op, {"fixed": BASE[f"Asm{helper}"] + EXTRA.get(op, 0), "args": args})
    out.update(MANUAL)
    return out


def main():
    names = opcodes()
    cases, commented = case_blocks()
    emit = emission_sizes()
    problems, generic, unemitted = [], [], []

    for name, opcode, is_generic in names:
        if name not in cases:
            continue
        fixed, per_arg, arg_field = consumption(cases[name])
        if fixed["decomp"] != fixed["execute"] or per_arg["decomp"] != per_arg["execute"]:
            problems.append(
                f"{name} (opcode {opcode}): decompiler consumes {fixed['decomp']}+{per_arg['decomp']}n, "
                f"execute consumes {fixed['execute']}+{per_arg['execute']}n"
            )
        if is_generic:
            refs = fixed["decomp"] // SIZE["r"]
            helper = "Asm1" if refs == 1 else "Asm2" if refs == 2 else "Asm3" if refs == 3 else "Asm4" if refs == 4 else "?"
            generic.append(f"{name}: {refs} ref operands -> {helper} generic emission")
            continue
        e = emit.get(name)
        if not e:
            unemitted.append(name)
            continue
        if e["args"] == "ref":
            # AsmN emits every operand as a ref, including the argument-count constant.
            if fixed["decomp"] % SIZE["r"]:
                problems.append(f"{name}: AsmN emission but non-ref operands consumed")
            elif arg_field["decomp"]:
                problems.append(f"{name}: reads count as {arg_field['decomp']} but AsmN emits the count as a ref")
            elif per_arg["decomp"] != SIZE["r"]:
                problems.append(f"{name}: per-arg consumption {per_arg['decomp']} != sizeof(LVarRef)")
            continue
        if fixed["decomp"] != e["fixed"]:
            problems.append(f"{name}: decompiler fixed {fixed['decomp']} vs emitted {e['fixed']}")
        if per_arg["decomp"]:
            if not e["args"]:
                problems.append(f"{name}: variadic in decompiler but fixed-size emission")
            elif arg_field["decomp"] not in (e["args"], "r"):
                problems.append(f"{name}: arg-count field {arg_field['decomp']} vs emitted {e['args']}")
            elif per_arg["decomp"] != SIZE["r"]:
                problems.append(f"{name}: per-arg consumption {per_arg['decomp']} != sizeof(LVarRef)")

    print(f"opcodes: {len(names)}  cases: {len(cases)}  emission sites: {len(emit)}")
    if commented:
        print("opcode commented out in Instructions.h:", ", ".join(commented))
    no_case = [n for n, _, _ in names if n not in cases]
    if no_case:
        print("no execute/decompile case:", ", ".join(no_case))
    if unemitted:
        print("never emitted by the compiler:", ", ".join(unemitted))
    if problems:
        print("mismatches:")
        for p in problems:
            print("  " + p)
        return 1
    print("parity OK")
    return 0


if __name__ == "__main__":
    sys.exit(main())
