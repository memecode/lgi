import importlib.util
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


SCRIPT = Path(__file__).with_name("compare-clang.py")
spec = importlib.util.spec_from_file_location("compare_clang", SCRIPT)
compare = importlib.util.module_from_spec(spec)
spec.loader.exec_module(compare)


class CompareTests(unittest.TestCase):
    def test_compile_command_arguments(self):
        command = {
            "directory": "/tmp/project with spaces",
            "file": "file.cpp",
            "command": 'c++ -DVALUE="one two" -I"include dir" -MMD -MF file.d -o file.o -c file.cpp',
        }
        self.assertEqual(compare.compiler_arguments(command), ["-DVALUE=one two", "-Iinclude dir"])

    def test_matching_requires_name_scope_and_nearby_line(self):
        reference = [
            {"name": "A::Widget", "line": 10},
            {"name": "B::Widget", "line": 10},
            {"name": "Other", "line": 50},
        ]
        actual = [{"name": "A::Widget", "line": 11}, {"name": "Other", "line": 20}]
        self.assertEqual(compare.missing_symbols(reference, actual), reference[1:])
        self.assertEqual(compare.missing_symbols(
            [{"name": "Wrapper::Outer::Inner", "line": 10}],
            [{"name": "Outer::Inner", "line": 10}]), [])

    def test_parser_symbol_names(self):
        parsed = compare.parser_symbols(
            "3\tDefnClass\tOuter::Inner\n"
            "4\tDefnFunc\tbool Outer::Inner::operator bool()\n"
            "5\tDefnFunc\tvoid Outer::Inner::run(...)\n"
            "6\tDefnFunc\tOuter &Outer::operator =(...)\n"
        )
        self.assertEqual(parsed["classes"], [{"name": "Outer::Inner", "line": 3}])
        self.assertEqual([item["name"] for item in parsed["functions"]],
                         ["Outer::Inner::operator bool", "Outer::Inner::run", "Outer::operator ="])
        self.assertEqual(compare.missing_symbols(
            [{"name": "Outer::operator=", "line": 6}], parsed["functions"]), [])

    @unittest.skipUnless(os.environ.get("LGI_PARSER_HARNESS") and os.environ.get("LGI_LIBCLANG"),
                         "requires LGI_PARSER_HARNESS and LGI_LIBCLANG")
    def test_translation_units_cover_headers_and_report_failures(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            header = root / "part.h"
            header.write_text(
                "struct Found : Prelude {};\n"
                "#define DECLARE_CLASS(name) class name {};\n"
                "DECLARE_CLASS(MacroClass)\n"
                "struct Container { struct { int value; } member; };\n"
            )
            for name in ("first.cpp", "second.cpp"):
                (root / name).write_text('struct Prelude {};\n#include "part.h"\n')
            (root / "bad.cpp").write_text('#include "part.h"\n')
            commands = [
                {"directory": str(root), "file": name,
                 "arguments": ["c++", "-std=c++17", "-I", str(root), "-c", name, "-o", name + ".o"]}
                for name in ("first.cpp", "second.cpp", "bad.cpp")
            ]
            (root / "compile_commands.json").write_text(json.dumps(commands))
            report = root / "report.json"
            command = [
                sys.executable, str(SCRIPT), "--compdb", str(root),
                "--parser", os.environ["LGI_PARSER_HARNESS"],
                "--libclang", os.environ["LGI_LIBCLANG"],
                "--json", str(report), str(header),
            ]
            if os.environ.get("LGI_CLANG_RESOURCE_DIR"):
                command[2:2] = ["--resource-dir", os.environ["LGI_CLANG_RESOURCE_DIR"]]
            process = subprocess.run(command, capture_output=True, text=True, timeout=60)
            self.assertEqual(process.returncode, 1, process.stderr)
            data = json.loads(report.read_text())
            self.assertEqual(len(data["translation_unit_failures"]), 1)
            result = data["files"][0]
            self.assertEqual(result["contexts"], 2)
            self.assertEqual({s["name"] for s in result["clang"]["classes"]},
                             {"Found", "MacroClass", "Container"})
            self.assertEqual([s["name"] for s in result["missing"]["classes"]], ["MacroClass"])

    @unittest.skipUnless(os.environ.get("LGI_PARSER_HARNESS") and os.environ.get("LGI_LIBCLANG"),
                         "requires LGI_PARSER_HARNESS and LGI_LIBCLANG")
    def test_out_of_line_method_uses_semantic_class_scope(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            source = root / "method.cpp"
            source.write_text("namespace A {\nstruct C { void f(); };\nvoid C::f() {}\n}\n")
            commands = [{"directory": str(root), "file": str(source),
                         "arguments": ["c++", "-std=c++17", "-c", str(source)]}]
            (root / "compile_commands.json").write_text(json.dumps(commands))
            report = root / "report.json"
            command = [sys.executable, str(SCRIPT), "--compdb", str(root),
                       "--parser", os.environ["LGI_PARSER_HARNESS"],
                       "--libclang", os.environ["LGI_LIBCLANG"], "--json", str(report), str(source)]
            process = subprocess.run(command, capture_output=True, text=True, timeout=60)
            self.assertEqual(process.returncode, 0, process.stderr)
            result = json.loads(report.read_text())["files"][0]
            self.assertIn({"name": "A::C::f", "line": 3}, result["clang"]["functions"])
            self.assertEqual(result["missing"]["functions"], [])


if __name__ == "__main__":
    unittest.main()
