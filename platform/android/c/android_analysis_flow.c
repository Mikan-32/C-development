#include "android_analysis_flow.h"

#include "android_bridge.h"

#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

struct nk_android_analysis_flow {
    char *path;
    int target_sleep_min;
    nk_android_analysis_key_provider provider;
    void *userdata;
    nk_android_analysis *worker;
    atomic_int_fast64_t pending;
    nk_app_job_status status;
    bool finished;
    bool reanalysis_requested;
    bool reanalysis;
};

nk_result nk_android_analysis_flow_create(const char *path, int target_sleep_min,
                                          nk_android_analysis_key_provider provider, void *userdata,
                                          nk_android_analysis_flow **out_flow) {
    if (path == NULL || path[0] == '\0' || strcmp(path, ":memory:") == 0 || provider == NULL ||
        target_sleep_min < 360 || target_sleep_min > 540 || out_flow == NULL || *out_flow != NULL) {
        return NK_ERROR_ARGUMENT;
    }
    nk_android_analysis_flow *flow = calloc(1, sizeof(*flow));
    if (flow == NULL) {
        return NK_ERROR_MEMORY;
    }
    size_t size = strlen(path) + 1;
    flow->path = malloc(size);
    if (flow->path == NULL) {
        free(flow);
        return NK_ERROR_MEMORY;
    }
    memcpy(flow->path, path, size);
    flow->target_sleep_min = target_sleep_min;
    flow->provider = provider;
    flow->userdata = userdata;
    flow->finished = true;
    atomic_init(&flow->pending, 0);
    *out_flow = flow;
    return NK_OK;
}

void nk_android_analysis_flow_notify_saved(int64_t session_id, void *userdata) {
    nk_android_analysis_flow *flow = userdata;
    if (flow != NULL && session_id > 0) {
        atomic_store(&flow->pending, session_id);
    }
}

bool nk_android_analysis_flow_busy(const nk_android_analysis_flow *flow) {
    return flow != NULL &&
           (!flow->finished || flow->reanalysis_requested || atomic_load(&flow->pending) != 0);
}

