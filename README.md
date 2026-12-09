# ucode-ts

Honest security test suite for the OpenWrt **ucode** interpreter
([jow-/ucode](https://github.com/jow-/ucode)) — the JS-like language behind
fw4, rpcd-mod-ucode, LuCI and the WiFi/nl80211 scripts — built on the
[Test Environment](https://github.com/interpretica-io/test-environment) (TE).

The suite was written from a hunt, not from a CVE list: the ucode sources were
read and hammered under ASan+UBSan, a generative program fuzzer was run, three
real bugs were found, and the suite regresses exactly those plus the hardening
that was found already in place.

Fixes for all three live on a public fork,
[interpretica-io/ucode](https://github.com/interpretica-io/ucode), on two
branches by defect class: `fix/recursion-depth-limits` (the two CWE-674
stack-overflow bugs) and `fix/shift-count-mask` (the CWE-758 shift bug).

## Findings regressed

Two are **uncontrolled recursion** (CWE-674) — a recursive routine with no
depth bound, driven past the C stack — and one is **undefined behaviour**
(CWE-758) in the shift operators, found by the fuzzer.

- **F-COMPILE-RECUR** — compiling deeply nested *source* overflows the
  recursive-descent parser / lexer, before a single statement runs. Sinks:
  `compiler.c` `uc_compiler_compile_paren` and the array-literal /
  destructuring path, `lexer.c` `uc_lexer_next_token` (chained unary), the
  ternary path. Vector: anything that compiles attacker-influenced ucode
  (rpcd-mod-ucode evaluating an expression, `-e` / template evaluation).
- **F-VALUE-RECUR** — printing, `%J`-serialising, comparing, sorting or
  *freeing* a deeply nested runtime *value* overflows. Sinks: `types.c`
  `ucv_to_stringbuf_formatted` and `ucv_free` ↔ `ucv_put_value`. The free path
  overflows at scope exit even if the value is never printed.
- **F-SHIFT-UB** — a bitwise shift with a negative exponent (or a negative
  operand with a large exponent) is undefined behaviour in `uc_vm_value_bitop`
  (`vm.c:1944`/`1948`): the signed branch shifts without masking the count,
  while the unsigned branch already masks `% 64`. Found by the generative
  fuzzer (`fuzz/fuzz_generated`); lower severity (a garbage value, not a
  crash). CWE-758.

The two recursion bugs are proven on the **release** binary (a genuine
`SIGSEGV`, not a sanitiser artefact) and attributed on the **ASan** binary (a
symbolised `stack-overflow` naming the sink). There is no nesting-depth limit
anywhere in the parser or the value routines; the shift UB is caught by UBSan.

## Controls asserted (hardening already present)

A clean result is only meaningful next to its control, so the suite also
asserts what ucode *does* defend, and fails if any regresses:

- reference **cycle** detection (`push(a,a); %J` terminates);
- the **sort-reentrancy** immutability guard (a comparator that mutates the
  array it sorts is stopped with "array value is immutable");
- the **json-c parse-depth cap** (`json()` of a deeply nested *string* is
  rejected — which is why the remote-JSON vector is closed);
- **struct** short-buffer and bad-format validation.

## Layout

```
ucode-ts/
  lib/ucode_ts.{c,h}   context, run-under-tapi_job (release + ASan), crash /
                       sanitiser oracle, nested-source + fuzz generators, charts
  tools/build.sh       idempotent ucode build + generator staging
  tools/ucode_gen.py   nested-source generator (array/paren/unary/ternary/...)
  tools/ucode_fuzz_gen.py  seeded random-program generator (bounded nesting)
  compile/             F-COMPILE-RECUR: per-construct reproduction,
                       crash-depth-vs-stack threshold chart, non-nesting controls
  runtime/             F-VALUE-RECUR reproduction + hardening controls;
                       runtime_shift_ub (F-SHIFT-UB positive regression)
  fuzz/                fuzz_edge (hand corpus) + fuzz_generated (the group that
                       found F-SHIFT-UB)
  docs/                domain, requirements, cybersecurity assessment, decisions
```

## Running

Expects TE cloned as a sibling and the ucode source on the agent at
`~/aob/ucode-src` (override with `UCODE_TS_SRC_DIR`):

```bash
git clone https://github.com/interpretica-io/test-environment ../test-environment
./scripts/run.sh guess --cfg=localhost
./scripts/html-log.sh        # charts: crash-depth thresholds, reproduction, controls
```

## Oracle

ucode is a batch program, so the oracle is the process outcome. A memory bug is
a signal death on the release binary and/or a sanitiser report on the ASan
binary. A ucode-level exception (exit 254: "Type error", "Syntax error", …) is
**not** a finding — it is the interpreter correctly rejecting bad input, and
several controls assert exactly that.

The crash-reproduction tests are **positive regressions**: while a finding is
open, reproducing the crash is the expected, passing result; when a depth limit
lands upstream the input is rejected cleanly, the test stops reproducing and
fails — the signal to mark the finding fixed.
