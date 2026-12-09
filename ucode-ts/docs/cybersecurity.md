# ucode-ts — cybersecurity assessment

## Assets
The integrity/availability of any OpenWrt service that embeds ucode: fw4
(firewall generation), rpcd-mod-ucode (ubus-exposed evaluation), LuCI
(web UI templates), WiFi/network glue.

## Threats considered
T1  Attacker-influenced **source** compiled by a service (rpcd-mod-ucode
    expression, template). → recursive-descent parser/lexer with no depth bound
    → stack exhaustion → crash/DoS of the hosting service. **Realised:
    F-COMPILE-RECUR.** CWE-674.
T2  Attacker-influenced **value** shape processed by a trusted script (serialise,
    compare, free). → recursive value routines with no depth bound → stack
    exhaustion. **Realised: F-VALUE-RECUR.** CWE-674. Sharpened by the small
    worker-thread stacks in rpcd/uhttpd (threshold charted vs ulimit -s).
T3  Untrusted **bytes/JSON** parsed via modules. → json() capped by json-c (T3
    closed for JSON); struct validated; deeper module parsers (rtnl/nl80211)
    need their libraries and are out of the default profile.
T4  Format-string / size-arithmetic abuse in builtins (sprintf, struct). →
    analysed and hammered; found safe (regressed by the fuzz groups).
T5  Unknown errors across the broad input space. → generative fuzzer with
    an ASan+UBSan oracle; bounded nesting so it hunts T5, not T1/T2.
    **Realised: F-SHIFT-UB** - out-of-range bitwise shift is undefined
    behaviour (CWE-758) in uc_vm_insn_bitop; now a tracked positive regression.

## Out of scope (default profile)
- Modules needing uci/ubus/ubox/nl-tiny (not linkable on the plain agent).
- Loading untrusted precompiled bytecode (a different trust model; the loader
  has length checks — noted for a future group).
- Algorithmic-DoS (super-linear literal compile, pathological regex): observed
  and logged as timeouts, not memory findings.

## Posture note
The findings are robustness/DoS (uncontrolled recursion), not memory
corruption; severity depends on the host service's stack size and whether it
compiles or processes attacker-influenced input. The suite makes both the crash
and its stack-size sensitivity explicit so the real exposure can be judged.
