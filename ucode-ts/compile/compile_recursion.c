/** @file
 * @brief compile group - F-COMPILE-RECUR: parser/lexer stack overflow
 *
 * ucode's parser is a recursive-descent compiler and its lexer recurses for
 * some token shapes; neither bounds the nesting depth.  A source document with
 * deeply nested constructs therefore overflows the C stack @e while being
 * compiled - before a single statement runs.  This matters because ucode is
 * compiled from attacker-influenceable text in several OpenWrt paths
 * (rpcd-mod-ucode evaluating an expression, template/`-e` evaluation).
 *
 * This test is a POSITIVE regression: the finding is open, so overflowing the
 * compiler @e is the expected, passing outcome.
 *
 *  - the @b release binary must die from a signal (a genuine SIGSEGV, not a
 *    sanitiser artefact);
 *  - the @b ASan binary must report @c AddressSanitizer: @c stack-overflow,
 *    which names the exact recursion sink (compiler.c / lexer.c) as evidence.
 *
 * When ucode gains a nesting-depth limit, the compiler rejects the input with
 * a clean "nesting too deep" exception instead of crashing, this test stops
 * reproducing and FAILS - the signal to flip the regression to "fixed".
 *
 * The @c addchain construct (a left-associative @c 1+1+...+1) is deliberately
 * NOT run here: it is parsed iteratively and does not overflow; it is the
 * control exercised by @ref compile_controls.
 *
 * Copyright (C) 2025-2026 Interpretica Unipessoal Lda
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "compile/compile_recursion"

#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "te_mi_log.h"
#include "ucode_ts.h"

int
main(int argc, char **argv)
{
    ucode_ts_ctx     ctx = {.factory = NULL};
    const char      *construct;
    int              depth;
    int              stack_kb;
    char             path[384] = "";
    ucode_ts_result  rel;
    ucode_ts_result  asan;
    te_bool          rel_crash;
    te_bool          asan_overflow;

    TEST_START;
    TEST_GET_STRING_PARAM(construct);
    TEST_GET_INT_PARAM(depth);
    TEST_GET_INT_PARAM(stack_kb);

    TEST_STEP("Initialise the context");
    CHECK_RC(ucode_ts_ctx_init(&ctx));

    TEST_STEP("Generate a %s-nested source of depth %d", construct, depth);
    CHECK_RC(ucode_ts_gen_nested(&ctx, construct, depth, path, sizeof(path)));

    TEST_STEP("Compile it with the release binary (expect a real SIGSEGV)");
    CHECK_RC(ucode_ts_run_file(&ctx, UCODE_TS_REL, path, stack_kb, 30000, &rel));

    TEST_STEP("Compile it with the ASan binary (expect a stack-overflow report)");
    CHECK_RC(ucode_ts_run_file(&ctx, UCODE_TS_ASAN, path, stack_kb, 60000, &asan));

    rel_crash = rel.crashed;
    asan_overflow = asan.stack_overflow;

    TEST_STEP("Chart the reproduction");
    ucode_ts_chart_point("ucode-compile-recursion", TE_MI_MEAS_PPS,
                         "reproduced",
                         "F-COMPILE-RECUR reproduced (1=crash on both builds)",
                         (rel_crash && asan_overflow) ? 1.0 : 0.0,
                         TE_MI_MEAS_MULTIPLIER_PLAIN);

    RING("construct=%s depth=%d stack_kb=%d | rel: crashed=%d signo=%d exit=%d "
         "timed_out=%d | asan: stack_overflow=%d sanitizer=%d",
         construct, depth, stack_kb, (int)rel.crashed, rel.signo, rel.exit_code,
         (int)rel.timed_out, (int)asan.stack_overflow, (int)asan.sanitizer);
    if (asan.evidence[0] != '\0')
        RING("asan evidence: %s", asan.evidence);

    TEST_STEP("Verdict (positive regression: a crash here is the proof)");
    if (!rel_crash)
    {
        if (rel.timed_out)
            TEST_VERDICT("%s/%d: the release build did not crash within the "
                         "timeout (hang, not overflow?) - investigate",
                         construct, depth);
        TEST_VERDICT("F-COMPILE-RECUR did NOT reproduce for %s depth %d: the "
                     "release build did not SIGSEGV (exit %d). The parser may "
                     "have gained a depth limit - revisit the finding.",
                     construct, depth, rel.exit_code);
    }
    if (!asan_overflow)
        TEST_VERDICT("F-COMPILE-RECUR: the release build crashed on %s depth %d "
                     "but the ASan build did not report a stack-overflow "
                     "(sanitizer=%d) - attribution is incomplete, investigate.",
                     construct, depth, (int)asan.sanitizer);

    RING("F-COMPILE-RECUR confirmed for %s depth %d: release SIGSEGV (signo %d) "
         "+ ASan stack-overflow", construct, depth, rel.signo);
    TEST_SUCCESS;

cleanup:
    ucode_ts_ctx_fini(&ctx);
    TEST_END;
}
