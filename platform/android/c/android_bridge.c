#include "android_bridge.h"

#include "alarm_calendar.h"
#include "alarm_timer.h"
#include "android_accel.h"
#include "android_alarm_events.h"
#include "android_alarm_runtime.h"
#include "android_alarm_schedule.h"
#include "android_night_service.h"
#include "automode.h"
#include "curtain.h"

#include <SDL3/SDL_system.h>
#include <android/log.h>
#include <jni.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <time.h>

#define NK_BRIDGE_TAG "NkAndroid"

typedef struct nk_android_bridge_cache {
    JavaVM *jvm;
    jclass bridge_class;
    jmethodID db_key;
    jmethodID night_start;
    jmethodID night_stop;
    jmethodID capability_fn;
    jmethodID open_settings_fn;
    jmethodID post_notice_fn;
    jmethodID schedule_fn;
    jmethodID cancel_fn;

    jmethodID alarm_schedule;
    jmethodID alarm_cancel;
    jmethodID alarm_ringing_stop;
    jmethodID checkpoint_read;
    jmethodID checkpoint_write;
} nk_android_bridge_cache;

static nk_android_bridge_cache bridge;
static atomic_int night_state = NK_ANDROID_NIGHT_STOPPED;

static bool android_can_exact_alarm(void *userdata) {
    int allowed = 0;
    (void)userdata;
    if (nk_android_bridge_capability(0, &allowed) != NK_OK) {
        return false;
    }
    return allowed != 0;
}

static bool android_open_exact_alarm(void *userdata) {
    (void)userdata;
    return nk_android_bridge_open_settings(1) == NK_OK;
}

static bool android_schedule_alarm(int schedule_id, int64_t at_ms, const char *title,
                                   const char *body, void *userdata) {
    (void)userdata;
    /* SCHED_ALARM = 0, SCHED_FLAG_SNOOZE = 1, timeout 10 分 */
    return nk_android_bridge_schedule(schedule_id, at_ms, 0, 1, 600000, title, body) == NK_OK;
}

static bool android_schedule_curtain_open(int schedule_id, int64_t at_ms, const char *title,
                                          const char *body, void *userdata) {
    (void)userdata;
    /* SCHED_CURTAIN_OPEN = 1 */
    return nk_android_bridge_schedule(schedule_id, at_ms, 1, 0, 20000, title, body) == NK_OK;
}

static void android_cancel_schedule(int schedule_id, void *userdata) {
    (void)userdata;
    (void)nk_android_bridge_cancel_curtain(schedule_id);
}

static void android_post_notice(int kind, int notice_id, const char *title, const char *body,
                                void *userdata) {
    (void)userdata;
    (void)nk_android_bridge_post_notice(kind, notice_id, title, body);
}

static void ensure_android_automode_ready(void) {
    nk_automode_ops ops = {0};
    ops.can_schedule_exact_alarm = android_can_exact_alarm;
    ops.open_exact_alarm_settings = android_open_exact_alarm;
    ops.schedule_alarm = android_schedule_alarm;
    ops.schedule_curtain_open = android_schedule_curtain_open;
    ops.cancel_schedule = android_cancel_schedule;
    ops.post_notice = android_post_notice;

    (void)nk_curtain_init();
    (void)nk_automode_init();
    nk_automode_set_ops(&ops);
}

void nk_android_bridge_init_automode(void) {
    ensure_android_automode_ready();
}

static void sync_curtain_schedule_to_android(const nk_curtain_schedule *sched) {
    if (sched == NULL) {
        return;
    }
    int64_t now_ms = (int64_t)time(NULL) * 1000LL;
    if (sched->open_enabled) {
        int64_t next_ms =
            nk_curtain_next_trigger_ms(sched->open_hour, sched->open_min, sched->repeat, now_ms);
        (void)nk_android_bridge_schedule_curtain(NK_CURTAIN_SCHED_ID_OPEN, next_ms, 1, 20000,
                                                 "カーテンを開けます", "予約時刻です");
    } else {
        (void)nk_android_bridge_cancel_curtain(NK_CURTAIN_SCHED_ID_OPEN);
    }

    if (sched->close_enabled) {
        int64_t next_ms =
            nk_curtain_next_trigger_ms(sched->close_hour, sched->close_min, sched->repeat, now_ms);
        (void)nk_android_bridge_schedule_curtain(NK_CURTAIN_SCHED_ID_CLOSE, next_ms, 2, 20000,
                                                 "カーテンを閉めます", "予約時刻です");
    } else {
        (void)nk_android_bridge_cancel_curtain(NK_CURTAIN_SCHED_ID_CLOSE);
    }
}

static bool clear_exception(JNIEnv *env, const char *operation) {
    if ((*env)->ExceptionCheck(env)) {
        (*env)->ExceptionClear(env);
        (void)__android_log_print(ANDROID_LOG_ERROR, NK_BRIDGE_TAG, "JNI operation failed: %s",
                                  operation);
        return true;
    }
    return false;
}

