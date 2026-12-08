# Scripting in Lgi

Source the design below is derived from:
- `lgi/trunk/src/common/Coding/ScriptVM.cpp`
- `lgi/trunk/src/common/Coding/ScriptCompiler.cpp`
- `lgi/trunk/src/common/Coding/Instructions.h`
- `lgi/trunk/src/common/Coding/ScriptingPriv.h`
- `lgi/trunk/src/common/Coding/ScriptLibrary.cpp`
- `lgi/trunk/src/common/Coding/LexCpp.cpp`
- `lgi/trunk/include/lgi/common/Scripting.h`

Unit tests: `lgi/trunk/test/ScriptingUnitTests`

## Design overview

The scripting system is a two-stage interpreter with a shared instruction table:

1. **Compiler** (`ScriptCompiler.cpp`, `LexCpp.cpp`) — tokenizes the script, resolves names against scopes, and emits a flat bytecode block plus debug metadata into an `LCompiledCode`.
2. **Virtual machine** (`ScriptVM.cpp`) — decodes and executes that bytecode over `LVariant` values held in scopes (registers, locals, globals, object members).
3. **Shared instruction semantics** (`Instructions.h`) — the same instruction switch is compiled twice: once as the execution engine (`VM_EXECUTE`) and once as the disassembler/debugger view (`VM_DECOMP`). This keeps execution and decompilation in sync and is the central design idea of the runtime.

Pipeline:

```
script text
  -> LexCpp tokenizer (char16 token array, line ranges)
  -> LCompiler/LCompilerPriv (scopes, types, expression tree, link fixups)
  -> LCompiledCode (globals, bytecode, methods, externs, types, debug map)
  -> LVirtualMachine / LVirtualMachinePriv (scopes, locals, frames, run/step)
  -> host contexts (LScriptContext / LHostFunc) and LDom objects
```

## Compiler stage

`LCompiler` is a thin public wrapper over `LCompilerPriv`, which holds:

- `Tokens` (lexer output) and `Lines` (`TokenRanges`) so a token index maps back to a source line.
- `ExpTok`, built by expanding `TokenType.h` — one table drives both token names and token types.
- `Types`, name → `GV_*` value type mapping (`int`, `int64`, `bool`, `double`, `char`, `LDom`, `LVariant`, …).
- `Scopes`, a stack of `LVariables` used during compilation.
- `Fixups` (`LinkFixup`) for calls to functions whose address/frame size is not yet known.
- `Code` (`LCompiledCode`), the output bytecode and debug info.

`Compile()` walks top-level tokens and dispatches to `DoFunction()`, `DoStruct()`, `DoExtern()`, or `DoStatements()`. Expressions are emitted by `AsmExpression()` on a small `Node` tree (operand + args + `LVarRef` result).

Name resolution (`FindVariable()`) searches the scope stack innermost-first, so locals shadow globals, and struct members (object scope) sit under locals; locals take precedence over object members.

Constant handling: `AllocConst()` and `AllocNull()` store literal values directly in the operand slot of the emitted instruction (or in the per-`LVariables` `NullIndex` slot), so a constant is not a runtime lookup but an inline operand.

Frame sizes: `DoFunction()` records `start addr` into the bytecode array and, at the closing `}`, the frame size equals the size of the local scope (params, `This` for struct methods, and function-local variables). Forward calls emit zeros into bytecode and are patched by `Fixups` after compilation, which is also where argument-count mismatches are reported.

## Bytecode format

`LCompiledCode` contains:

- `Globals` (`LVariables`)
- `ByteCode` (`LArray<uint8_t>`)
- `Methods` (`LFunctionInfo`: name, params, start address, frame size)
- `Externs`, `Types` (`LCustomType`), `SysContext`/`UserContext`, and the original source.

Instructions are self-describing fixed layouts: an opcode byte followed by operand slots. Operand sizes come from the `Asm0`–`Asm4`/`AsmN` helpers:

- `LVarRef` = 4 bytes (`uint8_t` scope + 24-bit index)
- `uint16_t` / `uint32_t` / `LFunc*` as required by the opcode

