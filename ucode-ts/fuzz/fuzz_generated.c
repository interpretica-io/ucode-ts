/** @file
 * @brief fuzz group - generative program fuzzer
 *
 * A hand-written corpus (@ref fuzz_edge) only covers the corners someone
 * thought of.  This test drives the ASan+UBSan interpreter with a batch of
 * seeded, randomly-structured ucode programs produced by @c ucode_fuzz_gen.py:
 * random statements built from the builtins, operators, boundary literals and
 * bounded nesting of the language.  Nesting is deliberately shallow so the
 * fuzzer hunts for NEW memory errors rather than re-triggering the known
 * unbounded-recursion findings, which have their own groups.
 *
 * Oracle: a signal death or a sanitiser report on any generated program is a
 * finding; the offending program is deterministic in (seed, index) so it can be
 * replayed from the exact file.  A ucode-level exception is expected and fine -
 * most random programs are rejected.
 *
 * Copyright (C) 2025-2026 Interpretica Unipessoal Lda
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "fuzz/fuzz_generated"

#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "te_mi_log.h"
#include "te_string.h"
#include "ucode_ts.h"

int
main(int argc, char **argv)
{
    ucode_ts_ctx ctx = {.factory = NULL};
    int          seed;
    int          count;
    char         dir[320] = "";
    char         path[384];
    int          i;
    unsigned int hits = 0;
    unsigned int timeouts = 0;
    unsigned int exceptions = 0;
    unsigned int known = 0;

    TEST_START;
    TEST_GET_INT_PARAM(seed);
    TEST_GET_INT_PARAM(count);

    TEST_STEP("Initialise the context");
    CHECK_RC(ucode_ts_ctx_init(&ctx));

    TEST_STEP("Generate %d seeded random programs (seed %d)", count, seed);
    CHECK_RC(ucode_ts_fuzz_gen(&ctx, seed, count, dir, sizeof(dir)));

    TEST_STEP("Run each generated program on the ASan+UBSan binary");
    for (i = 0; i < count; i++)
    {
        ucode_ts_result res;

        te_snprintf(path, sizeof(path), "%s/prog_%05d.uc", dir, i);
        CHECK_RC(ucode_ts_run_file(&ctx, UCODE_TS_ASAN, path, 0, 8000, &res));

        /* F-SHIFT-UB is a separately-tracked known finding (see
         * runtime_shift_ub); UBSan's recoverable shift-exponent diagnostic must
         * not fail this hunt for NEW bugs. It is also what makes cross-job
         * output attribution here unreliable, so it is filtered by content. */
        if (res.sanitizer && !res.crashed &&
            strstr(res.evidence, "shift exponent") != NULL)
        {
            known++;
        }
        else if (res.crashed || res.sanitizer)
        {
            hits++;
            ERROR("MEMORY-SAFETY HIT on generated program %s: crashed=%d "
                  "signo=%d sanitizer=%d stack_overflow=%d", path,
                  (int)res.crashed, res.signo, (int)res.sanitizer,
                  (int)res.stack_overflow);
            if (res.evidence[0] != '\0')
                ERROR("  evidence: %s", res.evidence);
        }
        else if (res.timed_out)
            timeouts++;
        else if (res.exit_code != 0)
            exceptions++;
    }

    TEST_STEP("Chart");
    ucode_ts_chart_point("ucode-fuzz-generated", TE_MI_MEAS_PPS, "memory_hits",
                         "memory-safety hits in generated programs (expect 0)",
                         (double)hits, TE_MI_MEAS_MULTIPLIER_PLAIN);

    RING("generated fuzz: seed=%d count=%d | %u NEW memory-safety hit(s), "
         "%u known F-SHIFT-UB, %u timeout(s), %u ucode-exception(s) (expected)",
         seed, count, hits, known, timeouts, exceptions);

    TEST_STEP("Verdict (a hit is a NEW finding)");
    if (hits > 0)
        TEST_VERDICT("%u generated program(s) provoked a memory error in ucode "
                     "- a new memory-safety finding; the exact program files are "
                     "named in the ERROR lines above and are reproducible by "
                     "(seed=%d, index)", hits, seed);

    RING("clean-space holds under generative fuzzing: %d random programs, no "
         "memory error", count);
    TEST_SUCCESS;

cleanup:
    ucode_ts_ctx_fini(&ctx);
    TEST_END;
}
