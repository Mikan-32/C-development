#include "analysis_job.h"

#include "data_reanalysis.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

struct nk_app_analysis_job {
    char *path;
    nk_data *database;
    int busy;
    nk_app_job_status status;
    nk_app_night_analysis analysis;
    nk_app_generated_feedback *feedback;
};

static void notify(nk_app_analysis_job *job, nk_app_job_state state, nk_app_job_phase phase,
                   nk_result result, nk_app_job_progress progress, void *userdata) {
    job->status.state = state;
    job->status.phase = phase;
    job->status.result = result;
    if (progress != NULL) {
        nk_app_job_status snapshot = job->status;
        progress(&snapshot, userdata);
    }
}

static nk_result create_job(const char *path, int64_t session_id, bool reanalysis,
                            nk_app_analysis_job **out_job) {
    if (path == NULL || path[0] == '\0' || strcmp(path, ":memory:") == 0 ||
        (!reanalysis && session_id <= 0) || out_job == NULL || *out_job != NULL) {
        return NK_ERROR_ARGUMENT;
    }
    nk_app_analysis_job *job = calloc(1, sizeof(*job));
    if (job == NULL) {
        return NK_ERROR_MEMORY;
    }
    size_t length = strlen(path) + 1;
    job->path = malloc(length);
    if (job->path == NULL) {
        free(job);
        return NK_ERROR_MEMORY;
    }
    memcpy(job->path, path, length);
    job->status.session_id = session_id;
    job->status.reanalysis = reanalysis;
    *out_job = job;
    return NK_OK;
}

nk_result nk_app_analysis_job_create(const char *path, int64_t session_id,
                                     nk_app_analysis_job **out_job) {
    return create_job(path, session_id, false, out_job);
}

nk_result nk_app_analysis_job_create_reanalysis(const char *path, nk_app_analysis_job **out_job) {
    return create_job(path, 0, true, out_job);
}

