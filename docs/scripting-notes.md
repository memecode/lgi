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
- [ ] Change `Test.py` to compare per-script expected values instead of only process exit status (current harness only prints OK/FAILED).
- [ ] Add a debug-only guard in `Resolve()`: validate `Scope < SCOPE_MAX` and `Index >= 0` before dereferencing. Today `CheckParam` is the only protection and only exists on some opcodes.

### Instruction-consumption parity
- [x] Write a checker that compares, for each opcode, the bytes consumed by `VM_DECOMP` against the emitted size from `Asm0`–`AsmN` (`1`, `1+4`, `1+8`, `1+12`, `1+4n`), plus opcode-specific extra operands (`u8` type byte for `ICast`, `i32` for jumps, `fn` for `ICallMethod`, `u32`+`u16` for `ICallScript`). This is the highest-value automated test: any case where execute and decompile read different amounts is a latent memory bug.
- [x] Verify the decompiler cursor never leaves `Code->ByteCode` for a truncated/zero-length function body. Static check: `Run()` and `Decompile()` bound only at the top of the loop (`while (c.u8 < e)`); an instruction whose operands extend past `e` can read past the end when bytecode is truncated mid-instruction. A zero-length body is safe because `ByteCode[0]` on an empty array returns the static `empty` element and the loop does not run.

### Negative-index aliasing
- [ ] `LVarRef::Empty()` sets `Index = -1`, and `Array.h` `operator[]` treats negative index as "from the end" (`-1` = last element). Confirm whether any emission path can push a ref without `AllocNull()`/`Valid()` — that would silently read/write the last variable in the scope instead of failing.
- [ ] Test expression trees that force `AllocNull` on a scope with no variables created.

### CheckParam control flow
- [x] `CheckParam` expands to `break` (`ScriptVM.cpp:32`). Audit every `CheckParam` inside a loop — `Instructions.h:679` in the `ICallMethod` argument loop breaks the `for`, not the instruction, so the call continues with incomplete args. Enumerated 33 `CheckParam` sites in `Instructions.h`; the only loop-enclosed site is `Instructions.h:679`, inside `for (int i=0; i<Args; i++) Arg[i] = Resolve(); CheckParam(Arg[i] != NULL);`. If it fired, `ICallMethod` would call the host method with the args resolved so far. In practice `Resolve()` returns `&Scope[...][...]`, and `Array.h` `operator[]` returns a valid address or `static empty`, so `Arg[i]` cannot be NULL; this check is effectively dead.
- [x] `CheckParam(Dst != Src)` (`Instructions.h:119`) rejects self-operand arithmetic; confirm intended semantics for `a += a`. Confirmed: `CheckParam(Dst != Src)` applies to `IRef`, not arithmetic `IAdd`; `a += a` executes successfully with `10`.
- [x] `CheckParam(RetVar->Type == ReturnValue->Type)` (`Instructions.h:820`) is strict type equality on return — test numeric/bool/string returns into differently typed slots to see whether implicit conversion should be allowed. Confirmed: the assignment happens before `CheckParam`, so a `double` return into an int-typed slot is accepted silently.

### Limits and truncation
- [ ] Frame size and arg count are `uint16` (`LocalScope.Length()` cast in `ScriptCompiler.cpp:3037/3039`, `*p.u16++`); test functions with >65535 locals/args for silent truncation.
- [ ] Register limit is `MAX_REGISTER` 16; test expression trees exceeding it and confirm the compiler error is not a runtime failure.
- [x] `IJump`/`IJumpZero` do `CheckParam(Jmp != 0)` (`Instructions.h:138/158`), but the compiler patch computes `Code->ByteCode.Length() - (JumpLoc + 4)`, which can be 0 for an empty body. Test empty `if`/`while` bodies. (Confirmed: empty `if` fails at execute; empty `while` does not.)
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
- `Test.py` runs the executable in its own directory, so `LgiScript.lr8` resolves without the resource dialog (`src/common/Resource/LgiRes.cpp:410`). `LGISCRIPT` overrides the executable path.
- `Test.py` now runs scripts from temp copies, compares generated `*.asm` output against `Scripts/*.asm`, and compares deterministic golden values from `Scripts/*.out`.
- Current harness baseline: `BitwiseOps`, `ExpressionTest`, `ExternTest`, `FunctionScope`, `LValue Test`, `NumericOps`, and `Object` pass. `Minus` prints `4` but fails because it does not explicitly `return true`; `Test` prints `aaxx` twice but also fails as a top-level value test unless `Main()` returns true and the top level returns that value. `CustomType`, `DateTime`, `FileSystem`, `Strings`, and `System` are skipped as dynamic/environment-dependent value outputs.
- Sanitized runs need `-nch`: the crash-handler path search in `LApp` aborts under ASan (see below).
- Current Linux baseline is not clean: `Strings.script` cannot compile on this harness because `#include "../Resources/resdefs.h"` resolves to a case-sensitive missing `Resources` directory. `FileSystem.script` and `System.script` fail at `CurrentScript()` host calls; `CustomType.script` emits custom-member deref warnings and returns false.

