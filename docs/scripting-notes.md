# Scripting in Lgi

The design below is derived from:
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
- `ScriptingUnitTests` (`Test.py` + `Scripts`) should be used to verify the assumptions above against actual execution, especially scope resolution, frame handling, and host dispatch.

## Bug investigation TODO

Open items only. Completed work is in [Resolved](#resolved). Line references were checked against the source on 2026-12-09 and will drift; symbol names are the stable reference.

### Negative-index aliasing
- [ ] Test expression trees that force `AllocNull` on a scope with no variables created. The remaining concern is broader fuzz coverage, not the confirmed emission path.

### Limits and truncation
- [ ] Frame size and arg count are `uint16` (`(uint16)LocalScope.Length()` cast in `ScriptCompiler.cpp:3072`; `(uint16)n.Args.Length()` casts at `ScriptCompiler.cpp:1613` and `1734`; `*p.u16++`); test functions with >65535 locals/args for silent truncation.
- [ ] Register limit is `MAX_REGISTER` 16; test expression trees exceeding it and confirm the compiler error is not a runtime failure.
- [ ] Only one pending `JumpLoc` exists (`ScriptCompiler.cpp:381`); test nested `if`/`else` and loop-with-`else` cases needing two unresolved jumps at once.

### Value-model aliasing
- [ ] `IArrayGet` on `GV_LIST` when `Var == Dst` (`case IArrayGet` in `Instructions.h`, around line 1042). The item was copied with `*Var = *t`, which shares list storage, and then `DeleteObj(t)` released that list. Fix applied by detaching a `GV_LIST` item before `DeleteObj`. Still to do: reproduce with a script that reaches the `Var == Dst` path, and test `l[l[0]] = l`, self-assignment, and mutation of a list/hashtable while it is the assignment target.
- [ ] Test custom-type aliasing (`GV_CUSTOM`) where `Dst` points into `Var->Value.Custom.Data` of the same instance.
- [ ] Test `GV_STRING` index reads with out-of-range/negative indices (in the `IArrayGet` case, `Instructions.h`).

### Argument-pointer lifetime
- [ ] `LScriptArguments` is `LArray<LVariant*>` (`Variant.h:468`) holding raw pointers into `Locals`. Test a host function that keeps args while a nested script call grows `Locals`, and the `LVirtualMachine(LVirtualMachine *vm)` constructor (`ScriptingPriv.h:477`) to confirm what state a second VM shares with the first.
- [ ] Test `ArgsOut` (`ScriptVM.cpp:1229`, `ArgsOutput`) when the caller's `LScriptArguments` entries point into a frame that is popped by `IRet`.

### Debugger
- [ ] `LVirtualMachine::BreakPoint(const char *File, int Line, bool Add)` is a stub returning `false` (`ScriptVM.cpp:1285`), and `BreakExecution()` returns `false` (`ScriptVM.cpp:1274`). Confirm whether these are unimplemented or intentionally no-ops.
- [ ] `BreakPts` is an `LArray<ssize_t>` keyed by address only (`ScriptVM.cpp:516`); test two `LCompiledCode` instances in one VM sharing the same bytecode offset.
- [ ] `Instructions.h` has 26 `AddrToSourceRef` call sites for 45 `case I...` labels. Find opcodes emitted without source mapping, then check whether `OnException`/`AddrToSourceRef` reports the wrong source line for them.
- [ ] Test `RunStepLine`/`RunStepOut` across host calls (`ON_EXCEPTION` uses in `Instructions.h`).

### Strict aliasing
- [ ] `LScriptPtr` is a union used to both write and read the same buffer (`u8`/`u16`/`u32`/`i32`/`r`/`fn`); build with `-O2 -fstrict-aliasing` and check for miscompared instruction reads. `CheckParam(RetVar->Type == ReturnValue->Type)`-style comparisons on union-aliased memory are the risk point.

### Coverage gaps
- [ ] Enumerate opcodes from the `ScriptingPriv.h` macro table and mark which have no test script; currently 18 scripts in `test/ScriptingUnitTests/Scripts`.
- [ ] Add tests for: forward function calls resolved by `Fixups` (`ScriptCompiler.cpp:3580`), calls to undefined functions, arg-count mismatch, `struct` method frame size, `extern`/FFI dispatch, and `#define` handling.

### Reference differential
- [ ] Implement a small tree-walking interpreter over the same `Node` semantics in Python, and fuzz random scripts against it with value-level comparison. This finds semantic bugs that exit-status-only tests cannot.

## Resolved

Fixed items, grouped by area. Harness and regression-script status is in [Test harness status](#test-harness-status).

### Test harness
- `Test.py` compares per-script expected values instead of only exit status: generated `*.asm` against golden `*.asm`, normalized golden `*.out` values, and guard output. It runs scripts from temp copies.
- Normalization ignores environment-dependent output: `CurScript:` paths, harness script paths, object pointer addresses, harness directory listings, `Read file got` byte counts, and `DateTime` output (skipped).
- Sanitized runs need `-nch`: the crash-handler path search in `LApp` aborts under ASan.

### Bytecode and operand guards
- `Resolve()` had no bounds guard against `SCOPE_MAX`, negative `Index`, or unset scopes. Added `ResolveOperand()`, `SafeRef()`, `End`, and per-instruction `Complete` propagation. Guard messages: `Resolve: operand past end of bytecode`, `Resolve: reference scope out of range`, `Resolve: reference index out of range`.
- `Run()` and `Decompile()` only bounded `c.u8` at the top of the loop. Added `CheckOperand(n)`, so truncated operands report `Operand read past end of bytecode` and exit before the cursor passes `e`.
- Bytes consumed by `VM_DECOMP` now match the size emitted by `Asm0`–`AsmN` (`1`, `1+4`, `1+8`, `1+12`, `1+4n`) plus opcode-specific operands (`u8` for `ICast`, `i32` for jumps, `fn` for `ICallMethod`, `u32`+`u16` for `ICallScript`). Implemented as operand guards rather than a standalone checker.
- Jump deltas are bounds-checked before modifying `c.u8` via `CheckJump(Delta)`. `IJump`/`IJumpZero` check target bounds before applying the delta.
- `IJumpZero` advances only when the jump is taken, and accepts a zero delta: an empty `if` body has no bytecode after the jump field, so zero means continue. Covered by `EmptyControlBodies.script`, which also covers empty `while` bodies.

### Negative-index aliasing
- `Asm1`–`AsmN` now call `AllocNull()` when a `LVarRef` is invalid, so confirmed emission paths no longer write `Index = -1` into bytecode.

### Control flow and assignment
- `CheckParam` expands to `break` (`ScriptVM.cpp:32`), so it cannot exit an argument loop. The dead `CheckParam(Arg[i] != NULL)` in the `ICallMethod` argument loop was removed; operand failures now exit the whole instruction via `Complete` and `CheckOperand()`.
- `CheckParam(Dst != Src)` in `IRef` rejected `a = a` while `a += a` was allowed. Self-assignment is now a no-op copy and the compiler's `LAssert(Cur != Value)` was removed. Covered by `SelfAssign.script`.
- `IRet` checks the caller's known, non-null, non-register return slot before copying. Register destinations and null values remain dynamic. Covered by `ReturnTypeMismatch.script`.

### Opcodes and memory
- `IUnaryPlus` had no executable case; added in `Instructions.h`. Covered by `UnaryPlus.script`.
- UBSan misaligned bytecode fields: bytecode compilation, fix-ups, VM execution, decompilation, and GType member access now use `memcpy`-based `LScriptRead`/`LScriptWrite` helpers instead of dereferencing `LVarRef*`, `LFunc*`, `int32*`, `uint32_t*`, or `double*` at unaligned offsets. ASan+UBSan runs of `ExpressionTest` and `FunctionScope` pass with `-nch`.
- ASan startup: `LArray::operator=` rejects direct self-assignment (`Array.h:268`), and `Path::operator+=` copies its argument before appending (`File.h:551`). The heap-use-after-free cited at `src/linux/Lgi/App.cpp:422` did not reproduce in the clean ASan build; the alias hardening is kept as a defensive fix.

### Implementation summary
- `Instructions.h`: guard macros `CheckOperand(n)`, `CheckJump(Delta)`, `Complete`, `SafeRef()`, and bounds-safe `LScriptRef(n)`.
- `ScriptVM.cpp`: `End`, `InvalidRef`, `SafeRef`, `ResolveOperand()`, and scope/index guards. `Resolve()` in `VM_EXECUTE` calls `ResolveOperand(..., Complete)`; `VM_DECOMP` uses `CheckOperand()` and `SafeRef()`.
- `ScriptCompiler.cpp`: `AllocNull()` keeps invalid `LVarRef` values out of bytecode, sub-expression failure propagates, and self-assignment is allowed.
- `ScriptingPriv.h`: `LVarRef::GetStr()` is bounds-safe and returns `BadScope` for out-of-range scopes.
- `include/lgi/common/Scripting.h`: exposes `GetByteCode()` so the harness can corrupt bytecode for guard tests.
- `test/ScriptingUnitTests/src/Main.cpp`: `--guards` runs truncated bytecode, invalid scope, and invalid index cases.

## Test harness status

- The last recorded normalized golden run passed all scripts against a locally generated golden directory, with `DateTime` skipped. It was not re-run for this update.
- Goldens are not committed. `LGISCRIPT_GOLDEN_DIR` points to a local golden directory, and `LGISCRIPT` overrides the executable path. `Test.py` runs the executable from its own directory so `LgiScript.lr8` resolves (`src/common/Resource/LgiRes.cpp:409`).
- Guard checks require a non-`_DEBUG` `LGISCRIPT_GUARD` binary when `LGISCRIPT` is a Debug binary, because the Debug decomp path writes guard messages into generated `.asm` files instead of stdout.
- Dynamic script hosts are supported: the harness copies `resources/` beside temp scripts, `CurrentScript()` reports the compiled script filename through the active VM, and custom `New("type", count)` allocates from compiled custom-type definitions.
- Parity command (replace the placeholders with local paths; `LGISCRIPT_GUARD` defaults to `build/test/ScriptingUnitTests/LgiScript` under the repo root):
  ```sh
  LGISCRIPT=<debug-build>/test/ScriptingUnitTests/LgiScript \
  LGISCRIPT_GUARD=<release-build>/test/ScriptingUnitTests/LgiScript \
  LGISCRIPT_GOLDEN_DIR=<golden-dir> \
  python3 test/ScriptingUnitTests/Test.py
  ```
- Regression scripts:
  - `SelfAssign.script`: self assignment and self add.
  - `UnaryPlus.script`: executable `IUnaryPlus` case for int, double, and zero.
  - `ReturnTypeMismatch.script`: double return into int-typed slot raises an execution error.