JNIEXPORT jint JNICALL JNI_OnLoad(JavaVM *vm, void *reserved) {
    JNIEnv *env = NULL;
    jclass local_class;

    (void)reserved;
    if (vm == NULL || (*vm)->GetEnv(vm, (void **)&env, JNI_VERSION_1_6) != JNI_OK || env == NULL) {
        return JNI_ERR;
    }

    local_class = (*env)->FindClass(env, "io/github/mikan32/nemunoki/platform/NativeBridge");
    if (local_class == NULL) {
        goto failed;
    }
    bridge.jvm = vm;
    bridge.bridge_class = (jclass)(*env)->NewGlobalRef(env, local_class);
    (*env)->DeleteLocalRef(env, local_class);
    if (bridge.bridge_class == NULL) {
        goto failed;
    }

    bridge.db_key = (*env)->GetStaticMethodID(env, bridge.bridge_class, "dbKey", "()[B");
    if (bridge.db_key == NULL) {
        goto failed;
    }
    bridge.night_start = (*env)->GetStaticMethodID(env, bridge.bridge_class, "nightServiceStart",
                                                   "(ILjava/lang/String;Ljava/lang/String;)Z");
    if (bridge.night_start == NULL) {
        goto failed;
    }
    bridge.night_stop =
        (*env)->GetStaticMethodID(env, bridge.bridge_class, "nightServiceStop", "()V");
    if (bridge.night_stop == NULL) {
        goto failed;
    }
    bridge.capability_fn =
        (*env)->GetStaticMethodID(env, bridge.bridge_class, "capability", "(I)Z");
    if (bridge.capability_fn == NULL) {
        goto failed;
    }
    bridge.open_settings_fn =
        (*env)->GetStaticMethodID(env, bridge.bridge_class, "openSettings", "(I)Z");
    if (bridge.open_settings_fn == NULL) {
        goto failed;
    }
    bridge.post_notice_fn = (*env)->GetStaticMethodID(env, bridge.bridge_class, "postNotice",
                                                      "(IILjava/lang/String;Ljava/lang/String;)V");
    if (bridge.post_notice_fn == NULL) {
        goto failed;
    }
    bridge.schedule_fn = (*env)->GetStaticMethodID(env, bridge.bridge_class, "schedule",
                                                   "(IJIIILjava/lang/String;Ljava/lang/String;)Z");
    if (bridge.schedule_fn == NULL) {
        goto failed;
    }
    bridge.cancel_fn = (*env)->GetStaticMethodID(env, bridge.bridge_class, "cancel", "(I)V");
    if (bridge.cancel_fn == NULL) {
        goto failed;
    }

    // CS-8で使用しているアラーム予約処理の呼び出し先を取得する。
    bridge.alarm_schedule = (*env)->GetStaticMethodID(
        env, bridge.bridge_class, "alarmSchedule", "(IJZILjava/lang/String;Ljava/lang/String;)I");

    if (bridge.alarm_schedule == NULL)
        goto failed;

    // CS-8で使用している予約取り消し処理の呼び出し先を取得する。
    bridge.alarm_cancel =
        (*env)->GetStaticMethodID(env, bridge.bridge_class, "alarmCancel", "(I)I");

    if (bridge.alarm_cancel == NULL)
        goto failed;

    // 既存の鳴動停止関数を取得する。未接続でもアプリの起動は継続する。
    bridge.alarm_ringing_stop =
        (*env)->GetStaticMethodID(env, bridge.bridge_class, "alarmRingingStop", "(I)V");

    if (bridge.alarm_ringing_stop == NULL)
        (void)clear_exception(env, "optional alarmRingingStop");

    // 保存機能は任意の接続とし、未実装でも既存の起動処理を継続する。
    bridge.checkpoint_read =
        (*env)->GetStaticMethodID(env, bridge.bridge_class, "alarmCheckpointRead", "(I)[J");

    if (bridge.checkpoint_read == NULL)
        (void)clear_exception(env, "optional alarmCheckpointRead");

    bridge.checkpoint_write =
        (*env)->GetStaticMethodID(env, bridge.bridge_class, "alarmCheckpointWrite", "(I[J)Z");

    if (bridge.checkpoint_write == NULL)
        (void)clear_exception(env, "optional alarmCheckpointWrite");

    // mainのカーテン予約処理を、Androidの予約処理へ接続する。
    nk_curtain_set_platform_scheduler(sync_curtain_schedule_to_android);
    (void)__android_log_print(ANDROID_LOG_INFO, NK_BRIDGE_TAG, "NativeBridge ready");
    return JNI_VERSION_1_6;

failed:
    /* 初期化失敗はJNI_ERRで返すため、後片付けの結果では上書きしない。 */
    (void)clear_exception(env, "JNI_OnLoad");
    if (bridge.bridge_class != NULL) {
        (*env)->DeleteGlobalRef(env, bridge.bridge_class);
    }
    bridge = (nk_android_bridge_cache){0};
    return JNI_ERR;
}

