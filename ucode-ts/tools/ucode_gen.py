#!/usr/bin/env python3
# Copyright (C) 2025-2026 Interpretica Unipessoal Lda
# Generate a deeply nested ucode *source* file of a chosen shape, to exercise
# the recursive-descent parser / lexer (finding F-COMPILE-RECUR).  The shapes
# that recurse per nesting level overflow the C stack; the left-associative
# "addchain" is a control that is parsed iteratively and must NOT overflow.
import sys

def gen(construct, d):
    if construct == "array":
        return "[" * d + "]" * d                      # [[[ ... ]]]
    if construct == "paren":
        return "print(" + "(" * d + "1" + ")" * d + ");"
    if construct == "unary":
        return "print(" + "!" * d + "1);"
    if construct == "ternary":
        return "print(" + "1?2:" * d + "3);"
    if construct == "object":
        return "x=" + "{a:" * d + "1" + "}" * d + ";"
    if construct == "call":
        return "function f(x){return x;}\nprint(" + "f(" * d + "1" + ")" * d + ");"
    if construct == "addchain":                       # CONTROL: iterative
        return "print(" + "1+" * d + "1);"
    if construct == "member":                          # CONTROL: postfix, iterative
        return "let a={};\nprint(a" + ".k0" * d + ");"
    if construct == "index":                           # CONTROL: postfix, iterative
        return "let a=[];\nprint(a" + "[0]" * d + ");"
    raise SystemExit("unknown construct: %s" % construct)

def main():
    if len(sys.argv) != 4:
        raise SystemExit("usage: ucode_gen.py <construct> <depth> <outpath>")
    construct = sys.argv[1]
    depth = int(sys.argv[2])
    outpath = sys.argv[3]
    with open(outpath, "w") as f:
        f.write(gen(construct, depth))

if __name__ == "__main__":
    main()
