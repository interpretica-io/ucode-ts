/** @file
 * @brief ucode-ts shared helpers (tapi_job based)
 *
 * Copyright (C) 2025-2026 Interpretica Unipessoal Lda
 * @author Maxim Menshikov <maxim.menshikov@interpretica.io>
 */

#include "te_config.h"

#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <signal.h>

#include "ucode_ts.h"
#include "te_str.h"
#include "te_string.h"
#include "logger_api.h"
#include "rcf_api.h"
#include "tapi_job.h"
#include "tapi_job_factory_rpc.h"

#define UCODE_TS_DEFAULT_TIMEOUT_MS 30000

static const char *
env_or(const char *name, const char *dflt)
{
    const char *v = getenv(name);

    return (v != NULL && v[0] != '\0') ? v : dflt;
}

te_errno
ucode_ts_ctx_init(ucode_ts_ctx *ctx)
{
    char      list[256] = "";
    size_t    len = sizeof(list);
    char      srcdef[256];
    te_errno  rc;

    memset(ctx, 0, sizeof(*ctx));

    rc = rcf_get_ta_list(list, &len);
    if (rc != 0)
    {
        ERROR("rcf_get_ta_list() failed: %r", rc);
        return rc;
    }
    if (list[0] == '\0')
    {
        ERROR("no Test Agent is configured (conf/rcf.conf)");
        return TE_RC(TE_TAPI, TE_ENOENT);
    }
    te_strlcpy(ctx->ta, list, sizeof(ctx->ta));

    rc = rcf_rpc_server_get(ctx->ta, "ucode_rpcs", NULL,
                            RCF_RPC_SERVER_GET_REUSE, &ctx->rpcs);
    if (rc != 0)
    {
        ERROR("rcf_rpc_server_get(%s) failed: %r", ctx->ta, rc);
        return rc;
    }

    rc = tapi_job_factory_rpc_create(ctx->rpcs, &ctx->factory);
    if (rc != 0)
    {
        ERROR("tapi_job_factory_rpc_create() failed: %r", rc);
        return rc;
    }

    TE_SPRINTF(srcdef, "%s/aob/ucode-src", getenv("HOME") ?: "/root");
    te_strlcpy(ctx->src, env_or("UCODE_TS_SRC_DIR", srcdef), sizeof(ctx->src));
    te_strlcpy(ctx->tools, env_or("UCODE_TS_TOOLS", ""), sizeof(ctx->tools));

    te_snprintf(ctx->asan_dir, sizeof(ctx->asan_dir), "%s/build-asan", ctx->src);
    te_snprintf(ctx->rel_dir,  sizeof(ctx->rel_dir),  "%s/build-rel",  ctx->src);
    te_snprintf(ctx->asan_bin, sizeof(ctx->asan_bin), "%s/ucode", ctx->asan_dir);
    te_snprintf(ctx->rel_bin,  sizeof(ctx->rel_bin),  "%s/ucode", ctx->rel_dir);
    te_snprintf(ctx->gen,      sizeof(ctx->gen),      "%s/ucode_gen.py", ctx->src);

    RING("ucode-ts: agent=%s src=%s tools=%s", ctx->ta, ctx->src, ctx->tools);
    return 0;
}

void
ucode_ts_ctx_fini(ucode_ts_ctx *ctx)
{
    if (ctx->factory != NULL)
    {
        tapi_job_factory_destroy(ctx->factory);
        ctx->factory = NULL;
    }
}

static void
drain_filter(tapi_job_channel_t *filter, te_string *output)
{
    tapi_job_buffer_t buf = TAPI_JOB_BUFFER_INIT;

    while (true)
    {
        te_errno rc = tapi_job_receive(TAPI_JOB_CHANNEL_SET(filter), 1000, &buf);

        if (rc != 0)
            break;
        if (buf.data.len > 0)
            te_string_append(output, "%s\n", buf.data.ptr);
        te_string_reset(&buf.data);
    }
    te_string_free(&buf.data);
}

/* Classify the drained combined output.  A UBSan diagnostic
 * ("file.c:line:col: runtime error:"), an ASan report or an explicit
 * stack-overflow line is a sanitiser hit.  ucode's own exception text
 * ("Type error:", "Syntax error:", ...) is deliberately NOT matched. */