JNIEXPORT void JNICALL JNI_OnUnload(JavaVM *vm, void *reserved) {
    JNIEnv *env = NULL;

    (void)reserved;
    if (vm != NULL && (*vm)->GetEnv(vm, (void **)&env, JNI_VERSION_1_6) == JNI_OK && env != NULL) {
        if (bridge.bridge_class != NULL) {
            (*env)->DeleteGlobalRef(env, bridge.bridge_class);
        }
        bridge = (nk_android_bridge_cache){0};
    }
}

static JNIEnv *current_env(void) {
    if (bridge.bridge_class == NULL) {
        return NULL;
    }
    if (bridge.jvm != NULL) {
        JNIEnv *env = NULL;
        if ((*bridge.jvm)->GetEnv(bridge.jvm, (void **)&env, JNI_VERSION_1_6) == JNI_OK &&
            env != NULL) {
            return env;
        }
    }
    return (JNIEnv *)SDL_GetAndroidJNIEnv();
}

void nk_android_bridge_clear_key(void *key, size_t key_size) {
    volatile unsigned char *bytes = key;

    if (bytes == NULL) {
        return;
    }
    while (key_size > 0) {
        *bytes++ = 0;
        --key_size;
    }
}

static bool clear_java_key(JNIEnv *env, jbyteArray key, jsize length) {
    const jbyte zeros[NK_ANDROID_DB_KEY_SIZE] = {0};
    jsize offset = 0;

    while (offset < length) {
        jsize count = length - offset;
        if (count > NK_ANDROID_DB_KEY_SIZE) {
            count = NK_ANDROID_DB_KEY_SIZE;
        }
        (*env)->SetByteArrayRegion(env, key, offset, count, zeros);
        if (clear_exception(env, "clear Java key")) {
            return false;
        }
        offset += count;
    }
    return true;
}

nk_result nk_android_bridge_db_key(unsigned char *out_key, size_t key_size) {
    JNIEnv *env;
    jbyteArray key;
    jsize length;
    nk_result result = NK_ERROR_IO;

    if (out_key == NULL || key_size != NK_ANDROID_DB_KEY_SIZE) {
        return NK_ERROR_ARGUMENT;
    }
    nk_android_bridge_clear_key(out_key, key_size);
    env = current_env();
    if (env == NULL) {
        return NK_ERROR_IO;
    }

    key = (jbyteArray)(*env)->CallStaticObjectMethod(env, bridge.bridge_class, bridge.db_key);
    if (clear_exception(env, "dbKey") || key == NULL) {
        if (key != NULL) {
            (*env)->DeleteLocalRef(env, key);
        }
        return NK_ERROR_IO;
    }
    length = (*env)->GetArrayLength(env, key);
    if (!clear_exception(env, "key length")) {
        if (length == NK_ANDROID_DB_KEY_SIZE) {
            (*env)->GetByteArrayRegion(env, key, 0, length, (jbyte *)out_key);
            if (!clear_exception(env, "copy key")) {
                result = NK_OK;
            }
        }
        if (!clear_java_key(env, key, length)) {
            result = NK_ERROR_IO;
        }
    }
    (*env)->DeleteLocalRef(env, key);
    if (result != NK_OK) {
        nk_android_bridge_clear_key(out_key, key_size);
    }
    return result;
}