Example layouts visible in the code:

- `Asm1(op, a)` → `opcode + LVarRef`
- `Asm2(op, a, b)` → `opcode + 2 × LVarRef`
- `Asm3`/`Asm4`/`AsmN` → variadic ref lists (used for comparisons and call arguments)
- `ICallMethod` → `opcode + LFunc* + LVarRef + uint16 arg count + args`
- `ICallScript` → `opcode + uint32 target addr + uint16 frame size + LVarRef return + uint16 arg count + args`
- `IJump`/`IJumpZero` → `opcode` plus a signed 32-bit jump delta (patched at compile end via `JumpLoc`)

Because the instruction set is macro-generated from `ScriptingPriv.h`, the opcode numbering, the `InstToString()` descriptions used by the debugger, and the execute/decompile switch all come from the same source table.

## Runtime model

`LVirtualMachine` is the public entry point; `LVirtualMachinePriv` holds the state:

- `Reg[MAX_REGISTER]` — compile-time registers, `MAX_REGISTER` is 16.
- `Locals` — a growable `LArray<LVariant>` acting as the runtime stack.
- `Scope[SCOPE_MAX]` — pointers to the current variable arrays for `SCOPE_REGISTER`, `SCOPE_LOCAL`, `SCOPE_GLOBAL`, `SCOPE_OBJECT`, `SCOPE_RETURN`.
- `Frames` — `StackFrame` records (`PrevFrameStart`, `CurrentFrameSize`, `ReturnIp`, `ReturnValue`).
- `Debug` — bytecode offset → token/line mapping, used for errors and the debugger.
- `Breakpoints`, `Callback`, `CallbackName`, `Debugger`, `Status`, `RunType`.

`ExecuteFunction()` calls `Setup()` then `Run(RunContinue)`. The debugger drives the same `Run()` with `RunStepInstruction`, `RunStepLine`, and `RunStepOut`, so execution and stepping share one loop.

Operand access uses `Resolve()` on `LVarRef`, mapping the embedded scope index to the correct `LVariables` array; the `LVarRef` value is stable across execution, so an instruction's operands can be re-resolved on every run.

## Call and scope conventions

- **Compile-time registers** are allocated from a bitmask (`Regs`) and released as soon as an expression is emitted, so register pressure is scoped to a single expression, not the whole function.
- **Locals** are the runtime frame. `ICallScript` appends `Frame` slots to `Locals`, copies the arguments into them, pushes a `StackFrame`, and jumps to the function start address. `IRet` copies the result to the caller's return ref, pops the frame, trims `Locals`, and restores `Scope[SCOPE_LOCAL]`.
- **Returns** are not registers: each call instruction carries an explicit return `LVarRef`, which is either a caller register or a named variable.
- **Struct methods** add an object scope under the local scope and bind `This`, so `This->member` resolves through `SCOPE_OBJECT`.
- **`SCOPE_RETURN`** is used for host functions, where the caller receives a dedicated return slot.

## Host and library integration

- `LScriptContext` is the extensibility point: a context supplies commands through `GetCommands()`, and host functions are member-function pointers bound to that context (`DefFn(Assert)` style in `SystemFunctions::GetCommands()`).
- `LHostFunc::Call()` invokes `Ctx->*(Func)(Args)`; `ICallMethod` dispatches host functions via `dynamic_cast<LHostFunc*>` and otherwise falls back to `LFunc::Call()`.
- `LScriptArguments` exposes `GetContext()` (the `this` object), `GetReturnValue()`, indexed args, and the VM instance, giving host code full access to the runtime.
- Object member access (`IDomGet`/`IDomSet`) and method dispatch (`IDomCall`) work through `LDomI` (`GetValue`/`SetValue`/`CallMethod`), so any `LDom` object can be scripted. Custom types (`LCustomType`) provide compile-time member index mapping used at runtime by `GV_CUSTOM`.
- `GV_LIST`, `GV_HASHTABLE`, `GV_CUSTOM`, `GV_STRING`, and `GV_OPERATOR` each have explicit instruction-level behavior, so array/dictionary semantics live in `Instructions.h` rather than in the host objects.
- `LExternFunc` supports calling out of process (FFI), and `LFunctionInfo`/`LCompiledCode` can be shared across VMs, which is what makes compiled scripts reusable.