static void
classify_output(const te_string *out, ucode_ts_result *res)
{
    const char *s = (out->ptr != NULL) ? out->ptr : "";
    const char *p;

    res->sanitizer = FALSE;
    res->stack_overflow = FALSE;
    res->evidence[0] = '\0';

    if ((p = strstr(s, "stack-overflow")) != NULL)
    {
        res->sanitizer = TRUE;
        res->stack_overflow = TRUE;
    }
    else if ((p = strstr(s, "AddressSanitizer")) != NULL ||
             (p = strstr(s, "UndefinedBehaviorSanitizer")) != NULL ||
             (p = strstr(s, "LeakSanitizer")) != NULL ||
             (p = strstr(s, ": runtime error:")) != NULL)
    {
        res->sanitizer = TRUE;
    }

    if (p != NULL)
    {
        const char *nl = strchr(p, '\n');
        size_t      n = (nl != NULL) ? (size_t)(nl - p) : strlen(p);

        if (n >= sizeof(res->evidence))
            n = sizeof(res->evidence) - 1;
        memcpy(res->evidence, p, n);
        res->evidence[n] = '\0';
    }
}

te_errno
ucode_ts_run(ucode_ts_ctx *ctx, ucode_ts_build_kind kind,
             const char *const tail_argv[], int stack_kb, int timeout_ms,
             ucode_ts_result *res)
{
    /* Always run through a bash wrapper so the main-thread stack limit and the
     * LD_LIBRARY_PATH for the sanitiser runtime / libucode.so are applied in
     * the child, and argv is passed verbatim (no re-quoting of the program).
     *
     *   bash -c '<script>' ucode-run <stack_kb> <libdir> <bin> <tail...>
     *
     * so inside the script $1=stack_kb, $2=libdir, $3=bin, $4.. = tail. */
    static const char *script =
        "if [ \"$1\" -gt 0 ]; then ulimit -s \"$1\" 2>/dev/null; fi; "
        "export LD_LIBRARY_PATH=\"$2\"; "
        "export ASAN_OPTIONS=abort_on_error=0:detect_leaks=0:"
        "handle_segv=1:print_summary=1:log_path=stderr; "
        "export UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=0; "
        "shift 2; exec \"$@\"";
    const char         *bin = (kind == UCODE_TS_ASAN) ? ctx->asan_bin
                                                      : ctx->rel_bin;
    const char         *libdir = (kind == UCODE_TS_ASAN) ? ctx->asan_dir
                                                         : ctx->rel_dir;
    const char         *argv[32];
    char                kbbuf[16];
    size_t              n = 0;
    unsigned int        i;
    tapi_job_t         *job = NULL;
    tapi_job_channel_t *filter = NULL;
    tapi_job_channel_t *out_chan = NULL;
    tapi_job_channel_t *err_chan = NULL;
    tapi_job_status_t   status;
    te_string           out = TE_STRING_INIT;
    te_errno            rc;

    memset(res, 0, sizeof(*res));
    res->exit_code = -1;
    if (timeout_ms < 0)
        timeout_ms = UCODE_TS_DEFAULT_TIMEOUT_MS;

    TE_SPRINTF(kbbuf, "%d", stack_kb);
    argv[n++] = "/bin/bash";
    argv[n++] = "-c";
    argv[n++] = script;
    argv[n++] = "ucode-run";
    argv[n++] = kbbuf;
    argv[n++] = libdir;
    argv[n++] = bin;
    for (i = 0; tail_argv != NULL && tail_argv[i] != NULL && n < 31; i++)
        argv[n++] = tail_argv[i];
    argv[n] = NULL;

    rc = tapi_job_simple_create(ctx->factory, &(tapi_job_simple_desc_t){
            .program    = argv[0],
            .argv       = (const char **)argv,
            .env        = NULL,
            .job_loc    = &job,
            .stdout_loc = &out_chan,
            .stderr_loc = &err_chan,
            .filters = TAPI_JOB_SIMPLE_FILTERS(
                {.use_stdout = true, .use_stderr = true, .readable = true,
                 .log_level = TE_LL_RING, .re = ".*", .extract = 0,
                 .filter_var = &filter}),
        });
    if (rc != 0)
    {
        ERROR("tapi_job_simple_create(ucode) failed: %r", rc);
        return rc;
    }

    rc = tapi_job_start(job);
    if (rc != 0)
    {
        ERROR("tapi_job_start(ucode) failed: %r", rc);
        tapi_job_destroy(job, -1);
        return rc;
    }

    rc = tapi_job_wait(job, timeout_ms, &status);
    if (rc != 0 &&
        (TE_RC_GET_ERROR(rc) == TE_EINPROGRESS ||
         TE_RC_GET_ERROR(rc) == TE_ETIMEDOUT))
    {
        /* The run did not finish in time: a hang, or a super-linear parse that
         * has not yet reached its overflow depth.  Not a crash. */
        res->timed_out = TRUE;
        drain_filter(filter, &out);
        classify_output(&out, res);
        te_string_free(&out);
        tapi_job_destroy(job, 1000);
        return 0;
    }
    if (rc != 0)
    {
        ERROR("tapi_job_wait(ucode) failed: %r", rc);
        tapi_job_destroy(job, -1);
        return rc;
    }

    drain_filter(filter, &out);
    classify_output(&out, res);

    if (status.type == TAPI_JOB_STATUS_EXITED)
    {
        res->exit_code = status.value;
    }
    else
    {
        res->crashed = TRUE;
        res->signo = status.value;
    }

    RING("ucode-ts: run kind=%s exit=%d crashed=%d signo=%d san=%d "
         "stack_overflow=%d timed_out=%d",
         (kind == UCODE_TS_ASAN) ? "asan" : "rel", res->exit_code,
         (int)res->crashed, res->signo, (int)res->sanitizer,
         (int)res->stack_overflow, (int)res->timed_out);
    if (res->evidence[0] != '\0')
        RING("ucode-ts: evidence: %s", res->evidence);

    te_string_free(&out);
    tapi_job_destroy(job, -1);
    return 0;
}