// Kotlinへ開始・更新要求を渡す。利用者の管理は別のC処理で行う。
nk_result nk_android_bridge_night_start_raw(unsigned int flags, const char *title,
                                            const char *body) {
    const unsigned int allowed = NK_ANDROID_NIGHT_MIC | NK_ANDROID_NIGHT_PLAYBACK;
    JNIEnv *env;
    jstring java_title = NULL;
    jstring java_body = NULL;
    jboolean accepted;
    nk_result result = NK_ERROR_IO;

    if ((flags & ~allowed) != 0U || title == NULL || body == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    env = current_env();
    if (env == NULL) {
        return NK_ERROR_IO;
    }

    java_title = (*env)->NewStringUTF(env, title);
    if (clear_exception(env, "notification title") || java_title == NULL) {
        goto cleanup;
    }
    java_body = (*env)->NewStringUTF(env, body);
    if (clear_exception(env, "notification body") || java_body == NULL) {
        goto cleanup;
    }
    accepted = (*env)->CallStaticBooleanMethod(env, bridge.bridge_class, bridge.night_start,
                                               (jint)flags, java_title, java_body);
    if (!clear_exception(env, "nightServiceStart") && accepted == JNI_TRUE) {
        result = NK_OK;
    }

cleanup:
    if (java_body != NULL) {
        (*env)->DeleteLocalRef(env, java_body);
    }
    if (java_title != NULL) {
        (*env)->DeleteLocalRef(env, java_title);
    }
    return result;
}

nk_result nk_android_bridge_night_stop(void) {
    // 音声の停止は、SDLメインスレッドへ依頼する。
    nk_android_bridge_request_playback_stop();

    nk_android_accel_request_user_stop();
    if (nk_android_accel_is_active()) {
        (void)__android_log_print(ANDROID_LOG_INFO, NK_BRIDGE_TAG,
                                  "Night service stop deferred until DB flush");
        return NK_OK;
    }
    return nk_android_bridge_night_stop_now();
}

// Kotlinへサービス停止を依頼する。
nk_result nk_android_bridge_night_stop_raw(void) {
    JNIEnv *env = current_env();

    if (env == NULL) {
        return NK_ERROR_IO;
    }
    (*env)->CallStaticVoidMethod(env, bridge.bridge_class, bridge.night_stop);
    return clear_exception(env, "nightServiceStop") ? NK_ERROR_IO : NK_OK;
}

nk_android_night_state nk_android_bridge_night_state(void) {
    return (nk_android_night_state)atomic_load(&night_state);
}

// 3種類の許可を確認し、すべて確認できた場合だけ結果を書き込む。
nk_result nk_android_bridge_alarm_permissions(nk_android_alarm_permissions *out_permissions) {
    if (out_permissions == NULL)
        return NK_ERROR_ARGUMENT;

    nk_android_alarm_permissions permissions = {0};
    bool *outputs[] = {&permissions.exact_alarm, &permissions.full_screen,
                       &permissions.notifications};

    // Android側の番号は、正確な予約=0、全画面通知=1、通知=2。
    for (int capability = 0; capability < 3; capability++) {
        int allowed = 0;
        nk_result result = nk_android_bridge_capability(capability, &allowed);

        if (result != NK_OK)
            return result;

        *outputs[capability] = allowed != 0;
    }

    *out_permissions = permissions;
    return NK_OK;
}

// Cで現在日時と7日分の候補を作り、既存の予約処理へ渡す。
nk_result nk_android_bridge_alarm_clock(const nk_alarm_settings *settings,
                                        nk_android_alarm_clock *out_clock) {
    if (!nk_alarm_settings_valid(settings) || out_clock == NULL)
        return NK_ERROR_ARGUMENT;

    struct timespec now;

    if (clock_gettime(CLOCK_REALTIME, &now) != 0 || now.tv_sec < 0 || now.tv_nsec < 0 ||
        now.tv_nsec >= 1000000000L || (uint64_t)now.tv_sec > (uint64_t)((INT64_MAX - 999) / 1000))
        return NK_ERROR_IO;

    int64_t utc_now_ms = (int64_t)now.tv_sec * INT64_C(1000) + now.tv_nsec / INT64_C(1000000);

    nk_alarm_calendar calendar;

    if (!nk_alarm_calendar_make(settings, utc_now_ms, &calendar))
        return NK_ERROR_IO;

    nk_android_alarm_clock clock = {.utc_now_ms = calendar.utc_now_ms, .weekday = calendar.weekday};

    for (int day = 0; day < 7; ++day) {
        clock.weekday_ms[day] = calendar.weekday_ms[day];
        clock.weekend_ms[day] = calendar.weekend_ms[day];
    }

    *out_clock = clock;
    return NK_OK;
}

/* Kotlinから受け取る結果コードを限定し、不明な値は入出力エラーとして扱う。 */
static nk_result alarm_result(jint result) {
    switch (result) {
    case NK_OK:
    case NK_ERROR_ARGUMENT:
    case NK_ERROR_PERMISSION_REQUIRED:
        return (nk_result)result;
    default:
        return NK_ERROR_IO;
    }
}

/* Cが決めた予約時刻・スヌーズ可否・文面をKotlinの予約処理に渡す。 */
nk_result nk_android_bridge_alarm_schedule(int id, int64_t at_utc_ms, bool snooze_allowed,
                                           const char *title, const char *body) {
    if (id < 1 || id > 99999 || at_utc_ms <= 0 || title == NULL || body == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    JNIEnv *env = current_env();
    if (env == NULL) {
        return NK_ERROR_IO;
    }

    nk_result result = NK_ERROR_IO;
    jstring java_body = NULL;
    /* JNIのNewStringUTFには、固定文面のBMP文字だけを渡す。 */
    jstring java_title = (*env)->NewStringUTF(env, title);
    if (clear_exception(env, "alarm title") || java_title == NULL) {
        goto cleanup;
    }
    java_body = (*env)->NewStringUTF(env, body);
    if (clear_exception(env, "alarm body") || java_body == NULL) {
        goto cleanup;
    }

    jint accepted = (*env)->CallStaticIntMethod(
        env, bridge.bridge_class, bridge.alarm_schedule, (jint)id, (jlong)at_utc_ms,
        (jboolean)(snooze_allowed ? JNI_TRUE : JNI_FALSE), (jint)NK_ALARM_RING_TIMEOUT_MS,
        java_title, java_body);
    if (!clear_exception(env, "alarmSchedule")) {
        result = alarm_result(accepted);
    }

cleanup:
    if (java_body != NULL) {
        (*env)->DeleteLocalRef(env, java_body);
    }
    if (java_title != NULL) {
        (*env)->DeleteLocalRef(env, java_title);
    }
    return result;
}

/* 未発火の予約を取り消し、Kotlin側の失敗をCに返す。 */
nk_result nk_android_bridge_alarm_cancel(int id) {
    if (id < 1 || id > 99999) {
        return NK_ERROR_ARGUMENT;
    }
    JNIEnv *env = current_env();
    if (env == NULL) {
        return NK_ERROR_IO;
    }
    jint result =
        (*env)->CallStaticIntMethod(env, bridge.bridge_class, bridge.alarm_cancel, (jint)id);
    if (clear_exception(env, "alarmCancel")) {
        return NK_ERROR_IO;
    }
    return alarm_result(result);
}

// 指定されたAndroid機能の許可状態を問い合わせる。
nk_result nk_android_bridge_capability(int cap, int *out_allowed) {
    if (out_allowed == NULL)
        return NK_ERROR_ARGUMENT;

    *out_allowed = 0;

    JNIEnv *env = current_env();

    if (env == NULL || bridge.capability_fn == NULL)
        return NK_ERROR_IO;

    jboolean allowed =
        (*env)->CallStaticBooleanMethod(env, bridge.bridge_class, bridge.capability_fn, (jint)cap);

    if (clear_exception(env, "capability"))
        return NK_ERROR_IO;

    *out_allowed = allowed == JNI_TRUE;
    return NK_OK;
}

// 通知の許可状態を、共通の許可確認処理で問い合わせる。
nk_result nk_android_bridge_notifications_allowed(int *out_allowed) {
    return nk_android_bridge_capability(2, out_allowed);
}

nk_result nk_android_bridge_open_settings(int page) {
    JNIEnv *env = current_env();
    jboolean ok;

    if (env == NULL || bridge.open_settings_fn == NULL) {
        return NK_ERROR_IO;
    }
    ok = (*env)->CallStaticBooleanMethod(env, bridge.bridge_class, bridge.open_settings_fn,
                                         (jint)page);
    if (clear_exception(env, "openSettings") || ok != JNI_TRUE) {
        return NK_ERROR_IO;
    }
    return NK_OK;
}

nk_result nk_android_bridge_post_notice(int kind, int id, const char *title, const char *body) {
    JNIEnv *env;
    jstring j_title = NULL;
    jstring j_body = NULL;
    nk_result result = NK_ERROR_IO;

    if (title == NULL || body == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    env = current_env();
    if (env == NULL || bridge.post_notice_fn == NULL) {
        return NK_ERROR_IO;
    }

    j_title = (*env)->NewStringUTF(env, title);
    if (clear_exception(env, "postNotice title") || j_title == NULL) {
        goto cleanup;
    }
    j_body = (*env)->NewStringUTF(env, body);
    if (clear_exception(env, "postNotice body") || j_body == NULL) {
        goto cleanup;
    }
    (*env)->CallStaticVoidMethod(env, bridge.bridge_class, bridge.post_notice_fn, (jint)kind,
                                 (jint)id, j_title, j_body);
    if (!clear_exception(env, "postNotice")) {
        result = NK_OK;
    }

cleanup:
    if (j_body != NULL) {
        (*env)->DeleteLocalRef(env, j_body);
    }
    if (j_title != NULL) {
        (*env)->DeleteLocalRef(env, j_title);
    }
    return result;
}

nk_result nk_android_bridge_schedule(int schedule_id, int64_t at_ms, int kind, int flags,
                                     int timeout_ms, const char *title, const char *body) {
    JNIEnv *env;
    jstring j_title = NULL;
    jstring j_body = NULL;
    jboolean ok;
    nk_result result = NK_ERROR_IO;

    if (title == NULL || body == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    env = current_env();
    if (env == NULL) {
        return NK_ERROR_IO;
    }

    j_title = (*env)->NewStringUTF(env, title);
    if (clear_exception(env, "schedule title") || j_title == NULL) {
        goto cleanup;
    }
    j_body = (*env)->NewStringUTF(env, body);
    if (clear_exception(env, "schedule body") || j_body == NULL) {
        goto cleanup;
    }
    ok = (*env)->CallStaticBooleanMethod(env, bridge.bridge_class, bridge.schedule_fn,
                                         (jint)schedule_id, (jlong)at_ms, (jint)kind, (jint)flags,
                                         (jint)timeout_ms, j_title, j_body);
    if (!clear_exception(env, "schedule") && ok == JNI_TRUE) {
        result = NK_OK;
    }

cleanup:
    if (j_body != NULL) {
        (*env)->DeleteLocalRef(env, j_body);
    }
    if (j_title != NULL) {
        (*env)->DeleteLocalRef(env, j_title);
    }
    return result;
}

nk_result nk_android_bridge_schedule_curtain(int schedule_id, int64_t at_ms, int kind,
                                             int timeout_ms, const char *title, const char *body) {
    return nk_android_bridge_schedule(schedule_id, at_ms, kind, 0, timeout_ms, title, body);
}

nk_result nk_android_bridge_cancel_curtain(int schedule_id) {
    JNIEnv *env = current_env();
    if (env == NULL) {
        return NK_ERROR_IO;
    }
    (*env)->CallStaticVoidMethod(env, bridge.bridge_class, bridge.cancel_fn, (jint)schedule_id);
    return clear_exception(env, "cancel") ? NK_ERROR_IO : NK_OK;
}

JNIEXPORT void JNICALL Java_io_github_mikan32_nemunoki_platform_NativeBridge_nativeOnNightService(
    JNIEnv *env, jclass bridge_class, jint state);

JNIEXPORT void JNICALL Java_io_github_mikan32_nemunoki_platform_NativeBridge_nativeOnNightService(
    JNIEnv *env, jclass bridge_class, jint state) {
    static const char *names[] = {"started", "stopped", "failed"};
    (void)env;
    (void)bridge_class;
    if (state < 0 || state > 2) {
        (void)__android_log_print(ANDROID_LOG_ERROR, NK_BRIDGE_TAG,
                                  "Invalid night service state: %d", (int)state);
        return;
    }
    atomic_store(&night_state, (int)state);
    // サービスが止まった場合は、音声側にも停止を伝える。
    nk_android_bridge_night_observe((int)state);
    if (state != NK_ANDROID_NIGHT_STARTED) {
        nk_android_accel_request_stop();
    }
    (void)__android_log_print(ANDROID_LOG_INFO, NK_BRIDGE_TAG, "Night service state: %s",
                              names[state]);
}

JNIEXPORT void JNICALL Java_io_github_mikan32_nemunoki_platform_NativeBridge_nativeOnScheduled(
    JNIEnv *env, jclass bridge_class, jint id, jint kind, jint timeout_ms);

JNIEXPORT void JNICALL Java_io_github_mikan32_nemunoki_platform_NativeBridge_nativeOnScheduled(
    JNIEnv *env, jclass bridge_class, jint id, jint kind, jint timeout_ms) {
    (void)env;
    (void)bridge_class;

    // 手動と自動モードのアラームを、予約IDを保ったままCへ渡す。
    if (nk_android_alarm_runtime_accepts_id((int)id) || kind == 0) {
        if (kind != 0 || !nk_android_alarm_runtime_accepts_id((int)id)) {
            (void)__android_log_print(ANDROID_LOG_WARN, NK_BRIDGE_TAG,
                                      "Ignored alarm notification: id=%d kind=%d", (int)id,
                                      (int)kind);
            return;
        }

        int64_t elapsed_ms = 0;
        nk_result clock_result = nk_android_bridge_alarm_elapsed_ms(&elapsed_ms);

        if (clock_result != NK_OK ||
            !nk_android_alarm_events_on_scheduled((int)id, (int)kind, elapsed_ms))
            (void)__android_log_print(ANDROID_LOG_ERROR, NK_BRIDGE_TAG,
                                      "Failed to queue alarm: id=%d", (int)id);

        // 画面が開いていなくても、届いた鳴動通知をC側で処理する。
        (void)nk_android_alarm_runtime_process();

        // 自動モードの処理は、そのアラームIDの場合だけ呼ぶ。
        if (id == NK_AUTOMODE_SCHED_ID_ALARM) {
            ensure_android_automode_ready();
            nk_result rc = nk_automode_on_scheduled_alarm();

            (void)__android_log_print(rc == NK_OK ? ANDROID_LOG_INFO : ANDROID_LOG_WARN,
                                      NK_BRIDGE_TAG, "Scheduled automode alarm (id=%d) result=%d",
                                      (int)id, (int)rc);
        }

        return;
    }

    /* 自動モードのカーテン静音開け（id=202） */
    if (id == NK_AUTOMODE_SCHED_ID_CURTAIN_OPEN) {
        ensure_android_automode_ready();
        if (timeout_ms > 0 && timeout_ms < 45000) {
            nk_curtain_set_timing_ms(2000, timeout_ms / 3, 2000, 3000);
            nk_automode_set_retry_delays_ms(2000, 3000);
        }
        nk_result rc = nk_automode_on_scheduled_curtain_open();
        (void)__android_log_print(rc == NK_OK ? ANDROID_LOG_INFO : ANDROID_LOG_WARN, NK_BRIDGE_TAG,
                                  "Scheduled automode curtain open result=%d", (int)rc);
        return;
    }

    /* 手動予約：NativeBridge.SCHED_CURTAIN_OPEN = 1, SCHED_CURTAIN_CLOSE = 2 */
    if (kind == 1 || kind == 2) {
        bool open_action = (kind == 1);
        time_t now = time(NULL);
        struct tm tm_val;
        (void)localtime_r(&now, &tm_val);
        bool is_weekday = (tm_val.tm_wday >= 1 && tm_val.tm_wday <= 5);

        ensure_android_automode_ready();
        if (timeout_ms > 0 && timeout_ms < 45000) {
            nk_curtain_set_timing_ms(2000, timeout_ms / 2, 3000, 5000);
        }
        nk_result rc = nk_curtain_execute_scheduled(open_action, is_weekday);
        (void)__android_log_print(rc == NK_OK ? ANDROID_LOG_INFO : ANDROID_LOG_WARN, NK_BRIDGE_TAG,
                                  "Scheduled curtain action (open=%d) result=%d",
                                  open_action ? 1 : 0, (int)rc);

        /* 自動モードがオフのときだけ次回の手動予約を翌日に再登録する */
        if (!nk_curtain_is_manual_schedule_suppressed()) {
            nk_curtain_snapshot snap;
            nk_curtain_get_snapshot(&snap);
            sync_curtain_schedule_to_android(&snap.schedule);
        }
    }
}

JNIEXPORT void JNICALL
Java_io_github_mikan32_nemunoki_platform_NativeBridge_nativeOnNotificationAction(
    JNIEnv *env, jclass bridge_class, jint action, jint id, jint timeout_ms);

JNIEXPORT void JNICALL
Java_io_github_mikan32_nemunoki_platform_NativeBridge_nativeOnNotificationAction(
    JNIEnv *env, jclass bridge_class, jint action, jint id, jint timeout_ms) {
    (void)env;
    (void)bridge_class;
    (void)timeout_ms;
    // NativeBridge.ACT_SNOOZE=0、ACT_STOP_ALARM=1をCへ渡す。
    if (action == 0 || action == 1) {
        if (!nk_android_alarm_runtime_accepts_id((int)id)) {
            (void)__android_log_print(ANDROID_LOG_WARN, NK_BRIDGE_TAG,
                                      "Ignored alarm action: action=%d id=%d", (int)action,
                                      (int)id);
            return;
        }

        int64_t elapsed_ms = 0;
        nk_result clock_result = nk_android_bridge_alarm_elapsed_ms(&elapsed_ms);

        if (clock_result != NK_OK ||
            !nk_android_alarm_events_on_action((int)action, (int)id, elapsed_ms))
            (void)__android_log_print(ANDROID_LOG_ERROR, NK_BRIDGE_TAG,
                                      "Failed to queue alarm action: action=%d id=%d", (int)action,
                                      (int)id);

        // 通知ボタンの操作は、JNIの呼び出し中に処理する。
        (void)nk_android_alarm_runtime_process();

        return;
    }
    // 通知の計測停止操作を、共通の操作番号で判定する。
    if (action == NK_AUTOMODE_ACT_STOP_TRACKING) {
        nk_result result = nk_android_bridge_night_stop();
        (void)__android_log_print(result == NK_OK ? ANDROID_LOG_INFO : ANDROID_LOG_ERROR,
                                  NK_BRIDGE_TAG, "Notification stop request: %d", (int)result);
    } else if (action == NK_AUTOMODE_ACT_SKIP || action == NK_AUTOMODE_ACT_OFF) {
        /* 通知の「次の 1 回だけスキップ」「自動モードを止める」（ADR-0004 / ADR-0009） */
        ensure_android_automode_ready();
        nk_on_notification_action((int)action, (int)id);
        (void)__android_log_print(ANDROID_LOG_INFO, NK_BRIDGE_TAG,
                                  "Automode notification action handled: action=%d id=%d",
                                  (int)action, (int)id);
    } else {
        (void)__android_log_print(ANDROID_LOG_INFO, NK_BRIDGE_TAG,
                                  "Notification action not implemented here: %d", (int)action);
    }
}

// Androidの起動からの経過時間を取得する。端末のスリープ時間も含める。
nk_result nk_android_bridge_alarm_elapsed_ms(int64_t *out_ms) {
    if (out_ms == NULL)
        return NK_ERROR_ARGUMENT;

    struct timespec now;

    if (clock_gettime(CLOCK_BOOTTIME, &now) != 0)
        return NK_ERROR_IO;

    if (now.tv_sec < 0 || now.tv_nsec < 0 || now.tv_nsec >= 1000000000L ||
        (uint64_t)now.tv_sec > (uint64_t)((INT64_MAX - 999) / 1000))
        return NK_ERROR_IO;

    *out_ms = (int64_t)now.tv_sec * INT64_C(1000) + (int64_t)now.tv_nsec / INT64_C(1000000);

    return NK_OK;
}

// 既存のKotlin関数へ鳴動停止を依頼する。NK_OKはJNI呼び出しの完了を表す。
nk_result nk_android_bridge_alarm_ringing_stop(int id) {
    if (id < 1 || id > 99999)
        return NK_ERROR_ARGUMENT;

    if (bridge.alarm_ringing_stop == NULL)
        return NK_ERROR_NOT_RUNNING;

    JNIEnv *env = current_env();

    if (env == NULL)
        return NK_ERROR_IO;

    (*env)->CallStaticVoidMethod(env, bridge.bridge_class, bridge.alarm_ringing_stop, (jint)id);

    return clear_exception(env, "alarmRingingStop") ? NK_ERROR_IO : NK_OK;
}

// 現在のUTCミリ秒を取得し、範囲を確認してから結果を書き込む。
nk_result nk_android_bridge_alarm_utc_ms(int64_t *out_ms) {
    if (out_ms == NULL)
        return NK_ERROR_ARGUMENT;

    struct timespec now;

    if (clock_gettime(CLOCK_REALTIME, &now) != 0 || now.tv_sec < 0 || now.tv_nsec < 0 ||
        now.tv_nsec >= 1000000000L || (uint64_t)now.tv_sec > (uint64_t)((INT64_MAX - 999) / 1000))
        return NK_ERROR_IO;

    *out_ms = (int64_t)now.tv_sec * INT64_C(1000) + now.tv_nsec / INT64_C(1000000);

    return NK_OK;
}

// 保存キーは通常IDだけにし、スヌーズ用IDで別の記録を作らない。
static bool checkpoint_alarm_id(int alarm_id) {
    return alarm_id == NK_ANDROID_USER_ALARM_ID || alarm_id == NK_AUTOMODE_SCHED_ID_ALARM;
}

// 片方だけ実装されている場合も、保存・復元機能は未接続として扱う。
bool nk_android_bridge_alarm_checkpoint_supported(void) {
    return bridge.bridge_class != NULL && bridge.checkpoint_read != NULL &&
           bridge.checkpoint_write != NULL;
}

// LongArrayをローカル参照として受け取り、全項目を検証してから返す。
nk_result nk_android_bridge_alarm_checkpoint_read(int alarm_id,
                                                  nk_alarm_checkpoint *out_checkpoint) {
    if (!checkpoint_alarm_id(alarm_id) || out_checkpoint == NULL)
        return NK_ERROR_ARGUMENT;
    if (!nk_android_bridge_alarm_checkpoint_supported())
        return NK_ERROR_NOT_RUNNING;

    JNIEnv *env = current_env();
    if (env == NULL)
        return NK_ERROR_IO;

    nk_result result = NK_ERROR_IO;
    jlongArray array = (jlongArray)(*env)->CallStaticObjectMethod(
        env, bridge.bridge_class, bridge.checkpoint_read, (jint)alarm_id);

    if (clear_exception(env, "alarmCheckpointRead"))
        goto cleanup;
    if (array == NULL)
        return NK_ERROR_NOT_RUNNING;

    jsize length = (*env)->GetArrayLength(env, array);
    if (clear_exception(env, "checkpoint length") || length != NK_ALARM_CHECKPOINT_FIELDS)
        goto cleanup;

    jlong java_values[NK_ALARM_CHECKPOINT_FIELDS];
    (*env)->GetLongArrayRegion(env, array, 0, length, java_values);
    if (clear_exception(env, "read checkpoint values"))
        goto cleanup;

    // jlongとint64_tの配列をポインタのキャストで共有せず、値ごとにコピーする。
    int64_t values[NK_ALARM_CHECKPOINT_FIELDS];
    for (size_t i = 0; i < NK_ALARM_CHECKPOINT_FIELDS; ++i)
        values[i] = (int64_t)java_values[i];

    nk_alarm_checkpoint checkpoint;
    if (nk_alarm_checkpoint_decode(values, NK_ALARM_CHECKPOINT_FIELDS, &checkpoint) &&
        checkpoint.alarm_id == alarm_id) {
        *out_checkpoint = checkpoint;
        result = NK_OK;
    }

cleanup:
    if (array != NULL)
        (*env)->DeleteLocalRef(env, array);
    return result;
}

// 8項目をLongArrayで渡し、保存完了のtrueを受け取った場合だけ成功にする。
nk_result nk_android_bridge_alarm_checkpoint_write(const nk_alarm_checkpoint *checkpoint) {
    int64_t values[NK_ALARM_CHECKPOINT_FIELDS];
    if (!nk_alarm_checkpoint_encode(checkpoint, values, NK_ALARM_CHECKPOINT_FIELDS) ||
        !checkpoint_alarm_id(checkpoint->alarm_id))
        return NK_ERROR_ARGUMENT;
    if (!nk_android_bridge_alarm_checkpoint_supported())
        return NK_ERROR_NOT_RUNNING;

    JNIEnv *env = current_env();
    if (env == NULL)
        return NK_ERROR_IO;

    jlongArray array = (*env)->NewLongArray(env, NK_ALARM_CHECKPOINT_FIELDS);
    if (clear_exception(env, "new checkpoint array") || array == NULL) {
        if (array != NULL)
            (*env)->DeleteLocalRef(env, array);
        return NK_ERROR_MEMORY;
    }

    nk_result result = NK_ERROR_IO;
    jlong java_values[NK_ALARM_CHECKPOINT_FIELDS];
    for (size_t i = 0; i < NK_ALARM_CHECKPOINT_FIELDS; ++i)
        java_values[i] = (jlong)values[i];

    (*env)->SetLongArrayRegion(env, array, 0, NK_ALARM_CHECKPOINT_FIELDS, java_values);
    if (clear_exception(env, "write checkpoint values"))
        goto cleanup;

    jboolean saved = (*env)->CallStaticBooleanMethod(
        env, bridge.bridge_class, bridge.checkpoint_write, (jint)checkpoint->alarm_id, array);
    if (!clear_exception(env, "alarmCheckpointWrite") && saved == JNI_TRUE)
        result = NK_OK;

cleanup:
    (*env)->DeleteLocalRef(env, array);
    return result;
}
