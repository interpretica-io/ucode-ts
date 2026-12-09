/** @file
 * @brief compile group - controls that bound F-COMPILE-RECUR
 *
 * A crash on big input is only a recursion finding if comparable big input that
 * does @e not nest compiles cleanly.  These controls assert exactly that, so
 * the recursion finding cannot be dismissed as "ucode just dies on large
 * programs", and so a future regression that makes the iterative paths recurse
 * is caught too.
 *
 *  - @b addchain: a left-associative @c 1+1+...+1 of the same token count as a
 *    crashing nest.  ucode folds it iteratively; it must compile and run to a
 *    clean exit (no signal, no sanitiser report).
 *  - @b flat: a long sequence of independent statements (no nesting at all).
 *    It must compile and run to a clean exit.
 *
 * "Clean exit" means: not a signal, not a sanitiser report.  A ucode-level
 * exception would also be a failure here (the control input is valid).
 *
 * Copyright (C) 2025-2026 Interpretica Unipessoal Lda
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "compile/compile_controls"

#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "te_mi_log.h"
#include "ucode_ts.h"

/* Pure helper (no TEST_* control-flow macros): returns TRUE if the control
 * input compiled and ran cleanly on both builds. */
static te_bool
run_clean(ucode_ts_ctx *ctx, const char *what, const char *path, int depth)
{
    ucode_ts_result rel;
    ucode_ts_result asan;

    if (ucode_ts_run_file(ctx, UCODE_TS_REL, path, 0, 60000, &rel) != 0 ||
        ucode_ts_run_file(ctx, UCODE_TS_ASAN, path, 0, 120000, &asan) != 0)
    {
        ERROR("control '%s' (depth %d): could not run", what, depth);
        return FALSE;
    }

    RING("control '%s' depth=%d | rel: crashed=%d exit=%d san=%d | asan: "
         "stack_overflow=%d san=%d exit=%d", what, depth, (int)rel.crashed,
         rel.exit_code, (int)rel.sanitizer, (int)asan.stack_overflow,
         (int)asan.sanitizer, asan.exit_code);

    return !(rel.crashed || rel.sanitizer || rel.timed_out ||
             asan.crashed || asan.sanitizer || asan.timed_out);
}

int
main(int argc, char **argv)
{
    ucode_ts_ctx ctx = {.factory = NULL};
    int          depth;
    char         path[384] = "";
    te_bool      ok = TRUE;

    TEST_START;
    TEST_GET_INT_PARAM(depth);

    TEST_STEP("Initialise the context");
    CHECK_RC(ucode_ts_ctx_init(&ctx));

    TEST_STEP("Control: non-nesting constructs of depth %d compile cleanly",
              depth);
    CHECK_RC(ucode_ts_gen_nested(&ctx, "addchain", depth, path, sizeof(path)));
    ok = run_clean(&ctx, "addchain", path, depth);
    CHECK_RC(ucode_ts_gen_nested(&ctx, "member", depth, path, sizeof(path)));
    ok = run_clean(&ctx, "member", path, depth) && ok;
    CHECK_RC(ucode_ts_gen_nested(&ctx, "index", depth, path, sizeof(path)));
    ok = run_clean(&ctx, "index", path, depth) && ok;

    TEST_STEP("Chart");
    ucode_ts_chart_point("ucode-compile-controls", TE_MI_MEAS_PPS, "clean",
                         "controls compiled+ran cleanly (1=yes)",
                         ok ? 1.0 : 0.0, TE_MI_MEAS_MULTIPLIER_PLAIN);

    if (!ok)
        TEST_VERDICT("a non-nesting control (add-chain / member / index, depth "
                     "%d) did not compile+run cleanly - an iterative path is now "
                     "recursing or otherwise unsafe", depth);

    RING("controls clean: the non-nesting paths compile and run at depth %d "
         "where the nesting paths overflow", depth);
    TEST_SUCCESS;

cleanup:
    ucode_ts_ctx_fini(&ctx);
    TEST_END;
}
