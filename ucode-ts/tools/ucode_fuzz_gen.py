#!/usr/bin/env python3
# Copyright (C) 2025-2026 Interpretica Unipessoal Lda
#
# Generative ucode program fuzzer.  Emits a batch of deterministic, seeded,
# randomly-structured ucode programs that exercise the builtins, operators,
# literals and (bounded) nesting of the language, so the ASan+UBSan interpreter
# is driven over far more of the input space than a hand-written corpus can.
#
# Nesting is deliberately BOUNDED (small) so the generator hunts for NEW memory
# errors rather than re-triggering the known unbounded-recursion findings
# (F-COMPILE-RECUR / F-VALUE-RECUR), which have their own dedicated groups.
#
#   ucode_fuzz_gen.py <seed> <count> <outdir>
#
# writes <outdir>/prog_00000.uc .. with one program each.  Deterministic in
# (seed, index): a crash is reproducible by re-running the exact file.
import os
import random
import sys

# Builtins that take data and are cheap to call; mixed arities on purpose so the
# interpreter sees too few / too many / wrong-typed arguments.
BUILTINS = [
    "print", "sprintf", "length", "substr", "index", "rindex", "split",
    "replace", "json", "uc", "lc", "chr", "ord", "hex", "int", "abs", "sqrt",
    "sort", "reverse", "keys", "values", "push", "pop", "shift", "unshift",
    "exists", "type", "uchr", "trim", "ltrim", "rtrim", "join", "min", "max",
    "map", "filter", "b64enc", "b64dec", "hexenc", "hexdec", "iptoarr",
    "arrtoip", "wildcard", "regexp", "match",
]

# Nasty scalar literals: boundary ints, floats, NaN/Inf-ish, odd strings.
SCALARS = [
    "0", "1", "-1", "255", "256", "-128", "127", "65536", "2147483647",
    "2147483648", "-2147483648", "4294967295", "4294967296",
    "9223372036854775807", "0x7fffffffffffffff", "0xdeadbeef", "0",
    "1e308", "1e-308", "3.14159", "-0.0", "(1/0)", "(0/0)", "(-1/0)",
    "\"\"", "\"a\"", "\"\\x00\"", "\"\\u0000\"", "\"\\uffff\"",
    "\"%s%d%J%n\"", "\"\\\\\"", "\"\\n\\t\\r\"", "\"aaaaaaaaaa\"",
    "true", "false", "null",
    "'abc'", "'%*d'", "'(a+)+$'", "'[unterminated'",
]

SPRINTF_FMTS = [
    "\"%d\"", "\"%i\"", "\"%u\"", "\"%x\"", "\"%o\"", "\"%c\"", "\"%s\"",
    "\"%J\"", "\"%f\"", "\"%e\"", "\"%g\"", "\"%%\"", "\"%10.5d\"",
    "\"%-20s\"", "\"%+d\"", "\"% d\"", "\"%#x\"", "\"%200d\"", "\"%.200f\"",
    "\"%4294967297d\"", "\"%1$d\"", "\"%hhd\"", "\"%\"",
]

BINOPS = ["+", "-", "*", "/", "%", "&", "|", "^", "<<", ">>", "&&", "||",
          "==", "!=", "<", ">", "<=", ">=", "<<", "in"]
UNOPS = ["!", "-", "~", "+"]


def rnd_scalar(r):
    return r.choice(SCALARS)


def rnd_expr(r, depth):
    """A bounded random expression.  depth caps nesting (default small)."""
    if depth <= 0 or r.random() < 0.35:
        return rnd_scalar(r)
    k = r.randint(0, 6)
    if k == 0:  # array literal (bounded width/depth)
        n = r.randint(0, 4)
        return "[" + ",".join(rnd_expr(r, depth - 1) for _ in range(n)) + "]"
    if k == 1:  # object literal
        n = r.randint(0, 3)
        return "{" + ",".join("k%d:%s" % (i, rnd_expr(r, depth - 1))
                              for i in range(n)) + "}"
    if k == 2:  # binary op
        return "(%s%s%s)" % (rnd_expr(r, depth - 1), r.choice(BINOPS),
                             rnd_expr(r, depth - 1))
    if k == 3:  # unary op
        return "(%s%s)" % (r.choice(UNOPS), rnd_expr(r, depth - 1))
    if k == 4:  # ternary
        return "(%s?%s:%s)" % (rnd_expr(r, depth - 1), rnd_expr(r, depth - 1),
                               rnd_expr(r, depth - 1))
    if k == 5:  # builtin call with random args
        b = r.choice(BUILTINS)
        argc = r.randint(0, 4)
        if b == "sprintf" and argc > 0:
            args = [r.choice(SPRINTF_FMTS)] + \
                   [rnd_expr(r, depth - 1) for _ in range(argc - 1)]
        else:
            args = [rnd_expr(r, depth - 1) for _ in range(argc)]
        return "%s(%s)" % (b, ",".join(args))
    # index / member access on a fresh literal
    base = rnd_expr(r, depth - 1)
    if r.random() < 0.5:
        return "(%s)[%s]" % (base, rnd_expr(r, depth - 1))
    return "(%s).k0" % base


def rnd_stmt(r):
    depth = r.randint(1, 4)
    k = r.randint(0, 5)
    if k == 0:
        return "let v%d=%s;" % (r.randint(0, 9), rnd_expr(r, depth))
    if k == 1:
        return "print(%s);" % rnd_expr(r, depth)
    if k == 2:
        return "printf(%s,%s);" % (r.choice(SPRINTF_FMTS), rnd_expr(r, depth))
    if k == 3:  # bounded loop doing work
        n = r.randint(0, 8)
        return "for(let i=0;i<%d;i++){ %s }" % (n, rnd_stmt(r))
    if k == 4:  # struct pack/unpack with random format + data
        fmt = r.choice(["\"b\"", "\"I\"", "\">I\"", "\"10s\"", "\"p\"",
                        "\"0c\"", "\"*\"", "\"q\"", "\"f\"", "\"d\""])
        return ("import { pack, unpack } from \"struct\"; "
                "print(unpack(%s, %s));" % (fmt, rnd_scalar(r)))
    return "%s;" % rnd_expr(r, depth)


def gen_program(r):
    n = r.randint(1, 8)
    return "\n".join(rnd_stmt(r) for _ in range(n)) + "\n"


def main():
    if len(sys.argv) != 4:
        raise SystemExit("usage: ucode_fuzz_gen.py <seed> <count> <outdir>")
    seed = int(sys.argv[1])
    count = int(sys.argv[2])
    outdir = sys.argv[3]
    os.makedirs(outdir, exist_ok=True)
    for i in range(count):
        r = random.Random((seed * 1000003) ^ i)
        with open(os.path.join(outdir, "prog_%05d.uc" % i), "w") as f:
            f.write(gen_program(r))


if __name__ == "__main__":
    main()
