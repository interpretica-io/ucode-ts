# ucode-ts — requirements

## Functional / robustness requirements under test
R1  Compiling a source document must not crash the interpreter, however deeply
    the source nests. (Violated: F-COMPILE-RECUR.)
R2  Operating on a runtime value (print, %J, compare, sort, free) must not crash
    the interpreter, however deeply the value nests. (Violated: F-VALUE-RECUR.)
R3  Reference cycles in a value must be handled, not loop/crash. (Holds.)
R4  A comparator that mutates the array being sorted must not corrupt memory.
    (Holds: array marked immutable during sort.)
R5  Parsing an untrusted JSON string must not overflow the parser. (Holds:
    json-c depth cap ~32.)
R6  struct pack/unpack of malformed formats / short buffers must validate, not
    read/write out of bounds. (Holds.)
R7  The sprintf/printf format parser must not overflow its scratch buffer or
    mis-size output for abusive width/precision/conversions. (Holds.)
R8  Arbitrary generated programs must not provoke a memory error (only ucode
    exceptions). (Hunted by the generative fuzzer.)

## Evidence required
- Each violation reproduced on the release binary (signal death) AND the ASan
  binary (sanitiser report naming the sink). Both must agree.
- Each "holds" assertion carries a known-bad control or a concrete abusive
  input, so a clean result is not vacuous.
- Numeric results charted (MI line-graphs): reproduction, crash-depth vs stack
  size, control pass counts, fuzz hit counts.

## Profiles
Default (localhost): one Test Agent, release + ASan ucode built on the agent.
No hardware, no kernel probe, no elevated privilege required.

## Acceptance
A full run completes GREEN with the positive-regression pattern: the two
findings reproduce (PASS while open), every control holds, and the edge +
generative fuzz groups report zero memory hits.