## Shared instruction table (`Instructions.h`)

`Instructions.h` is included inside the VM function under `#define VM_EXECUTE` and again in `Decompile()` under `VM_DECOMP`. Each case is written so that:

- `VM_DECOMP` prints the instruction using `GetStr()` and the operand cursor.
- `VM_EXECUTE` performs the operation on `Resolve()`d `LVariant*` values.

The cursor type `LScriptPtr` (union of `u8/u16/u32/i32/r/fn`) is advanced identically in both modes, so the disassembler always consumes exactly what the executor consumes. `CheckParam` (or `LAssert` where appropriate) reports `ScriptError` with `AddrToSourceRef()`, giving a source line for runtime failures; `ON_EXCEPTION` wraps calls so host failures are reported against the calling source position.

`IBreakPoint` records hits in the `Breakpoints` hash; `IDebug` (generated by calls named `debug`) triggers `OnDebug()`. `SetDebugCallback`/`OnDebug` drive `VMCallback`/`VMDebugger`, which is how a debugger UI steps and inspects a running VM.

## Design strengths

- One instruction table yields execution, disassembly, and debugger output — no drift between them.
- Scope-indexed variable references are position-independent, so the same bytecode runs against different `LVariables` arrays (globals, locals, object instance, host return slot).
- Register allocation is expression-scoped, keeping register pressure low and letting 16 registers cover deep expression trees.
- Debug/exception reporting is built into the instruction path, so every failure can be attributed to a source token.
- Contexts are pluggable: `SystemFunctions` supplies base commands, and `UserContext` lets applications add their own.

## Caveats and open questions

- `LFunc*` and type pointers are embedded directly in bytecode, so compiled code is not portable across processes or architectures; it is in-process only.
- Constants are stored inside instruction operand slots, which means operands are not purely read-only; care is needed when a target operand is also a constant slot (`AllocConst`/`AllocNull` cases).
- Frame size is fixed at compile time; recursion relies on `Locals` growth rather than a call-depth limit, so deep recursion is bounded by memory rather than by an explicit stack limit.
- Register count is fixed at 16; large expressions can fail with "out of registers".
- Instruction semantics for each opcode are spread across one large `switch`; opcode coverage is not uniform (some cases warn, some error, some assert), so behavior varies per opcode.
- `LVirtualMachine::SetRunMainThread` suggests thread affinity requirements for execution that are not explicit in the instruction design.
- `ScriptingUnitTests` (`Test.py` + `Scripts`) should be used to verify the assumptions above against actual execution, especially scope resolution, frame handling, and host dispatch.

## Bug investigation TODO

### Harness first
- [x] Build `LgiScript` with `-fsanitize=address,undefined -Wall -Wextra`; run the existing `Test.py` suite and record baseline failures. (Done; results in "Findings from investigation so far".)
- [x] Change `Test.py` to compare per-script expected values instead of only process exit status. The harness compares generated `*.asm` files to golden `*.asm` files and compares normalized golden `*.out` values. It also checks the C++ guard mode.
- [x] Add a guard in `Resolve()`: validate operand bounds, `Scope < SCOPE_MAX`, `Index >= 0`, and active scope pointers before dereferencing. The guard is active in both execute and decompile paths and reports `Resolve: operand past end of bytecode`, `Resolve: reference scope out of range`, or `Resolve: reference index out of range`.

### Instruction-consumption parity
- [x] Compare, for each opcode, the bytes consumed by `VM_DECOMP` against the emitted size from `Asm0`–`AsmN` (`1`, `1+4`, `1+8`, `1+12`, `1+4n`), plus opcode-specific extra operands (`u8` type byte for `ICast`, `i32` for jumps, `fn` for `ICallMethod`, `u32`+`u16` for `ICallScript`). This is implemented as operand guards rather than as a separate standalone checker.
- [x] Ensure `Run()` and `Decompile()` cannot read operand bytes past `Code->ByteCode`. Added `End`, `CheckOperand(n)`, `SafeRef()`, `ResolveOperand()`, and a per-instruction `Complete` flag. If an operand is truncated, the whole instruction exits before the cursor advances past the end.
- [x] Ensure jump deltas are bounds-checked before modifying `c.u8`. Added `CheckJump(Delta)`. `IJumpZero` now only advances when the jump is taken, and `IJump`/`IJumpZero` check target bounds before adding the delta.

