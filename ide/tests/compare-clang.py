#!/usr/bin/env python3
"""Compare IDE symbols with libclang declarations from compile commands."""

import argparse
from concurrent.futures import ThreadPoolExecutor, as_completed
import json
import os
from pathlib import Path
import re
import shlex
import subprocess
import sys


EXTENSIONS = {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp", ".hxx"}
HEADERS = {".h", ".hh", ".hpp", ".hxx"}
SKIP_DIRS = {".git", "build", "Debug", "Release", "deps"}


def source_files(paths):
    files = set()
    for path in paths:
        path = path.resolve()
        if path.is_file():
            files.add(path)
        elif path.is_dir():
            for directory, dirs, names in os.walk(path):
                dirs[:] = [name for name in dirs if name not in SKIP_DIRS]
                files.update(Path(directory, name).resolve() for name in names
                             if Path(name).suffix.lower() in EXTENSIONS)
        else:
            raise ValueError(f"No such file or directory: {path}")
    return sorted(files)


def compiler_arguments(command):
    args = list(command["arguments"]) if "arguments" in command else shlex.split(command["command"])
    args = args[1:]
    source = (Path(command["directory"]) / command["file"]).resolve()
    result = []
    i = 0
    while i < len(args):
        arg = args[i]
        if arg in {"-o", "-MF", "-MT", "-MQ", "-MJ"}:
            if i + 1 == len(args):
                raise ValueError(f"Missing argument after {arg}")
            i += 2
            continue
        if arg not in {"-c", "-MMD", "-MD", "-MP"}:
            if arg.startswith("-") or (Path(command["directory"]) / arg).resolve() != source:
                result.append(arg)
        i += 1
    return result


def worker(request):
    from clang import cindex

    if request["libclang"]:
        cindex.Config.set_library_file(request["libclang"])
    command = request["command"]
    source = str((Path(command["directory"]) / command["file"]).resolve())
    args = compiler_arguments(command)
    if request["resource_dir"]:
        args.append("-resource-dir=" + request["resource_dir"])
    index = cindex.Index.create()
    unit = index.parse(source, args=args, options=cindex.TranslationUnit.PARSE_SKIP_FUNCTION_BODIES)
    errors = [str(d) for d in unit.diagnostics if d.severity >= cindex.Diagnostic.Error]
    if errors:
        return {"source": source, "errors": errors}

    selected = set(request["files"])
    covered = {source} & selected
    covered.update(str(Path(include.include.name).resolve())
                   for include in unit.get_includes()
                   if include.include and str(Path(include.include.name).resolve()) in selected)
    classes = {
        cindex.CursorKind.CLASS_DECL, cindex.CursorKind.STRUCT_DECL,
        cindex.CursorKind.CLASS_TEMPLATE, cindex.CursorKind.CLASS_TEMPLATE_PARTIAL_SPECIALIZATION,
    }
    functions = {
        cindex.CursorKind.FUNCTION_DECL, cindex.CursorKind.FUNCTION_TEMPLATE,
        cindex.CursorKind.CXX_METHOD, cindex.CursorKind.CONSTRUCTOR, cindex.CursorKind.DESTRUCTOR,
    }
    scopes = classes | {cindex.CursorKind.NAMESPACE}
    symbols = []
    root = Path(request["project_root"])
    paths = {}

    def file_path(file):
        if not file:
            return None
        if file.name not in paths:
            paths[file.name] = str(Path(file.name).resolve())
        return paths[file.name]

    def in_project(file):
        return file and Path(file).is_relative_to(root)

    def semantic_scope(cursor):
        names = []
        parent = cursor.semantic_parent
        while parent and parent.kind != cindex.CursorKind.TRANSLATION_UNIT:
            if parent.kind in scopes and parent.spelling:
                names.append(parent.spelling)
            parent = parent.semantic_parent
        return list(reversed(names))

    def visit(cursor, scope):
        location = cursor.location
        file = file_path(location.file)
        name = cursor.spelling
        qualified = "::".join(scope + [name])
        if file in selected and name:
            if cursor.kind in classes and cursor.is_definition() and not cursor.is_anonymous():
                symbols.append({"file": file, "kind": "classes", "name": qualified, "line": location.line})
            elif cursor.kind in functions:
                qualified = "::".join(semantic_scope(cursor) + [name])
                symbols.append({"file": file, "kind": "functions", "name": qualified, "line": location.line})
        child_scope = scope + [name] if cursor.kind in scopes and name else scope
        for child in cursor.get_children():
            child_file = file_path(child.location.file)
            if child_file in selected:
                visit(child, child_scope)
            elif child.kind in scopes and in_project(child_file):
                # Declarations from a selected header can be nested in an enclosing scope.
                visit(child, child_scope)

    for child in unit.cursor.get_children():
        file = file_path(child.location.file)
        if file in selected:
            visit(child, [])
        elif child.kind in scopes and in_project(file):
            visit(child, [])
    return {"source": source, "covered": sorted(covered), "symbols": symbols}


def parser_symbols(output):
    found = {"classes": [], "functions": []}
    for row in output.splitlines():
        parts = row.split("\t", 2)
        if len(parts) != 3 or not parts[0].isdigit():
            raise ValueError("Unexpected parser output: " + row)
        line, kind, text = parts
        if kind == "DefnClass":
            found["classes"].append({"name": text, "line": int(line)})
        elif kind == "DefnFunc":
            prefix = text.split("(", 1)[0].strip()
            match = re.search(r"((?:[~\w]+::)*operator\s*(?:[^\w\s]+|[\w:*&]+)|[~\w:]+)\s*$", prefix)
            if match:
                found["functions"].append({"name": match.group(1), "line": int(line)})
    return found


def name_parts(name):
    name = re.sub(r"operator\s*([^\w\s])", r"operator\1", name)
    return [part.strip() for part in re.sub(r"<[^<>]*>", "", name).split("::")]


def compatible_names(first, second):
    a, b = name_parts(first), name_parts(second)
    if len(a) < len(b):
        a, b = b, a
    return a[-len(b):] == b


def missing_symbols(reference, actual):
    def matches(symbol, candidate):
        return (compatible_names(symbol["name"], candidate["name"])
                and abs(symbol["line"] - candidate["line"]) <= 3)

    return [symbol for symbol in reference if not any(matches(symbol, candidate) for candidate in actual)]


def run_worker(command, files, args):
    request = {
        "command": command, "files": files, "libclang": args.libclang,
        "resource_dir": str(args.resource_dir.resolve()) if args.resource_dir else None,
        "project_root": str(args.compdb.resolve().parent),
    }
    try:
        process = subprocess.run(
            [sys.executable, str(Path(__file__).resolve()), "--worker"],
            cwd=command["directory"], input=json.dumps(request), text=True,
            capture_output=True, timeout=args.timeout,
        )
        if process.returncode:
            return {"source": command["file"], "errors": [process.stderr.strip() or
                    f"libclang worker exited {process.returncode}"]}
        return json.loads(process.stdout)
    except (OSError, ValueError, subprocess.TimeoutExpired) as error:
        return {"source": command["file"], "errors": [str(error)]}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compdb", required=True, type=Path, help="directory containing compile_commands.json")
    parser.add_argument("--parser", required=True, type=Path, help="built cpp-parser-harness")
    parser.add_argument("--libclang", help="path to the libclang shared library")
    parser.add_argument("--resource-dir", type=Path, help="Clang resource directory containing include/")
    parser.add_argument("--jobs", type=int, default=2, help="concurrent translation units (default: 2)")
    parser.add_argument("--timeout", type=float, default=120, help="seconds per translation unit (default: 120)")
    parser.add_argument("--max-tus", type=int, help="limit translation units for a quick sample")
    parser.add_argument("--json", type=Path, help="write detailed comparison as JSON")
    parser.add_argument("--show-functions", action="store_true", help="list missing functions as well as classes")
    parser.add_argument("paths", nargs="+", type=Path, help="files or directories to compare")
    args = parser.parse_args()
    if args.jobs < 1 or args.timeout <= 0 or (args.max_tus is not None and args.max_tus < 1):
        parser.error("--jobs, --timeout and --max-tus must be positive")
    try:
        database = args.compdb.resolve()
        commands = json.loads((database / "compile_commands.json").read_text(encoding="utf-8"))
        files = source_files(args.paths)
        if not files:
            raise ValueError("No C/C++ files found")
        harness = args.parser.resolve(strict=True)
        if args.resource_dir and not (args.resource_dir / "include").is_dir():
            raise ValueError("Clang resource directory must contain include/")
        requested = set(files)
        if not any(path.suffix.lower() in HEADERS for path in files):
            commands = [c for c in commands
                        if (Path(c["directory"]) / c["file"]).resolve() in requested]
        else:
            commands.sort(key=lambda c: (Path(c["directory"]) / c["file"]).resolve() not in requested)
        total_commands = len(commands)
        if args.max_tus:
            commands = commands[:args.max_tus]
        if not commands:
            raise ValueError("No matching compile commands")
        file_names = [str(path) for path in files]
        try:
            from clang import cindex
        except ImportError as error:
            raise ValueError("Python clang bindings are missing; install the clang package") from error
        if args.libclang:
            cindex.Config.set_library_file(args.libclang)
        try:
            cindex.Index.create()
        except cindex.LibclangError as error:
            raise ValueError(f"Cannot load libclang: {error}") from error
    except (OSError, ValueError, KeyError) as error:
        print(f"Cannot start comparison: {error}", file=sys.stderr)
        return 2

    results = {str(path): {"file": str(path), "contexts": 0,
                           "clang": {"classes": [], "functions": []}} for path in files}
    failures = []
    with ThreadPoolExecutor(max_workers=args.jobs) as executor:
        futures = [executor.submit(run_worker, command, file_names, args) for command in commands]
        for completed, future in enumerate(as_completed(futures), 1):
            parsed = future.result()
            if completed % 25 == 0:
                print(f"Processed {completed}/{len(commands)} translation units", file=sys.stderr)
            if "errors" in parsed:
                failures.append(parsed)
                print(f"CLANG ERROR {parsed['source']}: {parsed['errors'][0]}", file=sys.stderr)
                continue
            for file in parsed["covered"]:
                results[file]["contexts"] += 1
            for symbol in parsed["symbols"]:
                if symbol["file"] not in parsed["covered"]:
                    continue
                entry = {"name": symbol["name"], "line": symbol["line"]}
                bucket = results[symbol["file"]]["clang"][symbol["kind"]]
                existing = next((item for item in bucket if item["line"] == entry["line"]
                                 and compatible_names(item["name"], entry["name"])), None)
                if existing is None:
                    bucket.append(entry)
                elif len(name_parts(entry["name"])) < len(name_parts(existing["name"])):
                    existing["name"] = entry["name"]

    unobserved = 0
    for result in results.values():
        path = result["file"]
        if not result["contexts"]:
            unobserved += 1
            print(f"UNOBSERVED {path}")
            continue
        try:
            for bucket in result["clang"].values():
                bucket.sort(key=lambda symbol: (symbol["line"], symbol["name"]))
            output = subprocess.run([str(harness), path], capture_output=True, text=True,
                                    timeout=args.timeout, check=True)
            result["parser"] = parser_symbols(output.stdout)
            result["missing"] = {
                kind: missing_symbols(result["clang"][kind], result["parser"][kind])
                for kind in ("classes", "functions")
            }
        except (OSError, UnicodeError, ValueError, subprocess.SubprocessError) as error:
            result["error"] = str(error)
            print(f"PARSER ERROR {path}: {error}", file=sys.stderr)
            continue
        missing = result["missing"]
        print(f"{path} ({result['contexts']} contexts): "
              f"classes {len(missing['classes'])}/{len(result['clang']['classes'])} missing, "
              f"functions {len(missing['functions'])}/{len(result['clang']['functions'])} missing")
        for symbol in missing["classes"]:
            print(f"  missing class: {symbol['name']}:{symbol['line']}")
        if args.show_functions:
            for symbol in missing["functions"]:
                print(f"  missing function: {symbol['name']}:{symbol['line']}")

    print(f"Translation units: {len(commands)}/{total_commands} attempted, {len(failures)} failed; "
          f"files: {len(results) - unobserved} observed, {unobserved} unobserved")
    compared = [result for result in results.values() if "missing" in result]
    for kind in ("classes", "functions"):
        total = sum(len(result["clang"][kind]) for result in compared)
        missing = sum(len(result["missing"][kind]) for result in compared)
        print(f"{kind.title()}: {missing}/{total} not matched")
    if args.json:
        report = {"translation_units_attempted": len(commands), "translation_units_available": total_commands,
                  "translation_unit_failures": failures, "files": list(results.values())}
        args.json.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    return 1 if failures or unobserved or any("error" in r for r in results.values()) else 0


if __name__ == "__main__":
    if sys.argv[1:] == ["--worker"]:
        print(json.dumps(worker(json.load(sys.stdin))))
    else:
        sys.exit(main())
