/** @file
 * @brief ucode-ts shared helpers
 *
 * Engine-side helpers shared by every ucode-ts group.  A test is a pure TE
 * orchestrator: it drives the real OpenWrt @b ucode interpreter (jow-/ucode,
 * the JS-like language behind fw4, rpcd-mod-ucode, LuCI and the nl80211/WiFi
 * scripts) on a Test Agent through @ref tapi_job.  The interpreter is the
 * device under test; the test only crafts input, runs it, observes the exit
 * and charts.
 *
 * ucode is a batch program (compile a source, run it, exit), so the oracle is
 * the process outcome, not a reply on the wire:
 *
 *  - the @b release binary (@c build-rel/ucode) is run for the honest reality
 *    check — an uncontrolled-recursion bug is a genuine @c SIGSEGV there, not a
 *    sanitiser artefact;
 *  - the @b ASan+UBSan binary (@c build-asan/ucode) is run for a symbolised
 *    report — @c AddressSanitizer: @c stack-overflow names the exact recursion
 *    sink (@c compiler.c / @c types.c) as evidence.
 *
 * A ucode-level uncaught exception (the interpreter printing "Type error:",
 * "Syntax error:", ... and exiting with code 254) is @e not a crash: it is the
 * interpreter correctly rejecting bad input, and several ucode-ts controls
 * assert exactly that.  Only a signal death or a sanitiser report is a finding.
 *
 * The main-thread stack size can be constrained per run (@c ulimit @c -s) so a
 * test can show how shallow the nesting needs to be to crash on the small
 * worker-thread stacks ucode actually runs on inside rpcd / uhttpd, rather than
 * only on an 8 MiB desktop stack.
 *
 * Copyright (C) 2025-2026 Interpretica Unipessoal Lda
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */
#ifndef __UCODE_TS_H__
#define __UCODE_TS_H__

#include "te_defs.h"
#include "te_errno.h"
#include "te_string.h"
#include "te_mi_log.h"
#include "rcf_rpc.h"
#include "tapi_job.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Per-test context: the agent, its RPC server, job factory and the ucode
 *  build locations on the agent. */
typedef struct ucode_ts_ctx {
    char                 ta[RCF_MAX_NAME]; /**< resolved Test Agent name      */
    rcf_rpc_server      *rpcs;             /**< RPC server on the agent        */
    tapi_job_factory_t  *factory;          /**< job factory over @c rpcs       */
    char                 src[256];         /**< ucode source dir on the agent  */
    char                 asan_dir[288];    /**< @c <src>/build-asan            */
    char                 rel_dir[288];     /**< @c <src>/build-rel             */
    char                 asan_bin[320];    /**< @c <src>/build-asan/ucode      */
    char                 rel_bin[320];     /**< @c <src>/build-rel/ucode       */
    char                 gen[320];         /**< staged @c <src>/ucode_gen.py   */
    char                 tools[256];       /**< suite tools dir (build.sh)     */
} ucode_ts_ctx;

/**
 * Resolve the (single localhost) Test Agent, create an RPC server and a job
 * factory on it, and record the ucode build directories.  Call once per test.
 */
extern te_errno ucode_ts_ctx_init(ucode_ts_ctx *ctx);

/** Release the RPC server and job factory. */
extern void ucode_ts_ctx_fini(ucode_ts_ctx *ctx);

/**
 * Ensure the ucode binaries under test exist on the agent and stage the input
 * generator: runs @c tools/build.sh, which configures and builds
 * @c build-asan (ASan+UBSan) and @c build-rel (release) if they are missing,
 * copies @c ucode_gen.py beside the source and creates the @c gen/ scratch
 * directory.  Idempotent.  Called from the suite prologue.
 */
extern te_errno ucode_ts_build(ucode_ts_ctx *ctx);