te_errno
ucode_ts_run_file(ucode_ts_ctx *ctx, ucode_ts_build_kind kind,
                  const char *path, int stack_kb, int timeout_ms,
                  ucode_ts_result *res)
{
    const char *argv[] = { path, NULL };

    return ucode_ts_run(ctx, kind, argv, stack_kb, timeout_ms, res);
}

te_errno
ucode_ts_run_expr(ucode_ts_ctx *ctx, ucode_ts_build_kind kind,
                  const char *expr, int stack_kb, int timeout_ms,
                  ucode_ts_result *res)
{
    const char *argv[] = { "-e", expr, NULL };

    return ucode_ts_run(ctx, kind, argv, stack_kb, timeout_ms, res);
}

te_errno
ucode_ts_gen_nested(ucode_ts_ctx *ctx, const char *construct, int depth,
                    char *path_out, size_t path_sz)
{
    char        depthbuf[16];
    const char *argv[] = { "/usr/bin/python3", "-I", ctx->gen, construct,
                           depthbuf, path_out, NULL };
    tapi_job_t         *job = NULL;
    tapi_job_channel_t *filter = NULL;
    tapi_job_channel_t *out_chan = NULL;
    tapi_job_channel_t *err_chan = NULL;
    tapi_job_status_t   status;
    te_errno            rc;

    te_snprintf(path_out, path_sz, "%s/gen/nest_%s_%d.uc", ctx->src, construct,
                depth);
    TE_SPRINTF(depthbuf, "%d", depth);

    rc = tapi_job_simple_create(ctx->factory, &(tapi_job_simple_desc_t){
            .program    = argv[0],
            .argv       = (const char **)argv,
            .job_loc    = &job,
            .stdout_loc = &out_chan,
            .stderr_loc = &err_chan,
            .filters = TAPI_JOB_SIMPLE_FILTERS(
                {.use_stdout = true, .use_stderr = true, .readable = false,
                 .log_level = TE_LL_RING}),
        });
    if (rc != 0)
        return rc;

    rc = tapi_job_start(job);
    if (rc != 0)
    {
        tapi_job_destroy(job, -1);
        return rc;
    }
    rc = tapi_job_wait(job, 60000, &status);
    (void)filter;
    tapi_job_destroy(job, -1);
    if (rc != 0)
        return rc;
    if (status.type != TAPI_JOB_STATUS_EXITED || status.value != 0)
    {
        ERROR("ucode_gen.py(%s,%d) failed (type=%d value=%d)", construct, depth,
              status.type, status.value);
        return TE_RC(TE_TAPI, TE_EFAIL);
    }
    return 0;
}