### Negative-index aliasing
- [x] `Asm1`, `Asm2`, `Asm3`, `Asm4`, and `AsmN` now call `AllocNull()` when a `LVarRef` is not valid, so the confirmed emission paths no longer put `Index = -1` directly into bytecode.
- [ ] Test expression trees that force `AllocNull` on a scope with no variables created. The remaining concern is broader fuzz coverage, not the confirmed emission path.

### CheckParam control flow
- [x] `CheckParam` expands to `break` (`ScriptVM.cpp:32`), so it cannot exit an argument loop as an instruction-level error. The loop-enclosed `CheckParam(Arg[i] != NULL)` in `ICallMethod` was removed as dead, and instruction-level operand failures now use `Complete` plus `CheckOperand()` so a failed operand exits the whole instruction.
- [x] `CheckParam(Dst != Src)` rejected self-assignment in `IRef`. The runtime check and the matching compiler `LAssert(Cur != Value)` were removed so `a = a` is allowed as a no-op copy. `SelfAssign.script` covers `a = a` and `b += b`.
- [x] `IRet` checks the caller's known, non-null, non-register return slot before copying the value. Register destinations and null values remain dynamic; `ReturnTypeMismatch.script` confirms a double return into an int-typed slot fails.

### Limits and truncation
- [ ] Frame size and arg count are `uint16` (`LocalScope.Length()` cast in `ScriptCompiler.cpp:3037/3039`, `*p.u16++`); test functions with >65535 locals/args for silent truncation.
- [ ] Register limit is `MAX_REGISTER` 16; test expression trees exceeding it and confirm the compiler error is not a runtime failure.
- [x] `IJump`/`IJumpZero` jump targets are bounds-checked before the cursor is advanced. Empty `if` bodies execute as a continue when the jump delta is zero; empty `while` bodies are also covered by `EmptyControlBodies.script`.
- [ ] Only one pending `JumpLoc` exists (`ScriptCompiler.cpp:381`); test nested `if`/`else` and loop-with-`else` cases needing two unresolved jumps at once.

### Value-model aliasing
- [ ] `IArrayGet` on `GV_LIST` when `Var == Dst` deletes the item, copies it, then `DeleteObj(t)` (`Instructions.h:888-893`). Test `l[l[0]] = l`, self-assignment, and mutation of a list/hashtable while it is the assignment target.
- [ ] Test custom-type aliasing (`GV_CUSTOM`) where `Dst` points into `Var->Value.Custom.Data` of the same instance.
- [ ] Test `GV_STRING` index reads with out-of-range/negative indices (`Instructions.h:920-938`).

### Argument-pointer lifetime
- [ ] `LScriptArguments` is `LArray<LVariant*>` (`Variant.h:468`) holding raw pointers into `Locals`. Test a host function that keeps args while a nested script call grows `Locals`, and a callback path (`ScriptingPriv.h:447`, which creates a second `LVirtualMachine`) that shares state.
- [ ] Test `ArgsOut` (`ScriptVM.cpp:1171`) when the caller's `LScriptArguments` entries point into a frame that is popped by `IRet`.

### Debugger
- [ ] `LVirtualMachine::BreakPoint(const char *File, int Line, bool)` is a stub returning `false` (`ScriptVM.cpp:1227`), and `BreakExecution()` returns `false` (`ScriptVM.cpp:1216`). Confirm whether these are unimplemented or intentionally no-ops.
- [ ] `BreakPts` is keyed by address only (`ScriptVM.cpp:1232`); test two `LCompiledCode` instances in one VM sharing the same bytecode offset.
- [ ] Only 10 `DebugInfo()` call sites exist for 44 instruction cases; find opcodes emitted without debug mapping, then check that `OnException`/`AddrToSourceRef` reports the wrong source line for them.
- [ ] Test `RunStepLine`/`RunStepOut` across host calls (`ON_EXCEPTION`, `Instructions.h:972`).

