# ucode-ts — design decisions

## D1. Drive the real `ucode` binary over tapi_job, not a native-RPC libucode probe

The internal-create-ts skill prefers driving a C library under test by linking
it into the Test Agent and exposing its functions as RPCs (a structured result
beats parsed tool output). For ucode we deliberately take the documented
pragmatic fallback — running the real `ucode` binary via `tapi_job` — for a
reason specific to the findings:

- both findings manifest as **process death** (a stack overflow → `SIGSEGV`, or
  an ASan `stack-overflow` abort). A native RPC call into `uc_compile` /
  `uc_vm_execute` that overflows the stack would take the **Test Agent's RPC
  server process** down with it, not a child — losing the agent and the run.
  Running the interpreter as a child isolates the crash: the oracle is the
  child's exit status (`tapi_job` gives it structured: exited(code) vs
  signalled(signo)), which is exactly the signal we need.
- the product's real entry points *are* the `ucode` CLI and embedded
  evaluators that compile a source and run it; driving that binary is the
  faithful reproduction, not a lab contrivance.
- the main-thread **stack size** is part of the finding (how shallow the
  nesting must be to crash depends on it). Running a child lets us set
  `ulimit -s` per run and chart the sensitivity; an in-process RPC cannot.

The oracle is still structured (exit status + a sanitiser-text scan of captured
output), not scraped human output, so the hard rule — tests assert on TE/tsf
results, not on parsed tool chatter — holds.

## D2. Release build + ASan build, both run

A stack overflow under ASan could be dismissed as a sanitiser artefact. Each
reproduction therefore runs the **release** binary (a genuine `SIGSEGV` is the
honest proof) and the **ASan** binary (a symbolised `stack-overflow` names the
sink for attribution). A finding is confirmed only when both agree.

## D3. Positive regression (crash == PASS while the finding is open)

The crash-reproduction tests pass when they reproduce the crash. The TRC
carries them as PASSED. When a depth limit lands upstream, the input is
rejected cleanly, the test stops reproducing and fails — the intended signal to
revisit and close the finding. This mirrors the dnsmasq-ts arch-reality model.

## D4. Small stack + small input for the super-linear literal constructs

The array/object *literal* compile paths are super-linear in file size, so on a
large stack they are slow to reach the overflow depth. The per-construct
reproduction uses a small stack (512 KiB) and a modest depth (8000) so the
overflow is shallow and fast for every construct uniformly; the separate
threshold test charts the depth-vs-stack curve on realistic stacks.