te_errno
ucode_ts_fuzz_gen(ucode_ts_ctx *ctx, int seed, int count, char *dir_out,
                  size_t dir_sz)
{
    char        gen[384];
    char        seedbuf[16];
    char        countbuf[16];
    const char *argv[] = { "/usr/bin/python3", "-I", gen, seedbuf, countbuf,
                           dir_out, NULL };
    tapi_job_t         *job = NULL;
    tapi_job_channel_t *out_chan = NULL;
    tapi_job_channel_t *err_chan = NULL;
    tapi_job_status_t   status;
    te_errno            rc;

    te_snprintf(dir_out, dir_sz, "%s/genfuzz", ctx->src);
    te_snprintf(gen, sizeof(gen), "%s/ucode_fuzz_gen.py", ctx->src);
    TE_SPRINTF(seedbuf, "%d", seed);
    TE_SPRINTF(countbuf, "%d", count);

    rc = tapi_job_simple_create(ctx->factory, &(tapi_job_simple_desc_t){
            .program    = argv[0],
            .argv       = (const char **)argv,
            .job_loc    = &job,
            .stdout_loc = &out_chan,
            .stderr_loc = &err_chan,
            .filters = TAPI_JOB_SIMPLE_FILTERS(
                {.use_stdout = true, .use_stderr = true, .readable = false,
                 .log_level = TE_LL_RING}),
        });
    if (rc != 0)
        return rc;
    rc = tapi_job_start(job);
    if (rc != 0)
    {
        tapi_job_destroy(job, -1);
        return rc;
    }
    rc = tapi_job_wait(job, 120000, &status);
    tapi_job_destroy(job, -1);
    if (rc != 0)
        return rc;
    if (status.type != TAPI_JOB_STATUS_EXITED || status.value != 0)
    {
        ERROR("ucode_fuzz_gen.py(seed=%d,count=%d) failed (type=%d value=%d)",
              seed, count, status.type, status.value);
        return TE_RC(TE_TAPI, TE_EFAIL);
    }
    return 0;
}

te_errno
ucode_ts_build(ucode_ts_ctx *ctx)
{
    char                script[320];
    const char         *argv[] = { "/bin/bash", script, ctx->src, NULL };
    tapi_job_t         *job = NULL;
    tapi_job_channel_t *out_chan = NULL;
    tapi_job_channel_t *err_chan = NULL;
    tapi_job_channel_t *filter = NULL;
    tapi_job_status_t   status;
    te_string           out = TE_STRING_INIT;
    te_errno            rc;

    if (ctx->tools[0] == '\0')
    {
        ERROR("UCODE_TS_TOOLS is not set (run.sh should export it)");
        return TE_RC(TE_TAPI, TE_ENOENT);
    }
    te_snprintf(script, sizeof(script), "%s/build.sh", ctx->tools);

    rc = tapi_job_simple_create(ctx->factory, &(tapi_job_simple_desc_t){
            .program    = argv[0],
            .argv       = (const char **)argv,
            .job_loc    = &job,
            .stdout_loc = &out_chan,
            .stderr_loc = &err_chan,
            .filters = TAPI_JOB_SIMPLE_FILTERS(
                {.use_stdout = true, .use_stderr = true, .readable = true,
                 .log_level = TE_LL_RING, .re = ".*", .extract = 0,
                 .filter_var = &filter}),
        });
    if (rc != 0)
        return rc;

    rc = tapi_job_start(job);
    if (rc != 0)
    {
        tapi_job_destroy(job, -1);
        return rc;
    }
    rc = tapi_job_wait(job, 600000, &status);
    drain_filter(filter, &out);
    tapi_job_destroy(job, -1);
    if (rc != 0)
    {
        te_string_free(&out);
        return rc;
    }
    if (status.type != TAPI_JOB_STATUS_EXITED || status.value != 0)
    {
        ERROR("build.sh failed (type=%d value=%d)", status.type, status.value);
        te_string_free(&out);
        return TE_RC(TE_TAPI, TE_EFAIL);
    }
    te_string_free(&out);
    return 0;
}

void
ucode_ts_chart_point(const char *tool, te_mi_meas_type type, const char *name,
                     const char *title, double value,
                     te_mi_meas_multiplier multiplier)
{
    te_mi_logger *logger = NULL;

    if (te_mi_logger_meas_create(tool, &logger) != 0 || logger == NULL)
        return;

    te_mi_logger_add_meas(logger, NULL, type, name, TE_MI_MEAS_AGGR_SINGLE,
                          value, multiplier);
    te_mi_logger_add_meas_view(logger, NULL, TE_MI_MEAS_VIEW_LINE_GRAPH,
                               name, title);
    te_mi_logger_meas_graph_axis_add_name(logger, NULL,
                               TE_MI_MEAS_VIEW_LINE_GRAPH, name,
                               TE_MI_GRAPH_AXIS_X, TE_MI_GRAPH_AUTO_SEQNO);
    te_mi_logger_meas_graph_axis_add(logger, NULL,
                               TE_MI_MEAS_VIEW_LINE_GRAPH, name,
                               TE_MI_GRAPH_AXIS_Y, type, name);
    te_mi_logger_destroy(logger);
}