### Confirmed defects
- Fixed UBSan misaligned bytecode fields: bytecode compilation, fix-ups, VM execution, decompilation, and GType member access now use `memcpy`-based `LScriptRead`/`LScriptWrite` helpers instead of dereferencing `LVarRef*`, `LFunc*`, `int32*`, `uint32_t*`, or `double*` at potentially unaligned offsets. ASan+UBSan runs of `ExpressionTest` and `FunctionScope` pass with `-nch`.
- Empty `if` body produces a zero jump delta and fails at execution with `Exception: Jmp != 0` (`Instructions.h:158`). Empty `while` bodies do not, so the patch asymmetry is real for `if`.
- `CheckParam(RetVar->Type == ReturnValue->Type)` (`Instructions.h:820`) is dead in execute: `*RetVar = *ReturnValue` runs first, so the types always match after the assignment. A `double` return into an int-typed slot is accepted silently.
- `CheckParam(Dst != Src)` (`Instructions.h:119`) only covers `IRef`; `a += a` compiles through `IAdd` and is not checked (`a += a` executes with no error).
- `Asm1`/`Asm2` do not call `AllocNull`, so an unresolved `LVarRef` can reach bytecode with `Index = -1`, which `Array.h` `operator[]` maps to the last element of the scope.
- `Resolve()` (`Instructions.h:13`) has no bounds guard. `Scope[...]` is not validated against `SCOPE_MAX`, and `Array.h` `operator[]` maps negative `Index` to the end of the scope (`-1` = last element). The runtime guard is only present on some opcodes through `CheckParam`.
- `Run()` and `Decompile()` only bound `c.u8` at the top of the instruction loop (`while (c.u8 < e)`). If a saved/serialized bytecode block is truncated mid-instruction, operand reads can overrun `Code->ByteCode`. A zero-length body is safe because `ByteCode[0]` on an empty array returns `static empty` and the loop does not run.
- `CheckParam` control-flow audit: `Instructions.h` has 33 `CheckParam` sites, and only `Instructions.h:679` is inside an enclosing loop (`ICallMethod` args). There it expands to `break` out of the `for` loop, not the instruction. The condition is effectively dead because `Resolve()` returns an address, not `NULL`; but if a future `Resolve()` variant returned `NULL`, `ICallMethod` would call the method with partial args.
- `IUnaryPlus` is present in `ScriptingPriv.h` and tokenizes `+` as `OpUnaryPlus` (`ScriptingPriv.h:322`), but `ScriptCompiler.cpp` has no unary-plus expression rule. Running `/tmp/kilo/probes/p8_unary_plus.script` reports `No operator found in expression 'var.a'` at compile time, so the commented `// case IUnaryPlus:` in `Instructions.h` is unreachable via source and not an observed runtime unknown-instruction path.
- Existing `Scripts/*.asm` golden decompiler files currently match generated output when scripts are run from temp copies. Generated `.asm` files appear next to scripts for successful runs. `Strings.script` is the exception because `#include "../Resources/resdefs.h"` resolves to the case-sensitive missing `Resources` directory on this Linux harness. `Minus.script` and `Test.script` currently fail as harness tests because they do not explicitly `return true`, not because the emitted/decompiled instructions mismatch.

### Resolved
- ASan startup finding resolved by hardening path/array alias handling: `LArray::operator=` now rejects direct self-assignment, and `Path::operator+=` snapshots `a` before appending. `-nch` and normal crash-handler startup both pass an ASan-only smoke run. The exact heap-use-after-free from `src/linux/Lgi/App.cpp:422` did not reproduce in the clean ASan build; retain the alias hardening and Path regression test as a defensive fix.