### Strict aliasing
- [ ] `LScriptPtr` is a union used to both write and read the same buffer (`u8`/`u16`/`u32`/`i32`/`r`/`fn`); build with `-O2 -fstrict-aliasing` and check for miscompared instruction reads. `CheckParam(RetVar->Type == ReturnValue->Type)`-style comparisons on union-aliased memory are the risk point.

### Coverage gaps
- [ ] Enumerate opcodes from the `ScriptingPriv.h` macro table and mark which have no test script; currently 14 scripts in `test/ScriptingUnitTests/Scripts`.
- [ ] Add tests for: forward function calls resolved by `Fixups` (`ScriptCompiler.cpp:3543`), calls to undefined functions, arg-count mismatch, `struct` method frame size, `extern`/FFI dispatch, and `#define` handling.

### Reference differential
- [ ] Implement a small tree-walking interpreter over the same `Node` semantics in Python, and fuzz random scripts against it with value-level comparison. This finds semantic bugs that exit-status-only tests cannot.

## Findings from investigation so far

### Harness
- `Test.py` runs the executable in its own directory, so `LgiScript.lr8` resolves without the resource dialog (`src/common/Resource/LgiRes.cpp:410`). `LGISCRIPT` overrides the executable path, and `LGISCRIPT_GOLDEN_DIR` can point to locally regenerated goldens without committing them.
- `Test.py` now runs scripts from temp copies, compares generated `*.asm` output against golden `*.asm` files, compares normalized golden `*.out` values, and checks guard output from `LGISCRIPT_GUARD`.
- Current normalized golden run passes all scripts against `/tmp/kilo/goldens/Scripts`, with `DateTime` skipped as dynamic/environment-dependent output.
- Normalization covers dynamic or environment-dependent output: `CurScript:` paths, harness script paths, object pointer addresses, harness directory listings, `Read file got` byte counts, and skipped `DateTime` output.
- Sanitized runs need `-nch`: the crash-handler path search in `LApp` aborts under ASan (see below).
- Strings include files and dynamic script hosts are supported: the harness copies `resources/` beside temp scripts, `CurrentScript()` reports the compiled script filename through the active VM, and custom `New("type", count)` allocates from compiled custom-type definitions.

### Resolved
- `CheckParam(Dst != Src)` in `IRef` rejected `a = a` while `a += a` through `IAdd` was allowed. Fixed: runtime self-assignment is treated as a no-op copy, and the compiler's `LAssert(Cur != Value)` was removed. `SelfAssign.script` covers both.
- `Asm1`, `Asm2`, `Asm3`, `Asm4`, and `AsmN` could leave unresolved `LVarRef` values with `Index = -1` in bytecode. Fixed by adding `AllocNull()` guards before emitting refs.
- `Resolve()` had no bounds guard against `SCOPE_MAX`, negative `Index`, or unset scopes. Fixed by `ResolveOperand()`, `SafeRef()`, `End`, and per-instruction `Complete` propagation.
- `Run()` and `Decompile()` only bounded `c.u8` at the top of the instruction loop. Fixed by `CheckOperand(n)` so truncated operand reads report `Operand read past end of bytecode` and exit before the cursor advances past `e`.
- The `ICallMethod` argument loop had a dead `CheckParam(Arg[i] != NULL)` site. Fixed by removing the dead loop `CheckParam`; instruction-level operand failures now exit the whole instruction through `Complete`.
- `IUnaryPlus` had no executable case. Fixed by adding the case in `Instructions.h`. `UnaryPlus.script` exercises int, double, and zero unary plus through `Test.py`.
- `IJumpZero` could advance `c.u8` even when the conditional jump was not taken. Fixed by making the jump advance only inside the `if (!Exp->CastInt32())` branch and bounds-checking the target with `CheckJump(Jmp)`.
- `Test.py` now uses normalized golden output values for environment-dependent lines. It ignores script paths in `CurScript:` lines, harness file paths, dynamic object pointers, harness directory listings, byte-count output, and skips `DateTime` as dynamic output.
- ASan startup finding resolved by hardening path/array alias handling: `LArray::operator=` now rejects direct self-assignment, and `Path::operator+=` snapshots `a` before appending. `-nch` and normal crash-handler startup both pass an ASan-only smoke run. The exact heap-use-after-free from `src/linux/Lgi/App.cpp:422` did not reproduce in the clean ASan build; retain the alias hardening and Path regression test as a defensive fix.
- Fixed UBSan misaligned bytecode fields: bytecode compilation, fix-ups, VM execution, decompilation, and GType member access now use `memcpy`-based `LScriptRead`/`LScriptWrite` helpers instead of dereferencing `LVarRef*`, `LFunc*`, `int32*`, `uint32_t*`, or `double*` at potentially unaligned offsets. ASan+UBSan runs of `ExpressionTest` and `FunctionScope` pass with `-nch`.
- Fixed: `IJumpZero` accepts a zero jump delta. An empty `if` body has no bytecode after the conditional jump field, so zero means continue at the next instruction. This is now covered by `EmptyControlBodies.script`.
- Fixed: `IRet` checks known, non-null, non-register caller slots before copying the returned value, avoiding checks against untyped outputs and reused temporary registers. `ReturnTypeMismatch.script` verifies that a double return into an int-typed slot raises an execution error.