nk_result nk_android_analysis_flow_reanalyze(nk_android_analysis_flow *flow) {
    if (flow == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    if (nk_android_analysis_flow_busy(flow)) {
        return NK_ERROR_ALREADY_RUNNING;
    }
    flow->reanalysis_requested = true;
    flow->status = (nk_app_job_status){.reanalysis = true};
    return NK_OK;
}

nk_result nk_android_analysis_flow_status(const nk_android_analysis_flow *flow,
                                          nk_app_job_status *out_status) {
    if (flow == NULL || out_status == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    *out_status = flow->status;
    return NK_OK;
}

static nk_result start_current(nk_android_analysis_flow *flow, int64_t now_ms, int tz_min) {
    nk_result result = NK_OK;
    unsigned char key[NK_ANDROID_DB_KEY_SIZE] = {0};
    if (now_ms < 0 || tz_min < -840 || tz_min > 840) {
        result = NK_ERROR_ARGUMENT;
    } else if (flow->worker == NULL) {
        result = flow->reanalysis ? nk_android_analysis_create_reanalysis(flow->path, &flow->worker)
                                  : nk_android_analysis_create(flow->path, flow->status.session_id,
                                                               &flow->worker);
    }
    if (result == NK_OK) {
        result = flow->provider(flow->userdata, key, sizeof(key));
    }
    if (result == NK_OK) {
        nk_app_job_request request = {.analysis = {.computed_ms = now_ms},
                                      .feedback = {.generated_ms = now_ms,
                                                   .target_sleep_min = flow->target_sleep_min,
                                                   .tz_min = tz_min}};
        /* 未接続の音・照度・設定は不明のままとし、取得済みだと仮定しない。 */
        result = nk_android_analysis_start(flow->worker, key, sizeof(key), &request);
    }
    /* provider失敗時に一部だけ書かれた鍵も必ず消去する。 */
    volatile unsigned char *bytes = key;
    for (size_t i = 0; i < sizeof(key); ++i) {
        bytes[i] = 0;
    }
    flow->finished = result != NK_OK;
    flow->status.state = result == NK_OK ? NK_APP_JOB_RUNNING : NK_APP_JOB_FAILED;
    flow->status.phase = NK_APP_JOB_OPEN;
    flow->status.result = result;
    if (result == NK_OK) {
        ++flow->status.attempt;
    }
    return result;
}

nk_result nk_android_analysis_flow_update(nk_android_analysis_flow *flow, int64_t now_ms,
                                          int tz_min) {
    if (flow == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    if (!flow->finished) {
        nk_result result = nk_android_analysis_poll(flow->worker, &flow->status, &flow->finished);
        if (result != NK_OK || !flow->finished) {
            return result;
        }
        result = nk_android_analysis_wait(flow->worker);
        if (result != NK_OK) {
            return result;
        }
    }
    /* 再分析の失敗は明示的なretry/resetまで保持する。後続通知で失敗を隠さない。 */
    if (flow->reanalysis && flow->status.state == NK_APP_JOB_FAILED) {
        return NK_OK;
    }
    if (flow->reanalysis_requested) {
        nk_result result = nk_android_analysis_destroy(&flow->worker);
        if (result != NK_OK) {
            return result;
        }
        flow->reanalysis_requested = false;
        flow->reanalysis = true;
        flow->status = (nk_app_job_status){.reanalysis = true};
        return start_current(flow, now_ms, tz_min);
    }
    int64_t id = atomic_exchange(&flow->pending, 0);
    if (id == 0 || id == flow->status.session_id) {
        return NK_OK;
    }
    nk_result result = nk_android_analysis_destroy(&flow->worker);
    if (result != NK_OK) {
        /* 未処理IDを戻す。競合時は新しい通知を優先するため、成否は使わない。 */
        int_fast64_t empty = 0;
        (void)atomic_compare_exchange_strong(&flow->pending, &empty, id);
        return result;
    }
    flow->reanalysis = false;
    flow->status = (nk_app_job_status){.session_id = id};
    return start_current(flow, now_ms, tz_min);
}

nk_result nk_android_analysis_flow_retry(nk_android_analysis_flow *flow, int64_t now_ms,
                                         int tz_min) {
    if (flow == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    if (nk_android_analysis_flow_busy(flow)) {
        return NK_ERROR_ALREADY_RUNNING;
    }
    if (flow->status.state != NK_APP_JOB_FAILED) {
        return NK_ERROR_ARGUMENT;
    }
    return start_current(flow, now_ms, tz_min);
}

nk_result nk_android_analysis_flow_results(nk_android_analysis_flow *flow,
                                           const nk_app_night_analysis **out_analysis,
                                           const nk_app_generated_feedback **out_feedback) {
    if (flow == NULL || out_analysis == NULL || out_feedback == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    if (!flow->finished) {
        return NK_ERROR_ALREADY_RUNNING;
    }
    if (flow->status.state != NK_APP_JOB_SUCCEEDED) {
        return NK_ERROR_ARGUMENT;
    }
    return nk_android_analysis_results(flow->worker, out_analysis, out_feedback);
}

nk_result nk_android_analysis_flow_reset(nk_android_analysis_flow *flow) {
    if (flow == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    if (nk_android_analysis_flow_busy(flow)) {
        return NK_ERROR_ALREADY_RUNNING;
    }
    nk_result result = nk_android_analysis_destroy(&flow->worker);
    if (result == NK_OK) {
        flow->status = (nk_app_job_status){0};
        flow->reanalysis = false;
        flow->reanalysis_requested = false;
    }
    return result;
}

nk_result nk_android_analysis_flow_destroy(nk_android_analysis_flow **in_out_flow) {
    if (in_out_flow == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    nk_android_analysis_flow *flow = *in_out_flow;
    if (flow == NULL) {
        return NK_OK;
    }
    nk_result result = nk_android_analysis_destroy(&flow->worker);
    if (result != NK_OK) {
        return result;
    }
    free(flow->path);
    free(flow);
    *in_out_flow = NULL;
    return NK_OK;
}
