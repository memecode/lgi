# Simple C++ parser checks

Build the standalone parser and regression tests from an existing Lgi CMake
build directory:

```sh
cmake --build build --target cpp-parser-harness cpp-parser-tests -- -j14
build/ide/cpp-parser-tests
```

Inspect the symbols from one source file (line, type and declaration, separated
by tabs):

```sh
build/ide/cpp-parser-harness ide/src/SimpleCppParser.cpp
```

Run the parser in a separate process for each C/C++ file, with a three-second
timeout per file:

```sh
bash ide/tests/scan-cpp-tree.sh build/ide/cpp-parser-harness .
```

The scan skips `.git`, `build`, `Debug`, `Release` and `deps` directories.
It reports read/conversion failures, crashes and timeouts; it does not prove
the emitted symbols are correct. The regression tests check selected symbol
names, types, line numbers and filters. The parser is heuristic and does not
evaluate preprocessor conditions or expand macros. Function template parameter
lists containing defaults are omitted from the displayed declaration.

## Compare with Clang

The comparison uses the Python `clang` bindings and a compatible libclang
shared library. Install bindings matching your installed libclang version, for
example in a virtual environment with `pip install clang==21.1.7` for
libclang 21. Build `cpp-parser-harness` as above, then run:

```sh
python ide/tests/compare-clang.py \
  --compdb build --parser build/ide/cpp-parser-harness \
  --libclang /path/to/libclang.so --resource-dir /path/to/clang/21 \
  --json clang-comparison.json .
```

The resource directory is the Clang version directory containing `include/`.
Both `--libclang` and `--resource-dir` can be omitted if the bindings find the
library and its resource headers automatically. Paths after the options can
be individual files or directories. `--jobs` controls concurrent translation
units (default 12); `--max-tus` limits the run for a quick sample.
`--show-functions` also prints missing function names. The JSON report always
contains both tools' full class and function lists and the differences.

Each compilation database entry is parsed with its own flags. Header symbols
come from translation units that actually include them, not from guessed
standalone header commands. Files not encountered in a successful translation
unit are marked `UNOBSERVED`; failed translation units are reported separately.
The exit status is nonzero for either condition or for parser errors, but not
for differences themselves.

The comparison checks named class/struct definitions and function declarations,
including methods, against symbols on nearby lines with the same name and
compatible scope. It ignores variables, enums, macros and function bodies.
Out-of-line methods use Clang's semantic class scope.
Matching is approximate: macros, templates, overloads, and line or spelling
differences can cause false positives or mask discrepancies. Clang only sees
the configurations represented in successful compile commands, while the
simple parser does not evaluate conditions. A clean comparison is therefore
not proof that the index is complete.

Run the comparison tests with:

```sh
LGI_PARSER_HARNESS="$PWD/build/ide/cpp-parser-harness" \
LGI_LIBCLANG=/path/to/libclang.so \
LGI_CLANG_RESOURCE_DIR=/path/to/clang/21 \
python -m unittest -v ide/tests/test_compare_clang.py
```

The libclang integration test is skipped unless `LGI_PARSER_HARNESS` and
`LGI_LIBCLANG` are set.