### Implemented fixes and current harness status
- `Instructions.h` now has instruction-level guard macros: `CheckOperand(n)` for operand reads, `CheckJump(Delta)` for jump targets, `Complete` for propagating operand failures out of the whole instruction, `SafeRef()` for safe ref reads, and bounds-safe `LScriptRef(n)`.
- `ScriptVM.cpp` has `End`, `InvalidRef`, `SafeRef`, `ResolveOperand()`, and scope/index guards. `Resolve()` is an expression in `VM_EXECUTE` that calls `ResolveOperand(..., Complete)`, while `VM_DECOMP` uses statement-based `CheckOperand()` and `SafeRef()`.
- `ScriptCompiler.cpp` prevents invalid `LVarRef` values from reaching bytecode through `AllocNull()`, propagates sub-expression failure, and allows self assignment as a no-op copy.
- `ScriptingPriv.h` makes `LVarRef::GetStr()` bounds-safe and returns `BadScope` for out-of-range scopes.
- `include/lgi/common/Scripting.h` exposes `GetByteCode()` so the test harness can corrupt compiled bytecode for guard tests.
- `test/ScriptingUnitTests/src/Main.cpp` adds `--guards`, running:
  - truncated bytecode after opcode, expected `Operand read past end of bytecode`
  - invalid `LVarRef` scope, expected `Resolve: reference scope out of range`
  - invalid `LVarRef` index, expected `Resolve: reference index out of range`
- `Test.py` compares normalized `*.asm` and `*.out` goldens, checks guard output, and supports `LGISCRIPT_GOLDEN_DIR` for locally generated goldens. Goldens are intentionally not committed.
- `Test.py` guard checks require a non-`_DEBUG` `LGISCRIPT_GUARD` binary when `LGISCRIPT` is a Debug binary, because the Debug decomp path writes guard messages into generated `.asm` files instead of stdout.
- Current local parity command:
  ```sh
  LGISCRIPT=/tmp/kilo/build-debug/test/ScriptingUnitTests/LgiScript \
  LGISCRIPT_GUARD=/home/matthew/code/lgi/trunk/build/test/ScriptingUnitTests/LgiScript \
  LGISCRIPT_GOLDEN_DIR=/tmp/kilo/goldens/Scripts \
  python3 test/ScriptingUnitTests/Test.py
  ```
- Current regression scripts:
  - `SelfAssign.script`: self assignment and self add.
  - `UnaryPlus.script`: executable `IUnaryPlus` case for int, double, and zero.
  - `ReturnTypeMismatch.script`: double return into int-typed slot raises an execution error.
