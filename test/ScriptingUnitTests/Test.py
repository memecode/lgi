import sys
import os
import subprocess
import tempfile
import shutil
from pathlib import Path

SCRIPTS_DIR = Path(__file__).resolve().parent / "Scripts"

EXE_PATH = Path(os.environ.get("LGISCRIPT", SCRIPTS_DIR.parent / "x64Debug14" / "LgiScript.exe"))
if not EXE_PATH.exists():
    exe = SCRIPTS_DIR.parents[2] / "build" / "test" / "ScriptingUnitTests" / "LgiScript"
    if exe.exists():
        EXE_PATH = exe

RUN_DIR = EXE_PATH.parent

STATUS_PREFIXES = ("Success:", "Failed:", "Error:", "Warning:")
CONFIG_PREFIX = "Using LGI config:"

SKIPPED = {
    "DateTime",
}

EXPECTED_FAILURES = {
    "ReturnTypeMismatch": "RetVar->Type == ReturnValue->Type",
}

def extract_script_output(stdout):
    lines = stdout.splitlines()
    start = 0
    for i, line in enumerate(lines):
        if line.startswith(CONFIG_PREFIX):
            start = i + 1
            break

    out = []
    for line in lines[start:]:
        if line.startswith(STATUS_PREFIXES):
            continue
        out.append(line)
    return "\n".join(out)

failed = 0
for script in sorted(SCRIPTS_DIR.glob("*.script")):
    name = script.stem
    tmp_dir = Path(tempfile.mkdtemp(prefix="lgi-golden-"))
    scripts_dir = tmp_dir / "Scripts"
    scripts_dir.mkdir()
    copied = scripts_dir / script.name
    copied.write_text(script.read_text())
    resources = SCRIPTS_DIR.parent / "resources"
    if resources.is_dir():
        shutil.copytree(resources, tmp_dir / "resources", dirs_exist_ok=True)

    try:
        result = subprocess.run([str(EXE_PATH), str(copied)], cwd=str(RUN_DIR), capture_output=True, text=True, timeout=20, check=False)
    except Exception as e:
        print(f"{script.name} FAILED ({e})")
        failed += 1
        continue

    asm_ok = False
    expected_asm = SCRIPTS_DIR / f"{name}.asm"
    generated_asm = copied.with_suffix(".asm")
    if expected_asm.exists():
        if generated_asm.exists() and generated_asm.read_text() == expected_asm.read_text():
            asm_ok = True
        else:
            print(f"{script.name} FAILED asm mismatch")
            failed += 1
    elif name not in EXPECTED_FAILURES:
        print(f"{script.name} FAILED missing expected asm")
        failed += 1

    golden = SCRIPTS_DIR / f"{name}.out"
    script_output = extract_script_output(result.stdout)
    if golden.exists():
        if script_output != golden.read_text():
            print(f"{script.name} FAILED golden output mismatch")
            failed += 1

    if name in SKIPPED:
        print(f"{script.name} SKIPPED (dynamic/environment value output)")
    elif name in EXPECTED_FAILURES:
        expected_error = EXPECTED_FAILURES[name]
        if result.returncode == 0 or expected_error not in result.stdout:
            print(f"{script.name} FAILED (expected error containing {expected_error!r})")
            print(result.stdout, end="")
            failed += 1
        else:
            print(f"{script.name} OK (expected failure)")
    elif result.returncode != 0:
        print(f"{script.name} FAILED")
        print(result.stdout, end="")
        failed += 1
    else:
        print(f"{script.name} OK{'' if asm_ok else ' (asm skipped)'}")

sys.exit(1 if failed else 0)
