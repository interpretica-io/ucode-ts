# ucode-ts — status

**GREEN 28/28** (passed-as-expected; localhost cfg, single local Test Agent).

Target: OpenWrt ucode (jow-/ucode, HEAD 9c39f4cb). Driven as the real `ucode`
binary over tapi_job: release build (honest SIGSEGV) + ASan+UBSan build
(symbolised stack-overflow). Source + builds on the agent at ~/aob/ucode-src.

## Groups

- **compile** (F-COMPILE-RECUR, parser/lexer recursion on untrusted source)
  - compile_recursion ×6 constructs (array, paren, unary, ternary, object,
    call) — each SIGSEGV on release + ASan stack-overflow, depth 8000 @ 512 KiB.
  - compile_threshold ×2 stacks — crash-depth curve; first crash 50000 @ 8 MiB,
    5000 @ 512 KiB (stack-size sensitivity chart).
  - compile_controls — non-nesting constructs (left-assoc add-chain, member
    and index postfix chains) compile+run cleanly (bounds the finding to
    nesting, not size).
- **runtime** (F-VALUE-RECUR, value recursion)
  - runtime_recursion ×5 ops (print, json, compare, sort, free) — each SIGSEGV
    on release + ASan stack-overflow, depth 500000.
  - runtime_controls — cycle detection, sort-reentrancy immutability, json-c
    depth cap, struct validation: all hold.
  - runtime_shift_ub — F-SHIFT-UB positive regression: out-of-range bitwise
    shifts (negative exponent; negative operand with a large exponent) flagged
    by UBSan at vm.c:1944/1948.
- **fuzz**
  - fuzz_edge — 47-snippet hand corpus on ASan+UBSan: 0 memory hits.
  - fuzz_generated — 3 seeds x 200 seeded random programs on ASan+UBSan: 0 NEW
    memory hits (the known F-SHIFT-UB is filtered). This group FOUND F-SHIFT-UB.

## Charts (MI line-graphs in the HTML log)

- compile_recursion / runtime_recursion: "reproduced" (1 per iteration).
- compile_threshold: crash(1/0) vs nesting depth, one curve per stack size.
- compile_controls / runtime_controls / fuzz_edge: clean / controls_ok / hits.

## Findings: see FINDINGS.md

- F-COMPILE-RECUR, F-VALUE-RECUR — CWE-674 uncontrolled recursion (SIGSEGV).
- F-SHIFT-UB — CWE-758 undefined behaviour in bitwise shift (found by fuzzer).

## Published

- Suite: **interpretica-io/ucode-ts** (public).
- Fixes: **interpretica-io/ucode** (public fork of jow-/ucode), two branches by
  defect class — `fix/recursion-depth-limits` (parser depth bound + value
  traversal depth bound, CWE-674) and `fix/shift-count-mask` (shift masking,
  CWE-758). Validated: ucode's own custom suite
  stays 270/271 (one pre-existing unrelated failure), all three bugs defused,
  no regression.
- Not done: any upstream report/PR to jow-/ucode (separate decision).
- Arch-reality (QEMU) not applicable — recursion is architecture-independent.
