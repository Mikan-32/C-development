#ifndef NK_ANDROID_ACCEL_H
#define NK_ANDROID_ACCEL_H

#include "result.h"

#include <stdbool.h>

nk_result nk_android_accel_prepare(void);

void nk_android_accel_request_stop(void);
void nk_android_accel_request_user_stop(void);
void nk_android_accel_request_alarm_stop(
    void); // アラームの停止操作で計測終了を依頼する。保存完了は計測スレッドへ任せる。
bool nk_android_accel_is_active(void);
nk_result nk_android_accel_shutdown(void);
const char *nk_android_accel_status(void);

#endif
