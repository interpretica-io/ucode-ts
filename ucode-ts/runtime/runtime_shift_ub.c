/** @file
 * @brief runtime group - F-SHIFT-UB: undefined behaviour in the shift operators
 *
 * Found by the generative fuzzer (@ref fuzz_generated). ucode's bitwise shift
 * handler `uc_vm_insn_bitop` (vm.c:1944 for `<<`, vm.c:1948 for `>>`) shifts a
 * 64-bit integer by a count taken straight from a ucode expression, with no
 * range check. A count that is negative or >= 64 is **undefined behaviour** in
 * C (CWE-758); UBSan flags it:
 *
 *   1 << -1                 -> shift exponent -1 is negative
 *   1 >> -5                 -> shift exponent -5 is negative
 *   255 >> -2147483648      -> shift exponent -2147483648 is negative
 *   -1 << 65                -> shift exponent 65 is too large for 64-bit
 *
 * (A positive left-shift count >= 64 is masked to 6 bits on this target, as
 * `1 << 64` == 1, so only the negative-exponent cases and the negative-LHS
 * large-shift case are genuine UB; those are what this test asserts.)
 *
 * The shift amount is attacker-reachable wherever ucode evaluates an expression
 * over untrusted input. The result on a release build is a
 * compiler/architecture-dependent garbage value rather than a crash, so this is
 * lower severity than the recursion findings - but it is genuine UB and should
 * be masked (JS masks the count; C requires 0..63) or rejected.
 *
 * Positive regression: while the finding is open, each case reporting the UBSan
 * diagnostic is the expected, passing outcome. When ucode masks/validates the
 * shift count, the diagnostic stops, this test fails, and that is the signal to
 * close the finding.
 *
 * Copyright (C) 2025-2026 Interpretica Unipessoal Lda
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "runtime/runtime_shift_ub"

#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "te_mi_log.h"
#include "ucode_ts.h"

static const char *const cases[] = {
    "print(1 << -1);",
    "print(1 >> -5);",
    "print(255 >> -2147483648);",
    "print(-1 << 65);",
};

int
main(int argc, char **argv)
{
    ucode_ts_ctx ctx = {.factory = NULL};
    unsigned int i;
    unsigned int reported = 0;

    TEST_START;

    TEST_STEP("Initialise the context");
    CHECK_RC(ucode_ts_ctx_init(&ctx));

    TEST_STEP("Drive each out-of-range shift on the ASan+UBSan binary");
    for (i = 0; i < TE_ARRAY_LEN(cases); i++)
    {
        ucode_ts_result res;

        CHECK_RC(ucode_ts_run_expr(&ctx, UCODE_TS_ASAN, cases[i], 0, 15000,
                                   &res));

        RING("case '%s' | sanitizer=%d evidence=%s", cases[i],
             (int)res.sanitizer,
             res.evidence[0] ? res.evidence : "(none)");

        if (res.sanitizer && strstr(res.evidence, "shift exponent") != NULL)
            reported++;
        else
            ERROR("case '%s' did NOT report the shift-exponent UB (sanitizer=%d)",
                  cases[i], (int)res.sanitizer);
    }

    TEST_STEP("Chart");
    ucode_ts_chart_point("ucode-shift-ub", TE_MI_MEAS_PPS, "reported",
                         "out-of-range shifts flagged by UBSan (count)",
                         (double)reported, TE_MI_MEAS_MULTIPLIER_PLAIN);

    RING("F-SHIFT-UB: %u/%u out-of-range shift cases reported UB",
         reported, (unsigned)TE_ARRAY_LEN(cases));

    TEST_STEP("Verdict (positive regression)");
    if (reported != TE_ARRAY_LEN(cases))
        TEST_VERDICT("F-SHIFT-UB reproduced on only %u/%u cases: ucode may have "
                     "started masking/validating the shift count - revisit the "
                     "finding (expected while open: all cases flagged).",
                     reported, (unsigned)TE_ARRAY_LEN(cases));

    RING("F-SHIFT-UB confirmed: all out-of-range shift cases are undefined "
         "behaviour in uc_vm_insn_bitop (vm.c:1944/1948)");
    TEST_SUCCESS;

cleanup:
    ucode_ts_ctx_fini(&ctx);
    TEST_END;
}
