/** @file
 * @brief Test Suite prologue
 *
 * Build the ucode binaries under test (ASan+UBSan and release) once for all
 * groups and stage the nested-source generator, via tapi_job on the Test Agent.
 *
 * Copyright (C) 2025-2026 Interpretica Unipessoal Lda
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#define TE_TEST_NAME    "prologue"

#include "te_config.h"
#include "tapi_test.h"
#include "ucode_ts.h"

int
main(int argc, char **argv)
{
    ucode_ts_ctx ctx = {.factory = NULL};

    TEST_START;

    TEST_STEP("Initialise the context (agent, RPC, job factory)");
    CHECK_RC(ucode_ts_ctx_init(&ctx));

    TEST_STEP("Build the ucode binaries under test and stage the generator");
    CHECK_RC(ucode_ts_build(&ctx));

    TEST_SUCCESS;

cleanup:
    ucode_ts_ctx_fini(&ctx);
    TEST_END;
}