nk_result nk_app_analysis_job_status_get(const nk_app_analysis_job *job,
                                         nk_app_job_status *out_status) {
    if (job == NULL || out_status == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    *out_status = job->status;
    return NK_OK;
}

nk_result nk_app_analysis_job_results(const nk_app_analysis_job *job,
                                      const nk_app_night_analysis **out_analysis,
                                      const nk_app_generated_feedback **out_feedback) {
    if (job == NULL || out_analysis == NULL || out_feedback == NULL ||
        job->status.state != NK_APP_JOB_SUCCEEDED || job->status.total == 0) {
        return NK_ERROR_ARGUMENT;
    }
    *out_analysis = &job->analysis;
    *out_feedback = job->feedback;
    return NK_OK;
}

static nk_result analyze_current(nk_app_analysis_job *job, const nk_app_job_request *request,
                                 const nk_app_analysis_options *options,
                                 nk_app_job_progress progress, void *userdata) {
    nk_app_generated_feedback_free(job->feedback);
    job->feedback = NULL;
    job->analysis = (nk_app_night_analysis){0};
    notify(job, NK_APP_JOB_RUNNING, NK_APP_JOB_ANALYZE, NK_OK, progress, userdata);
    nk_result result =
        nk_app_analyze_night(job->database, job->status.session_id, options, &job->analysis);
    if (result != NK_OK) {
        return result;
    }
    notify(job, NK_APP_JOB_RUNNING, NK_APP_JOB_FEEDBACK, NK_OK, progress, userdata);
    result = nk_app_generate_feedback(job->database, job->status.session_id, &request->feedback,
                                      &job->feedback);
    if (result == NK_OK) {
        ++job->status.completed;
    }
    return result;
}

static nk_result reanalyze(nk_app_analysis_job *job, const nk_app_job_request *request,
                           nk_app_job_progress progress, void *userdata) {
    nk_data_reanalysis_plan *plan = NULL;
    notify(job, NK_APP_JOB_RUNNING, NK_APP_JOB_ANALYZE, NK_OK, progress, userdata);
    nk_result result = nk_data_reanalysis_plan_load(job->database, request->analysis.computed_ms,
                                                    NK_APP_ALGO_VER, &plan);
    if (result != NK_OK) {
        return result;
    }
    job->status.total = plan->count;
    for (size_t i = 0; i < plan->count; ++i) {
        const nk_data_reanalysis_item *item = &plan->items[i];
        job->status.session_id = item->session_id;
        /* 将来時刻の保存結果を、時計を補正したつもりで上書きしない。 */
        if (item->has_previous && item->previous_computed_ms > request->analysis.computed_ms) {
            notify(job, NK_APP_JOB_RUNNING, NK_APP_JOB_ANALYZE, NK_OK, progress, userdata);
            result = NK_ERROR_ARGUMENT;
            break;
        }
        nk_app_analysis_options options = {.computed_ms = request->analysis.computed_ms,
                                           .acc_start_failed =
                                               item->has_previous &&
                                               (item->previous_reasons & NK_ANALYSIS_Q02) != 0};
        result = analyze_current(job, request, &options, progress, userdata);
        if (result != NK_OK) {
            break;
        }
    }
    nk_data_reanalysis_plan_free(plan);
    return result;
}

nk_result nk_app_analysis_job_run(nk_app_analysis_job *job, const void *key, size_t key_size,
                                  const nk_app_job_request *request, nk_app_job_progress progress,
                                  void *userdata) {
    if (job == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    if (job->busy) {
        return NK_ERROR_ALREADY_RUNNING;
    }
    if (key == NULL || key_size == 0 || key_size > INT_MAX || request == NULL ||
        request->analysis.computed_ms < 0 ||
        request->feedback.generated_ms < request->analysis.computed_ms ||
        job->status.state == NK_APP_JOB_SUCCEEDED || job->status.attempt == UINT64_MAX ||
        (job->status.reanalysis &&
         (request->analysis.acc_start_failed != 0 || request->analysis.analysis_error != 0 ||
          request->feedback.observations != NULL))) {
        return NK_ERROR_ARGUMENT;
    }
    job->busy = 1;
    ++job->status.attempt;
    job->status.total = job->status.reanalysis ? 0 : 1;
    job->status.completed = 0;
    if (job->status.reanalysis) {
        job->status.session_id = 0;
    }
    nk_app_generated_feedback_free(job->feedback);
    job->feedback = NULL;
    job->analysis = (nk_app_night_analysis){0};
    nk_result result = NK_OK;
    int transaction = 0;
    nk_app_job_phase failed_phase = NK_APP_JOB_NONE;
    if (job->database != NULL) {
        notify(job, NK_APP_JOB_RUNNING, NK_APP_JOB_CLOSE, NK_OK, progress, userdata);
        result = nk_data_close(job->database);
        if (result != NK_OK) {
            failed_phase = NK_APP_JOB_CLOSE;
            goto complete;
        }
        job->database = NULL;
    }
    notify(job, NK_APP_JOB_RUNNING, NK_APP_JOB_OPEN, NK_OK, progress, userdata);
    result = nk_data_open_existing(&job->database, job->path, key, key_size);
    if (result != NK_OK) {
        goto cleanup;
    }
    result = nk_data_transaction_begin(job->database);
    if (result != NK_OK) {
        goto cleanup;
    }
    transaction = 1;
    result = job->status.reanalysis
                 ? reanalyze(job, request, progress, userdata)
                 : analyze_current(job, request, &request->analysis, progress, userdata);
    if (result != NK_OK) {
        goto cleanup;
    }
    notify(job, NK_APP_JOB_RUNNING, NK_APP_JOB_COMMIT, NK_OK, progress, userdata);
    result = nk_data_transaction_commit(job->database);
    if (result == NK_OK) {
        transaction = 0;
    }
cleanup:
    failed_phase = job->status.phase;
    if (transaction) {
        notify(job, NK_APP_JOB_RUNNING, NK_APP_JOB_ROLLBACK, NK_OK, progress, userdata);
        nk_result rollback = nk_data_transaction_rollback(job->database);
        if (rollback != NK_OK) {
            result = rollback;
            failed_phase = NK_APP_JOB_ROLLBACK;
        }
    }
    if (job->database != NULL) {
        if (result == NK_OK) {
            notify(job, NK_APP_JOB_RUNNING, NK_APP_JOB_CLOSE, NK_OK, progress, userdata);
        }
        nk_result closed = nk_data_close(job->database);
        if (closed == NK_OK) {
            job->database = NULL;
        } else if (result == NK_OK) {
            result = closed;
            failed_phase = NK_APP_JOB_CLOSE;
        }
    }
complete:
    if (result != NK_OK) {
        job->status.completed = 0;
        nk_app_generated_feedback_free(job->feedback);
        job->feedback = NULL;
    }
    notify(job, result == NK_OK ? NK_APP_JOB_SUCCEEDED : NK_APP_JOB_FAILED,
           result == NK_OK ? NK_APP_JOB_NONE : failed_phase, result, progress, userdata);
    job->busy = 0;
    return result;
}

nk_result nk_app_analysis_job_destroy(nk_app_analysis_job **in_out_job) {
    if (in_out_job == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    nk_app_analysis_job *job = *in_out_job;
    if (job == NULL) {
        return NK_OK;
    }
    if (job->busy) {
        return NK_ERROR_ALREADY_RUNNING;
    }
    if (job->database != NULL) {
        nk_result result = nk_data_close(job->database);
        if (result != NK_OK) {
            return result;
        }
    }
    nk_app_generated_feedback_free(job->feedback);
    free(job->path);
    free(job);
    *in_out_job = NULL;
    return NK_OK;
}
