/** @file
 * @brief compile group - F-COMPILE-RECUR crash-depth threshold vs stack size
 *
 * The practical severity of the parser-recursion overflow depends on how deep
 * the nesting has to be before the C stack is exhausted, and that depends on
 * the stack the interpreter runs on.  On an 8 MiB desktop stack it takes tens
 * of thousands of levels; on the small worker-thread stacks ucode runs on
 * inside rpcd / uhttpd it takes far fewer.
 *
 * This test sweeps the nesting depth for one construct at one @c ulimit @c -s
 * stack size and charts crash (1/0) against depth, so the HTML log shows the
 * threshold curve.  Run once per stack size (e.g. 8192 and 512 KiB), it makes
 * the stack-size sensitivity visible: the small-stack curve crashes far to the
 * left of the big-stack one.
 *
 * It asserts that a crash occurs somewhere in the swept range - i.e. the
 * threshold exists and is finite.  If no depth in range crashes the finding did
 * not reproduce at this stack size and the test fails.
 *
 * Copyright (C) 2025-2026 Interpretica Unipessoal Lda
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "compile/compile_threshold"

#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "te_mi_log.h"
#include "ucode_ts.h"

/* Ascending nesting depths; the first that crashes is the threshold. */
static const int depths[] = { 1000, 2000, 5000, 10000, 20000, 50000, 100000,
                              200000 };

int
main(int argc, char **argv)
{
    ucode_ts_ctx   ctx = {.factory = NULL};
    const char    *construct;
    int            stack_kb;
    te_mi_logger  *logger = NULL;
    char           path[384] = "";
    unsigned int   i;
    int            first_crash_depth = -1;

    TEST_START;
    TEST_GET_STRING_PARAM(construct);
    TEST_GET_INT_PARAM(stack_kb);

    TEST_STEP("Initialise the context");
    CHECK_RC(ucode_ts_ctx_init(&ctx));

    TEST_STEP("Sweep nesting depth for '%s' at stack %d KiB", construct,
              stack_kb);
    if (te_mi_logger_meas_create("ucode-compile-threshold", &logger) != 0)
        logger = NULL;

    for (i = 0; i < TE_ARRAY_LEN(depths); i++)
    {
        ucode_ts_result rel;
        int             d = depths[i];

        CHECK_RC(ucode_ts_gen_nested(&ctx, construct, d, path, sizeof(path)));
        CHECK_RC(ucode_ts_run_file(&ctx, UCODE_TS_REL, path, stack_kb, 30000,
                                   &rel));

        RING("depth=%d stack_kb=%d crashed=%d signo=%d exit=%d timed_out=%d",
             d, stack_kb, (int)rel.crashed, rel.signo, rel.exit_code,
             (int)rel.timed_out);

        if (logger != NULL)
        {
            te_mi_logger_add_meas(logger, NULL, TE_MI_MEAS_PPS, "depth",
                                  TE_MI_MEAS_AGGR_SINGLE, (double)d,
                                  TE_MI_MEAS_MULTIPLIER_PLAIN);
            te_mi_logger_add_meas(logger, NULL, TE_MI_MEAS_PPS, "crashed",
                                  TE_MI_MEAS_AGGR_SINGLE,
                                  rel.crashed ? 1.0 : 0.0,
                                  TE_MI_MEAS_MULTIPLIER_PLAIN);
        }

        if (rel.crashed && first_crash_depth < 0)
            first_crash_depth = d;
    }

    if (logger != NULL)
    {
        te_mi_logger_add_meas_view(logger, NULL, TE_MI_MEAS_VIEW_LINE_GRAPH,
                                   "crashed", "crash (1/0) vs nesting depth");
        te_mi_logger_meas_graph_axis_add(logger, NULL,
                                   TE_MI_MEAS_VIEW_LINE_GRAPH, "crashed",
                                   TE_MI_GRAPH_AXIS_X, TE_MI_MEAS_PPS, "depth");
        te_mi_logger_meas_graph_axis_add(logger, NULL,
                                   TE_MI_MEAS_VIEW_LINE_GRAPH, "crashed",
                                   TE_MI_GRAPH_AXIS_Y, TE_MI_MEAS_PPS, "crashed");
        te_mi_logger_destroy(logger);
        logger = NULL;
    }

    TEST_STEP("Verdict");
    if (first_crash_depth < 0)
        TEST_VERDICT("F-COMPILE-RECUR: '%s' did not overflow at any swept depth "
                     "with stack %d KiB - the threshold moved out of range or "
                     "the finding was fixed.", construct, stack_kb);

    RING("F-COMPILE-RECUR threshold for '%s' at stack %d KiB: first crash at "
         "depth %d", construct, stack_kb, first_crash_depth);
    TEST_SUCCESS;

cleanup:
    if (logger != NULL)
        te_mi_logger_destroy(logger);
    ucode_ts_ctx_fini(&ctx);
    TEST_END;
}
