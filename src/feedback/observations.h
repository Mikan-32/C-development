#ifndef NK_FEEDBACK_OBSERVATIONS_H
#define NK_FEEDBACK_OBSERVATIONS_H

#include "advice.h"
#include "stage.h"

typedef struct nk_feedback_observation_input {
    const nk_analysis_quality_input *measurement;
    const nk_analysis_stage_result *stages;
    const nk_event_record *events;
    size_t event_count;
    int64_t session_id;
    int days_ago;
    int tz_min;
    int light_used;
    int noise_events_complete;
    int sound_events_complete;
    int alarm_events_complete;
    int has_alarm_ms;
    int64_t alarm_ms;
    nk_optional_int score;
} nk_feedback_observation_input;

typedef struct nk_feedback_observation {
    nk_feedback_night night;
    nk_feedback_night_detail detail;
    nk_optional_int sound_id;
} nk_feedback_observation;

/*
 * 同じセッションの段階・特徴量・イベントから、1夜分の判定用データを作る。
 * eventsはt_msの昇順。同時刻のイベントは複数あってよい。
 * session_idは正のDB識別子。全epoch・eventのsession_idを一致させる。
 * *_events_completeは、そのイベントの取得機能が動き、保存分をすべて読めたときだけ1。
 * 未接続・読込途中は0。不明を0回・サウンドなしに変換しない。
 * NOISEは直前が睡眠で2分以上続く中途覚醒だけに対応付ける。
 * NOISE.t_msから覚醒開始まで0〜2分。同じ覚醒は1回だけ数える。
 * SOUNDは計測開始〜寝つきまで。再生フラグ・イベントがあれば使用ありと判断する。
 * ALARM.valueは累計スヌーズ回数。合計せず最大値を使い、欠損値があれば未設定。
 * 照度はエポック終了時刻を観測時刻とし、最終覚醒前20分の時間順の上昇幅を使う。
 * 2観測未満なら照度変化は不明。10lxに達した最初の観測をlight_clock_minにする。
 * tz_minは記録時のUTCとの差（-840〜840分）。休日は現地の終了日が土日なら1。
 * sound_idは音源番号。名前は音源表で別途照合し、detail.sound_nameへ接続する。
 * 入力は呼び出し中だけ借用する。出力は呼び出し側が所有し、解放は不要。
 * 不正な引数・設定はNK_ERROR_ARGUMENT、不整合な記録はNK_ERROR_FORMAT。
 * エラー時はout_observationを変更しない。DB・機器・表示履歴は変更しない。
 */
nk_result nk_feedback_observe_night(const nk_feedback_observation_input *input,
                                    nk_feedback_observation *out_observation);

#endif
