/** @file
 * @brief runtime group - F-VALUE-RECUR: value print/free/compare overflow
 *
 * ucode's value routines recurse per nesting level with no depth bound: the
 * JSON/string serialiser (@c ucv_to_stringbuf_formatted), the reference-drop /
 * free path (@c ucv_free <-> @c ucv_put_value) and value comparison all walk a
 * nested array/object recursively.  A deeply nested runtime @e value therefore
 * overflows the C stack when it is printed, @c %J-serialised, compared, sorted
 * or simply freed at scope exit.  Note the free path overflows even if the
 * value is never printed - wrapping the print in a try/catch does not help.
 *
 * ucode DOES detect reference @e cycles (a self-referential value prints
 * without looping); it is unbounded @e depth that is the finding.  That control
 * is asserted by @ref runtime_controls.
 *
 * Positive regression, same contract as @ref compile_recursion: the release
 * build must SIGSEGV and the ASan build must report a stack-overflow (here in
 * types.c).
 *
 * Copyright (C) 2025-2026 Interpretica Unipessoal Lda
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "runtime/runtime_recursion"

#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "te_mi_log.h"
#include "te_string.h"
#include "ucode_ts.h"

/* Build a ucode one-liner that creates a value nested @p depth deep and then
 * applies operation @p op to it. */
static void
build_program(const char *op, int depth, te_string *prog)
{
    if (strcmp(op, "compare") == 0)
    {
        te_string_append(prog,
            "let a=[],b=[]; for(let i=0;i<%d;i++){ a=[a]; b=[b]; } "
            "print(a==b);", depth);
        return;
    }

    te_string_append(prog, "let a=[]; for(let i=0;i<%d;i++){ a=[a]; } ", depth);
    if (strcmp(op, "print") == 0)
        te_string_append(prog, "print(a);");
    else if (strcmp(op, "json") == 0)
        te_string_append(prog, "printf(\"%%J\", a);");
    else if (strcmp(op, "sort") == 0)
        te_string_append(prog, "sort([a,a]); print(1);");
    else /* "free": never touch the value; it is freed at scope exit */
        te_string_append(prog, "print(1);");
}

int
main(int argc, char **argv)
{
    ucode_ts_ctx     ctx = {.factory = NULL};
    const char      *op;
    int              depth;
    int              stack_kb;
    te_string        prog = TE_STRING_INIT;
    ucode_ts_result  rel;
    ucode_ts_result  asan;
    te_bool          rel_crash;
    te_bool          asan_overflow;

    TEST_START;
    TEST_GET_STRING_PARAM(op);
    TEST_GET_INT_PARAM(depth);
    TEST_GET_INT_PARAM(stack_kb);

    TEST_STEP("Initialise the context");
    CHECK_RC(ucode_ts_ctx_init(&ctx));

    TEST_STEP("Build the '%s' program nesting %d deep", op, depth);
    build_program(op, depth, &prog);

    TEST_STEP("Run on the release binary (expect a real SIGSEGV)");
    CHECK_RC(ucode_ts_run_expr(&ctx, UCODE_TS_REL, prog.ptr, stack_kb, 60000,
                               &rel));

    TEST_STEP("Run on the ASan binary (expect a stack-overflow in types.c)");
    CHECK_RC(ucode_ts_run_expr(&ctx, UCODE_TS_ASAN, prog.ptr, stack_kb, 120000,
                               &asan));

    rel_crash = rel.crashed;
    asan_overflow = asan.stack_overflow;

    TEST_STEP("Chart the reproduction");
    ucode_ts_chart_point("ucode-runtime-recursion", TE_MI_MEAS_PPS,
                         "reproduced",
                         "F-VALUE-RECUR reproduced (1=crash on both builds)",
                         (rel_crash && asan_overflow) ? 1.0 : 0.0,
                         TE_MI_MEAS_MULTIPLIER_PLAIN);

    RING("op=%s depth=%d stack_kb=%d | rel: crashed=%d signo=%d exit=%d "
         "timed_out=%d | asan: stack_overflow=%d sanitizer=%d",
         op, depth, stack_kb, (int)rel.crashed, rel.signo, rel.exit_code,
         (int)rel.timed_out, (int)asan.stack_overflow, (int)asan.sanitizer);
    if (asan.evidence[0] != '\0')
        RING("asan evidence: %s", asan.evidence);

    TEST_STEP("Verdict (positive regression)");
    if (!rel_crash)
    {
        if (rel.timed_out)
            TEST_VERDICT("op %s depth %d: the release build did not crash "
                         "within the timeout - investigate", op, depth);
        TEST_VERDICT("F-VALUE-RECUR did NOT reproduce for op %s depth %d: no "
                     "SIGSEGV (exit %d). A depth limit may have landed - "
                     "revisit.", op, depth, rel.exit_code);
    }
    if (!asan_overflow)
        TEST_VERDICT("F-VALUE-RECUR: release crashed on op %s depth %d but the "
                     "ASan build reported no stack-overflow (sanitizer=%d) - "
                     "attribution incomplete.", op, depth, (int)asan.sanitizer);

    RING("F-VALUE-RECUR confirmed for op %s depth %d", op, depth);
    TEST_SUCCESS;

cleanup:
    te_string_free(&prog);
    ucode_ts_ctx_fini(&ctx);
    TEST_END;
}
