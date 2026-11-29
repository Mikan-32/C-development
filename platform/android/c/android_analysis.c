#include "android_analysis.h"

#include "android_bridge.h"

#include <SDL3/SDL.h>
#include <stdlib.h>
#include <string.h>

struct nk_android_analysis {
    SDL_Mutex *mutex;
    SDL_Thread *thread;
    nk_app_analysis_job *job;
    nk_app_job_status status;
    bool finished;
    unsigned char key[NK_ANDROID_DB_KEY_SIZE];
    nk_app_job_request request;
    nk_app_feedback_options observations;
    nk_app_feedback_source sources[NK_FB_NIGHT_CAPACITY];
    nk_app_sound_label *sounds;
    char (*sound_names)[NK_APP_SOUND_NAME_CAPACITY];
};

static void clear_key(nk_android_analysis *worker) {
    /* 不要になった鍵の消去が最適化で省かれないよう、volatile経由で書く。 */
    volatile unsigned char *bytes = worker->key;
    for (size_t i = 0; i < sizeof(worker->key); ++i) {
        bytes[i] = 0;
    }
}

static void clear_request(nk_android_analysis *worker) {
    free(worker->sounds);
    free(worker->sound_names);
    worker->sounds = NULL;
    worker->sound_names = NULL;
    worker->request = (nk_app_job_request){0};
    worker->observations = (nk_app_feedback_options){0};
}

static nk_result copy_request(nk_android_analysis *worker, const nk_app_job_request *request) {
    worker->request = *request;
    const nk_app_feedback_options *options = request->feedback.observations;
    if (options == NULL) {
        return NK_OK;
    }
    if (options->source_count > NK_FB_NIGHT_CAPACITY ||
        (options->source_count != 0 && options->sources == NULL) ||
        (options->sound_count != 0 && options->sounds == NULL) ||
        options->sound_count > SIZE_MAX / sizeof(*worker->sounds) ||
        options->sound_count > SIZE_MAX / sizeof(*worker->sound_names)) {
        return NK_ERROR_ARGUMENT;
    }
    worker->observations = *options;
    if (options->source_count != 0) {
        memcpy(worker->sources, options->sources, options->source_count * sizeof(*worker->sources));
    }
    worker->observations.sources = worker->sources;
    if (options->sound_count != 0) {
        worker->sounds = calloc(options->sound_count, sizeof(*worker->sounds));
        worker->sound_names = calloc(options->sound_count, sizeof(*worker->sound_names));
        if (worker->sounds == NULL || worker->sound_names == NULL) {
            return NK_ERROR_MEMORY;
        }
        for (size_t i = 0; i < options->sound_count; ++i) {
            const char *name = options->sounds[i].name;
            if (name == NULL) {
                return NK_ERROR_ARGUMENT;
            }
            size_t length = 0;
            while (length < NK_APP_SOUND_NAME_CAPACITY && name[length] != '\0') {
                ++length;
            }
            if (length == 0 || length == NK_APP_SOUND_NAME_CAPACITY) {
                return NK_ERROR_ARGUMENT;
            }
            memcpy(worker->sound_names[i], name, length + 1);
            worker->sounds[i] =
                (nk_app_sound_label){options->sounds[i].sound_id, worker->sound_names[i]};
        }
    }
    worker->observations.sounds = worker->sounds;
    worker->request.feedback.observations = &worker->observations;
    return NK_OK;
}

static void publish(const nk_app_job_status *status, void *userdata) {
    nk_android_analysis *worker = userdata;
    SDL_LockMutex(worker->mutex);
    worker->status = *status;
    SDL_UnlockMutex(worker->mutex);
}

static int SDLCALL run_worker(void *userdata) {
    nk_android_analysis *worker = userdata;
    nk_result result = nk_app_analysis_job_run(worker->job, worker->key, sizeof(worker->key),
                                               &worker->request, publish, worker);
    clear_key(worker);
    clear_request(worker);
    SDL_LockMutex(worker->mutex);
    worker->status.result = result;
    worker->finished = true;
    SDL_UnlockMutex(worker->mutex);
    return (int)result;
}

