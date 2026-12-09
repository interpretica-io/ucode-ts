/** @file
 * @brief runtime group prologue
 *
 * Copyright (C) 2025-2026 Interpretica Unipessoal Lda
 */
#define TE_TEST_NAME    "runtime/prologue"
#include "te_config.h"
#include "tapi_test.h"
int
main(int argc, char **argv)
{
    TEST_START;
    TEST_STEP("runtime group prologue");
    TEST_SUCCESS;
cleanup:
    TEST_END;
}