/** Outcome of running the interpreter once. */
typedef struct ucode_ts_result {
    te_bool crashed;        /**< died from a signal (release binary)          */
    int     signo;          /**< the signal number if @c crashed, else 0      */
    int     exit_code;      /**< exit code if it exited normally, else -1     */
    te_bool sanitizer;      /**< a sanitiser report appeared in the output    */
    te_bool stack_overflow; /**< the sanitiser report was a stack-overflow    */
    te_bool timed_out;      /**< the run did not finish within the timeout    */
    char    evidence[512];  /**< first sanitiser/overflow line, for the log   */
} ucode_ts_result;

/** Which build to run. */
typedef enum ucode_ts_build_kind {
    UCODE_TS_REL  = 0,  /**< release binary: a real @c SIGSEGV on a bug       */
    UCODE_TS_ASAN = 1,  /**< ASan+UBSan binary: a symbolised report           */
} ucode_ts_build_kind;

/**
 * Run a ucode binary once, to completion, on the agent.
 *
 * @param ctx        context
 * @param kind       which build (release / ASan)
 * @param tail_argv  NULL-terminated argv AFTER the binary (e.g. {"-e", expr}
 *                   or {path}); argv[0] (the binary) is supplied internally
 * @param stack_kb   main-thread stack limit in KiB (@c ulimit @c -s); <= 0
 *                   leaves the inherited default (typically 8 MiB)
 * @param timeout_ms wait timeout; < 0 => a generous default
 * @param res        filled with the outcome (crash / sanitiser / exit)
 */
extern te_errno ucode_ts_run(ucode_ts_ctx *ctx, ucode_ts_build_kind kind,
                             const char *const tail_argv[], int stack_kb,
                             int timeout_ms, ucode_ts_result *res);

/** Convenience: run a source @p path on the agent. */
extern te_errno ucode_ts_run_file(ucode_ts_ctx *ctx, ucode_ts_build_kind kind,
                                  const char *path, int stack_kb,
                                  int timeout_ms, ucode_ts_result *res);

/** Convenience: run an inline @c -e @p expr. */
extern te_errno ucode_ts_run_expr(ucode_ts_ctx *ctx, ucode_ts_build_kind kind,
                                  const char *expr, int stack_kb,
                                  int timeout_ms, ucode_ts_result *res);

/**
 * Generate a deeply nested ucode @e source file of a given shape on the agent
 * (via the staged @c ucode_gen.py) and return its path in @p path_out.
 *
 * @p construct is one of:
 *   - @c array    nested array literals        @c [[[ ... ]]]
 *   - @c paren    nested parentheses            @c ((( 1 )))
 *   - @c unary    chained unary operators       @c !!! ... 1
 *   - @c ternary  right-nested conditionals     @c 1?2:1?2: ... 3
 *   - @c object   nested object literals        @c {x:{x: ... 1}}
 *   - @c call     nested call expressions       @c f(f( ... f(1)))
 *   - @c addchain left-associative additions    @c 1+1+ ... +1  (a @b control:
 *                 iterative, must @e not overflow)
 */
extern te_errno ucode_ts_gen_nested(ucode_ts_ctx *ctx, const char *construct,
                                    int depth, char *path_out, size_t path_sz);

/**
 * Generate a batch of @p count seeded, randomly-structured ucode programs on
 * the agent (via the staged @c ucode_fuzz_gen.py) under @c <src>/genfuzz, for
 * the generative fuzz group.  The directory is returned in @p dir_out; the
 * programs are @c <dir>/prog_%05d.uc.  Deterministic in @p seed.
 */
extern te_errno ucode_ts_fuzz_gen(ucode_ts_ctx *ctx, int seed, int count,
                                  char *dir_out, size_t dir_sz);

/**
 * Emit a single-point MI line-graph for one value, using the measurement's
 * sequence number as the X axis (TE_MI_GRAPH_AUTO_SEQNO).
 */
extern void ucode_ts_chart_point(const char *tool, te_mi_meas_type type,
                                 const char *name, const char *title,
                                 double value,
                                 te_mi_meas_multiplier multiplier);

#ifdef __cplusplus
}
#endif

#endif /* __UCODE_TS_H__ */
