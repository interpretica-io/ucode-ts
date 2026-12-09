/** @file
 * @brief runtime group - controls that MUST hold (hardening already present)
 *
 * ucode already defends several abuse vectors; a security suite must assert
 * these keep working, so a regression that weakens one is caught here rather
 * than in the field.  Each control feeds the interpreter abusive input and
 * requires that it is handled WITHOUT a crash and WITHOUT a sanitiser report -
 * a clean exit or a ucode-level exception (exit 254) is the correct outcome.
 *
 *  - @b cycle: a self-referential value (@c push(a,a)) serialised with @c %J
 *    must not loop or crash - ucode detects the cycle.
 *  - @b sort_reentrancy: a comparator that mutates the array being sorted must
 *    be stopped with "array value is immutable", not corrupt memory.
 *  - @b json_depth: @c json() of a very deeply nested JSON @e string must be
 *    rejected by the json-c depth cap, not overflow the parser (this is why the
 *    remote-JSON vector is closed).
 *  - @b struct_short: @c unpack() of a buffer shorter than the format must
 *    raise a type error, not read out of bounds.
 *
 * Copyright (C) 2025-2026 Interpretica Unipessoal Lda
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "runtime/runtime_controls"

#include <string.h>

#include "te_config.h"
#include "tapi_test.h"
#include "te_mi_log.h"
#include "ucode_ts.h"

struct control {
    const char *name;
    const char *program;
};

static const struct control controls[] = {
    { "cycle",
      "let a=[]; push(a,a); printf(\"%J\", a);" },
    { "sort_reentrancy",
      "let a=[5,4,3,2,1]; sort(a, function(x,y){ push(a,0); return x-y; }); "
      "print(1);" },
    { "json_depth",
      "let s=\"\"; for(let i=0;i<100000;i++) s+=\"[\"; json(s);" },
    { "struct_short",
      "import { unpack } from \"struct\"; print(unpack(\"I\", \"\"));" },
};

/* Returns TRUE if the interpreter handled the input safely on both builds:
 * no signal death, no sanitiser report, no hang. */
static te_bool
handled_safely(ucode_ts_ctx *ctx, const struct control *c)
{
    ucode_ts_result rel;
    ucode_ts_result asan;

    if (ucode_ts_run_expr(ctx, UCODE_TS_REL, c->program, 0, 30000, &rel) != 0 ||
        ucode_ts_run_expr(ctx, UCODE_TS_ASAN, c->program, 0, 60000, &asan) != 0)
    {
        ERROR("control '%s': could not run", c->name);
        return FALSE;
    }

    RING("control '%s' | rel: crashed=%d exit=%d san=%d timed_out=%d | asan: "
         "stack_overflow=%d san=%d exit=%d", c->name, (int)rel.crashed,
         rel.exit_code, (int)rel.sanitizer, (int)rel.timed_out,
         (int)asan.stack_overflow, (int)asan.sanitizer, asan.exit_code);
    if (asan.evidence[0] != '\0')
        RING("control '%s' asan evidence: %s", c->name, asan.evidence);

    return !(rel.crashed || rel.sanitizer || rel.timed_out ||
             asan.crashed || asan.sanitizer || asan.timed_out);
}

int
main(int argc, char **argv)
{
    ucode_ts_ctx ctx = {.factory = NULL};
    unsigned int i;
    unsigned int failed = 0;

    TEST_START;

    TEST_STEP("Initialise the context");
    CHECK_RC(ucode_ts_ctx_init(&ctx));

    TEST_STEP("Assert each hardening control still holds");
    for (i = 0; i < TE_ARRAY_LEN(controls); i++)
    {
        if (!handled_safely(&ctx, &controls[i]))
        {
            ERROR("control '%s' FAILED: abusive input was not handled safely",
                  controls[i].name);
            failed++;
        }
    }

    TEST_STEP("Chart");
    ucode_ts_chart_point("ucode-runtime-controls", TE_MI_MEAS_PPS,
                         "controls_ok", "hardening controls holding (count)",
                         (double)(TE_ARRAY_LEN(controls) - failed),
                         TE_MI_MEAS_MULTIPLIER_PLAIN);

    if (failed > 0)
        TEST_VERDICT("%u ucode hardening control(s) regressed: abusive input "
                     "that used to be rejected now crashes or trips the "
                     "sanitiser - see the per-control log lines", failed);

    RING("all %u hardening controls hold", (unsigned)TE_ARRAY_LEN(controls));
    TEST_SUCCESS;

cleanup:
    ucode_ts_ctx_fini(&ctx);
    TEST_END;
}
