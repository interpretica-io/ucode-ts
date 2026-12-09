# ucode-ts — findings

Target: OpenWrt **ucode** (github.com/jow-/ucode), HEAD `9c39f4cb`.
Method: read the sources, hammer the edges under ASan+UBSan, run a generative
program fuzzer, confirm every crash on a plain release build (a real `SIGSEGV`,
not a sanitiser artefact).

Three findings: two **CWE-674 Uncontrolled Recursion** (F-COMPILE-RECUR,
F-VALUE-RECUR) and one **CWE-758 Undefined Behaviour** (F-SHIFT-UB, found by the
fuzzer). The recursion pair: a recursive routine with no depth bound — ucode
handles reference *cycles*, but bounds nesting *depth* nowhere (`grep` for depth/nesting/limit in `compiler.c` / `lexer.c` /
`types.c` / `vm.c` finds only the unrelated `scope_depth` / `try_depth`).

---

## F-COMPILE-RECUR — parser/lexer stack overflow on nested source

Compiling deeply nested *source* overflows the C stack while the
recursive-descent compiler (and, for chained unary, the lexer) descends — before
any statement executes.

Sinks (from ASan backtraces):
- `compiler.c` `uc_compiler_compile_paren` — `((( … )))`
- `compiler.c` array-literal / `uc_compiler_compile_destructuring` path — `[[[ … ]]]`
- `lexer.c:1144` `uc_lexer_next_token` — chained unary `!!! … 1`
- the ternary path — `1?2:1?2: … 3`

Control / contrast: a left-associative `1+1+ … +1` of the same size is folded
iteratively and does **not** overflow — the crash is specific to nesting, not
input size.

Reproduction (release binary): a source of ≈8000 nested levels crashes with a
small (512 KiB) main-thread stack; ≈50000 crashes on a default 8 MiB stack.
The array/object *literal* paths are additionally super-linear in file size, so
on a large stack they are slow to reach the overflow depth — the suite
reproduces them with a small stack so the overflow is shallow and fast.

Vector: any path that compiles attacker-influenced ucode text —
rpcd-mod-ucode evaluating an expression, `-e` / template evaluation.

## F-VALUE-RECUR — value print/serialise/compare/free stack overflow

Printing, `%J`-serialising, comparing, sorting or **freeing** a deeply nested
runtime *value* overflows ucode's recursive value routines.

Sinks:
- `types.c:3137` `ucv_to_stringbuf_formatted` — print / `%J` / JSON serialise
- `types.c` `ucv_free` ↔ `ucv_put_value` — the reference-drop / free path; it
  overflows at scope exit even when the value is never printed, so a `try`/`catch`
  around the print does not help.

Reproduction (release binary): a value nested ≈500000 deep crashes on a default
stack via `print`, `printf("%J", …)`, `==`, `sort()` or plain scope-exit free.

Control: a self-referential value (`push(a,a)`) serialises without looping —
cycle detection works; it is unbounded depth that is unhandled.

## F-SHIFT-UB — undefined behaviour in the bitwise shift operators

Found by the **generative fuzzer** (`fuzz_generated`). `uc_vm_insn_bitop`
(`vm.c:1944` for `<<`, `vm.c:1948` for `>>`) shifts a 64-bit integer by a count
taken straight from a ucode expression, with no range check. A count that is
negative or ≥ 64 is **undefined behaviour** (CWE-758):

```
1 << -1            -> vm.c:1944 runtime error: shift exponent -1 is negative
1 >> -5            -> vm.c:1948 runtime error: shift exponent -5 is negative
255 >> -2147483648 -> runtime error: shift exponent -2147483648 is negative
-1 << 65           -> runtime error: shift exponent 65 is too large for 64-bit
```

The core of the finding is the **negative shift exponent**; a negative left
operand with a large exponent also trips the "too large" check. A *positive*
left-shift count >= 64 is masked to 6 bits on this target (`1 << 64` == 1), so
it is not flagged — only the cases above are genuine UB.

Vector: the shift amount is attacker-reachable wherever ucode evaluates an
expression over untrusted input. Severity is lower than the recursion findings
— on a release build the result is a compiler/arch-dependent garbage value, not
a crash — but it is genuine UB. Fix: mask the count (JS masks it; C requires
0..63) or raise an exception. Regressed as a positive regression by
`runtime/runtime_shift_ub`; the generative fuzzer filters this known diagnostic
so it keeps hunting for new bugs.

---

## Negative space (probed, found safe — regressed by the fuzz group)

- sprintf/printf format parser (`lib.c uc_printf_common`): the `sfmt` scratch
  buffer is exactly sized and every `snprintf` into it is bounded; width /
  precision accumulate in `uint32` and wrap harmlessly; `%J` precision handling
  is bounded. No overflow.
- struct `pack`/`unpack` (`lib/struct.c`): size arithmetic is overflow-checked
  in the first format pass; short buffers and bad formats raise type errors.
- regex, json parse, string builtins, number/escape lexing: corner inputs raise
  ucode exceptions, no memory error.
- json() parse depth is capped by json-c (~32), closing the remote-JSON vector.

## Suggested fix

A single nesting-depth counter, checked in the compiler's expression entry and
in the value serialise/free/compare recursion, raising a clean "nesting too
deep" exception past a sane limit (json-c uses 32; a few hundred is ample for
real ucode). When it lands, the positive-regression tests here flip to FAILED,
which is the signal to close the findings.
