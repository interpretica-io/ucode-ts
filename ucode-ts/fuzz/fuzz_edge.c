/** @file
 * @brief fuzz group - broad edge-case corpus (clean-space regression)
 *
 * The two recursion findings live next to a large surface that, when hammered,
 * turned out to be hardened: the sprintf/printf format parser, struct
 * pack/unpack size arithmetic, string/regex/json builtins, number and escape
 * lexing.  An honest suite records that negative space so it cannot silently
 * rot: every snippet below is a corner the hunt probed and found safe, and each
 * must stay safe.
 *
 * Each snippet is run on the ASan+UBSan binary (which also catches the
 * undefined-behaviour corners the release build would silently absorb).  A
 * ucode-level exception is fine - these inputs are meant to be rejected.  A
 * sanitiser report or a signal death is a finding and fails the test.
 *
 * This is the opposite polarity to the compile/runtime groups: here a crash is
 * a NEW bug, not a reproduction.
 *
 * Copyright (C) 2025-2026 Interpretica Unipessoal Lda
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "fuzz/fuzz_edge"

#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "te_mi_log.h"
#include "ucode_ts.h"

/* Corner inputs that must be handled without a memory error.  Grouped by the
 * subsystem they probe. */
static const char *const corpus[] = {
    /* sprintf/printf format parser (lib.c uc_printf_common) */
    "print(sprintf(\"%d\"))",
    "print(sprintf(\"%200000d\", 1))",
    "print(sprintf(\"%.100000f\", 1.5))",
    "print(sprintf(\"%\"))",
    "print(sprintf(\"%n\", 1))",
    "print(sprintf(\"%4294967297d\", 1))",   /* width accumulator wraps uint32 */
    "print(sprintf(\"%c\", 2000000000))",
    "print(sprintf(\"%c\", -1))",
    "print(sprintf(\"%+ #0-30.20d\", 1))",
    "print(sprintf(\"%.100000J\", []))",
    "print(sprintf(\"%d%d%d%d%d\", 1))",
    "print(sprintf(\"%1$d\", 1))",
    /* struct pack/unpack (lib/struct.c) */
    "import { unpack } from \"struct\"; print(unpack(\"I\", \"\"))",
    "import { unpack } from \"struct\"; print(unpack(\"1000c\", \"ab\"))",
    "import { pack } from \"struct\"; print(pack(\"b\", 999999999999))",
    "import { pack } from \"struct\"; print(length(pack(\"0c\", 1)))",
    "import { pack } from \"struct\"; print(pack(\"@#%^\"))",
    "import { unpack } from \"struct\"; print(unpack(\"-1c\", \"abc\"))",
    "import { unpack } from \"struct\"; print(unpack(\">I\", \"a\"))",
    "import { unpack } from \"struct\"; print(unpack(\"p\", \"\\xff\"))",
    /* string builtins (lib.c) */
    "print(substr(\"abc\", -999999999, 999999999))",
    "print(substr(\"abc\", 2000000000, 2000000000))",
    "print(replace(\"aaa\", regexp(\"(a)\", \"g\"), \"\\\\9\\\\8\\\\1\"))",
    "print(length(split(\"abc\", \"\")))",
    "print(chr(2147483648))",
    "print(chr(-5))",
    "print(ord(\"\"))",
    "print(ord(\"abc\", 2000000000))",
    "print(hex(\"7fffffffffffffffff\"))",
    "print(int(\"999999999999999999999999\"))",
    "print(uchr(0xD800))",
    "print(uchr(0x110000))",
    "print(iptoarr(\"999.999.999.999\"))",
    "print(b64dec(\"!!!!\"))",
    "print(hexdec(\"abc\"))",
    /* json parser (lib.c) */
    "print(json(\"1e999999\"))",
    "print(json(\"{\\\"a\\\":\"))",
    "print(json(\"[1,2,3,]\"))",
    "print(json(\"\\\"\\\\ud800\\\"\"))",
    /* regex (uc_regexp) */
    "print(match(\"a\", regexp(\"[\")))",
    "print(match(\"aaaa\", regexp(\"(a)(a)(a)(a)(a)(a)(a)(a)(a)(a)\")))",
    "print(replace(\"abc\", regexp(\".\", \"g\"), function(m){ return m[9]; }))",
    /* numbers / lexer */
    "print(0x7fffffffffffffffffff)",
    "print(1e999)",
    "print(999999999999999999999999999999)",
    /* small-scale runtime abuse (not deep enough to overflow) */
    "let o={a:1,b:2,c:3}; for (k in o){ delete o[k]; } print(o)",
    "let a=[1,2,3]; print(splice(a, -2000000000, 2000000000))",
};

int
main(int argc, char **argv)
{
    ucode_ts_ctx ctx = {.factory = NULL};
    unsigned int i;
    unsigned int hits = 0;
    unsigned int timeouts = 0;

    TEST_START;

    TEST_STEP("Initialise the context");
    CHECK_RC(ucode_ts_ctx_init(&ctx));

    TEST_STEP("Run %u edge-case snippets on the ASan+UBSan binary",
              (unsigned)TE_ARRAY_LEN(corpus));
    for (i = 0; i < TE_ARRAY_LEN(corpus); i++)
    {
        ucode_ts_result res;

        CHECK_RC(ucode_ts_run_expr(&ctx, UCODE_TS_ASAN, corpus[i], 0, 15000,
                                   &res));

        if (res.timed_out)
        {
            timeouts++;
            WARN("snippet #%u timed out (possible algorithmic DoS, not a memory "
                 "error): %s", i, corpus[i]);
        }
        if (res.crashed || res.sanitizer)
        {
            hits++;
            ERROR("MEMORY-SAFETY HIT on snippet #%u: crashed=%d signo=%d "
                  "sanitizer=%d stack_overflow=%d", i, (int)res.crashed,
                  res.signo, (int)res.sanitizer, (int)res.stack_overflow);
            ERROR("  snippet: %s", corpus[i]);
            if (res.evidence[0] != '\0')
                ERROR("  evidence: %s", res.evidence);
        }
    }

    TEST_STEP("Chart");
    ucode_ts_chart_point("ucode-fuzz-edge", TE_MI_MEAS_PPS, "memory_hits",
                         "memory-safety hits in the edge corpus (expect 0)",
                         (double)hits, TE_MI_MEAS_MULTIPLIER_PLAIN);

    RING("edge corpus: %u snippets, %u memory-safety hit(s), %u timeout(s)",
         (unsigned)TE_ARRAY_LEN(corpus), hits, timeouts);

    TEST_STEP("Verdict (a hit here is a NEW finding)");
    if (hits > 0)
        TEST_VERDICT("%u edge snippet(s) provoked a memory error or crash in "
                     "ucode - a new memory-safety finding beyond the two known "
                     "recursion bugs; see the ERROR lines above", hits);

    RING("clean-space holds: all %u edge snippets handled without a memory "
         "error", (unsigned)TE_ARRAY_LEN(corpus));
    TEST_SUCCESS;

cleanup:
    ucode_ts_ctx_fini(&ctx);
    TEST_END;
}