static nk_result create_worker(const char *path, int64_t session_id, bool reanalysis,
                               nk_android_analysis **out_worker) {
    if (out_worker == NULL || *out_worker != NULL) {
        return NK_ERROR_ARGUMENT;
    }
    nk_android_analysis *worker = calloc(1, sizeof(*worker));
    if (worker == NULL) {
        return NK_ERROR_MEMORY;
    }
    worker->mutex = SDL_CreateMutex();
    if (worker->mutex == NULL) {
        free(worker);
        return NK_ERROR_MEMORY;
    }
    nk_result result = reanalysis ? nk_app_analysis_job_create_reanalysis(path, &worker->job)
                                  : nk_app_analysis_job_create(path, session_id, &worker->job);
    if (result != NK_OK) {
        SDL_DestroyMutex(worker->mutex);
        free(worker);
        return result;
    }
    worker->status = (nk_app_job_status){.session_id = session_id, .reanalysis = reanalysis};
    worker->finished = true;
    *out_worker = worker;
    return NK_OK;
}

nk_result nk_android_analysis_create(const char *path, int64_t session_id,
                                     nk_android_analysis **out_worker) {
    return create_worker(path, session_id, false, out_worker);
}

nk_result nk_android_analysis_create_reanalysis(const char *path,
                                                nk_android_analysis **out_worker) {
    return create_worker(path, 0, true, out_worker);
}

nk_result nk_android_analysis_start(nk_android_analysis *worker, const void *key, size_t key_size,
                                    const nk_app_job_request *request) {
    if (worker == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    if (worker->thread != NULL) {
        return NK_ERROR_ALREADY_RUNNING;
    }
    if (key == NULL || key_size != sizeof(worker->key) || request == NULL ||
        request->analysis.computed_ms < 0 ||
        request->feedback.generated_ms < request->analysis.computed_ms ||
        worker->status.state == NK_APP_JOB_SUCCEEDED || worker->status.attempt == UINT64_MAX) {
        return NK_ERROR_ARGUMENT;
    }
    nk_result result = copy_request(worker, request);
    if (result != NK_OK) {
        clear_request(worker);
        return result;
    }
    memcpy(worker->key, key, sizeof(worker->key));
    nk_app_job_status previous = worker->status;
    worker->status = (nk_app_job_status){.state = NK_APP_JOB_RUNNING,
                                         .phase = NK_APP_JOB_OPEN,
                                         .session_id = previous.session_id,
                                         .attempt = previous.attempt + 1,
                                         .reanalysis = previous.reanalysis};
    worker->finished = false;
    worker->thread = SDL_CreateThread(run_worker, "nk-analysis", worker);
    if (worker->thread == NULL) {
        clear_key(worker);
        clear_request(worker);
        worker->status = previous;
        worker->finished = true;
        return NK_ERROR_IO;
    }
    return NK_OK;
}

nk_result nk_android_analysis_poll(nk_android_analysis *worker, nk_app_job_status *out_status,
                                   bool *out_finished) {
    if (worker == NULL || out_status == NULL || out_finished == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    SDL_LockMutex(worker->mutex);
    *out_status = worker->status;
    *out_finished = worker->finished;
    SDL_UnlockMutex(worker->mutex);
    return NK_OK;
}

nk_result nk_android_analysis_wait(nk_android_analysis *worker) {
    if (worker == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    if (worker->thread != NULL) {
        SDL_WaitThread(worker->thread, NULL);
        worker->thread = NULL;
    }
    return worker->status.state == NK_APP_JOB_IDLE ? NK_ERROR_NOT_RUNNING : worker->status.result;
}

nk_result nk_android_analysis_results(nk_android_analysis *worker,
                                      const nk_app_night_analysis **out_analysis,
                                      const nk_app_generated_feedback **out_feedback) {
    if (worker == NULL || out_analysis == NULL || out_feedback == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    nk_app_job_status status;
    bool finished;
    nk_result result = nk_android_analysis_poll(worker, &status, &finished);
    if (result != NK_OK) {
        return result;
    }
    if (!finished) {
        return NK_ERROR_ALREADY_RUNNING;
    }
    if (status.state != NK_APP_JOB_SUCCEEDED) {
        return NK_ERROR_ARGUMENT;
    }
    result = nk_android_analysis_wait(worker);
    if (result != NK_OK) {
        return result;
    }
    return nk_app_analysis_job_results(worker->job, out_analysis, out_feedback);
}

nk_result nk_android_analysis_destroy(nk_android_analysis **in_out_worker) {
    if (in_out_worker == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    nk_android_analysis *worker = *in_out_worker;
    if (worker == NULL) {
        return NK_OK;
    }
    if (worker->thread != NULL) {
        SDL_WaitThread(worker->thread, NULL);
        worker->thread = NULL;
    }
    nk_result result = nk_app_analysis_job_destroy(&worker->job);
    if (result != NK_OK) {
        return result;
    }
    clear_key(worker);
    clear_request(worker);
    SDL_DestroyMutex(worker->mutex);
    free(worker);
    *in_out_worker = NULL;
    return NK_OK;
}
