# ucode-ts — domain assessment

## What the DUT is
OpenWrt **ucode** (github.com/jow-/ucode): a small embeddable interpreter for a
JavaScript-like language, written in C. Core (`libucode`): lexer, recursive-
descent compiler to bytecode, a stack VM, a reference-counted value system
(`ucv_*`), and a set of builtins (`lib.c`) plus loadable modules (`lib/`:
struct, fs, math, digest, json via json-c, and the OpenWrt-specific uci/ubus/
nl80211/rtnl/socket/…).

## How it is used in OpenWrt
- **fw4** — the firewall ruleset generator is ucode; it reads UCI config.
- **rpcd-mod-ucode** — exposes ucode scripts over ubus/rpcd; can evaluate
  expressions.
- **LuCI** — parts of the web UI run ucode templates.
- **WiFi / nl80211 / hostapd glue**, DHCP/odhcpd scripting, service scripts.

## How it is reached / trust model
ucode mostly runs **trusted** scripts shipped with the firmware. The
security-relevant surface is where **untrusted data or text** reaches it:
1. a script that **compiles attacker-influenced source** (`-e`, a template, an
   expression evaluated by rpcd-mod-ucode) — reaches the lexer/compiler;
2. a script that **parses untrusted data** via modules — `json()` (json-c),
   `struct.unpack` of bytes from a socket/file, the netlink/rtnl/nl80211 message
   parsers;
3. a script that **processes untrusted values** it built — print/serialise/
   compare/sort/free of structures whose shape follows the input.

## Driving it under TE
ucode is a batch program: compile, run, exit. It is driven as the real `ucode`
binary over `tapi_job` (see docs/decisions.md D1), under a release build (honest
SIGSEGV) and an ASan+UBSan build (symbolised report). The oracle is the process
outcome; the main-thread stack size is controllable per run to model the small
worker-thread stacks ucode runs on inside rpcd/uhttpd.
