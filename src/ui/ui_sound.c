#include "ui_sound.h"

#include "sound_player.h"
#include "ui_internal.h"

#include <SDL3/SDL.h>
#include <stdint.h>
#include <string.h>

// AndroidではAPK内のassetsがルートになる。PCでは作業フォルダーから読む。
#if defined(__ANDROID__)
#define NK_SOUND_DIRECTORY "sounds/"
#else
#define NK_SOUND_DIRECTORY "assets/sounds/"
#endif

// 音源番号から、ノイズの種類か同梱ファイルのパスへ対応付ける。
static const struct {
    const char *name;
    int kind;
    const char *path;
} s_sources[] = {
    {"ホワイトノイズ", NK_SOUND_NOISE_WHITE, NULL}, {"雨", -1, NK_SOUND_DIRECTORY "rain.ogg"},
    {"ピンクノイズ", NK_SOUND_NOISE_PINK, NULL},    {"波", -1, NK_SOUND_DIRECTORY "waves.ogg"},
    {"音楽", -1, NK_SOUND_DIRECTORY "music.ogg"},   {"ブラウンノイズ", NK_SOUND_NOISE_BROWN, NULL},
    {"川", -1, NK_SOUND_DIRECTORY "river.ogg"}};

static const char *const s_timer_names[] = {"15分", "30分", "60分", "朝まで"};

static const uint64_t s_durations[] = {UINT64_C(900000), UINT64_C(1800000), UINT64_C(3600000), 0};

static nk_sound_player *s_player;
static nk_sound_player_state s_state;
static lv_timer_t *s_update_timer;

static int s_source_index;
static int s_volume = 45;
static int s_timer_index = 1;
static bool s_failed;
static nk_ui_sound_platform_ops s_platform;
static bool s_claimed;
static bool s_render_pending;

// 画面の参照だけを保持する。画面の削除時に消し、再生状態とは分ける。
static struct {
    lv_obj_t *card;
    lv_obj_t *tiles[7];
    lv_obj_t *captions[7];
    lv_obj_t *toggle;
    lv_obj_t *volume;
    lv_obj_t *timers[4];
    lv_obj_t *status;
} s_view;

// 再生状態を部品に反映する。画面全体は作り直さず、スクロール位置を保つ。
static void render_state(void) {
    if (s_view.card == NULL)
        return;

    for (int i = 0; i < 7; ++i) {
        bool selected = i == s_source_index;

        lv_obj_set_style_bg_color(s_view.tiles[i], selected ? NK_SELECT : NK_CARD_2, 0);
        lv_obj_set_style_border_width(s_view.tiles[i], selected ? 2 : 0, 0);

        const char *caption = "";

        if (selected)
            caption =
                s_state.playing ? (s_state.fading ? "終了に向けて音量調整中" : "再生中") : "選択中";

        lv_label_set_text(s_view.captions[i], caption);
    }

    lv_label_set_text(lv_obj_get_child(s_view.toggle, 0), s_state.playing ? "停止" : "再生");

    for (int i = 0; i < 4; ++i) {
        bool selected = i == s_timer_index;

        lv_obj_set_style_bg_color(s_view.timers[i], selected ? NK_SELECT : NK_CARD_2, 0);
        lv_obj_set_style_border_width(s_view.timers[i], selected ? 2 : 0, 0);
    }

    const char *status = "停止中";

    if (s_failed)
        status = "音声の操作に失敗しました。もう一度お試しください。";
    else if (s_state.playing)
        status = s_volume == 0 ? "音量0・再生中" : (s_state.fading ? "フェードアウト中" : "再生中");

    lv_label_set_text(s_view.status, status);
    s_render_pending = false;
}

// 再生用の利用を一度だけ解放する。
// 計測用サービスの扱いは接続先に任せる。
static void release_platform(void) {
    if (!s_claimed)
        return;

    s_claimed = false;
    s_platform.stop(s_platform.userdata);
}

// 操作に失敗したときは、音声と再生用サービスの利用を解放する。
static void fail_sound(void) {
    SDL_Log("Sound operation failed: %s", SDL_GetError());

    nk_sound_player_destroy(s_player);
    s_player = NULL;

    memset(&s_state, 0, sizeof(s_state));
    s_failed = true;

    release_platform();
}

// デバイスの状態を取り込み、終了した場合はサービス利用も解放する。
static void read_state(void) {
    if (s_player == NULL)
        return;

    if (!nk_sound_player_update(s_player, &s_state) || s_state.failed)
        fail_sound();

    if (!s_state.playing)
        release_platform();
}

// 描画しない周回でも音声を更新する。
// 表示の変更は、画面を更新できるときまで保持する。
void nk_ui_sound_update(bool refresh_view) {
    bool was_playing = s_state.playing;
    bool was_fading = s_state.fading;
    bool was_failed = s_failed;

    read_state();

    if (was_playing != s_state.playing || was_fading != s_state.fading || was_failed != s_failed)
        s_render_pending = true;

    if (refresh_view && s_render_pending)
        render_state();
}

// PCと共有UIでは、LVGLのタイマーからも更新する。
static void on_update(lv_timer_t *timer) {
    (void)timer;
    nk_ui_sound_update(true);
}

// サービスを確保してから音を出す。
// 音源やタイマーの変更時は、その時点から数え直す。
static bool start_sound(int source_index, int timer_index) {
    if (source_index < 0 || source_index >= 7 || timer_index < 0 || timer_index >= 4)
        return false;

    if (s_update_timer == NULL)
        s_update_timer = lv_timer_create(on_update, 250, NULL);

    if (s_update_timer == NULL) {
        s_failed = true;
        return false;
    }

    // PCでは未登録なので、そのまま単独で再生できる。
    if (!s_claimed && s_platform.start != NULL) {
        if (!s_platform.start(s_platform.userdata)) {
            fail_sound();
            return false;
        }

        s_claimed = true;
    }

    if (s_player == NULL)
        s_player = nk_sound_player_create();

    bool played = false;

    if (s_player != NULL && nk_sound_player_set_volume(s_player, (float)s_volume / 100.0f)) {
        if (s_sources[source_index].path != NULL)
            played = nk_sound_player_play_ogg(s_player, s_sources[source_index].path,
                                              s_durations[timer_index]);
        else
            played = nk_sound_player_play_noise(s_player,
                                                (nk_sound_noise_kind)s_sources[source_index].kind,
                                                (uint32_t)SDL_GetTicks(), s_durations[timer_index]);
    }

    if (!played) {
        fail_sound();
        return false;
    }

    s_source_index = source_index;
    s_timer_index = timer_index;
    s_failed = false;

    read_state();
    return !s_failed;
}

// 再生中なら停止し、停止中なら選択した音源を最初から再生する。
static void on_toggle(lv_event_t *event) {
    (void)event;

    read_state();

    if (s_state.playing) {
        if (!nk_sound_player_stop(s_player))
            fail_sound();

        read_state();
    } else
        (void)start_sound(s_source_index, s_timer_index);

    render_state();
}

// 選んだ音源を反映する。停止中の音源選択だけでは音を出さない。
static void on_source(lv_event_t *event) {
    int source_index = (int)(intptr_t)lv_event_get_user_data(event);

    if (source_index < 0 || source_index >= 7)
        return;

    read_state();

    if (s_state.playing && s_source_index != source_index)
        (void)start_sound(source_index, s_timer_index);
    else {
        s_source_index = source_index;
        s_failed = false;
    }

    render_state();
}

// 音量だけを更新する。音源やタイマーを再開し直さない。
static void on_volume(lv_event_t *event) {
    int volume = lv_slider_get_value(lv_event_get_target_obj(event));

    if (s_player != NULL && !nk_sound_player_set_volume(s_player, (float)volume / 100.0f)) {
        fail_sound();
        lv_slider_set_value(s_view.volume, s_volume, LV_ANIM_OFF);
    } else
        s_volume = volume;

    render_state();
}

// タイマーを切り替える。
// 再生中に変えた場合は、変更時点から数え直す。
static void on_timer(lv_event_t *event) {
    int index = (int)(intptr_t)lv_event_get_user_data(event);

    read_state();

    if (s_state.playing && index != s_timer_index)
        (void)start_sound(s_source_index, index);
    else
        s_timer_index = index;

    render_state();
}

// 画面だけが消えたときは参照を捨てる。
// 音声と更新用タイマーは残し、別の画面でも再生を続ける。
static void on_card_deleted(lv_event_t *event) {
    if (lv_event_get_target_obj(event) == s_view.card)
        memset(&s_view, 0, sizeof(s_view));
}

// 音源の一覧を作り、素材がない選択肢は操作できない表示にする。
static void build_sources(lv_obj_t *card) {
    lv_obj_t *grid = nk_box(card, LV_FLEX_FLOW_ROW_WRAP);
    lv_obj_set_style_pad_row(grid, 8, 0);

    for (int i = 0; i < 7; ++i) {
        lv_obj_t *tile = nk_box(grid, LV_FLEX_FLOW_COLUMN);
        s_view.tiles[i] = tile;

        lv_obj_set_size(tile, (NK_CARD_INNER_W - 8) / 2, 70);
        lv_obj_set_flex_align(tile, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

        lv_obj_set_style_pad_hor(tile, 12, 0);
        lv_obj_set_style_radius(tile, 12, 0);
        lv_obj_set_style_bg_opa(tile, LV_OPA_COVER, 0);
        lv_obj_set_style_border_color(tile, NK_BRAND, 0);

        nk_text(tile, s_sources[i].name, NK_FS_BODY, true, NK_INK);

        s_view.captions[i] = nk_text(tile, "", NK_FS_CAPTION, false, NK_INK_2);

        lv_obj_set_width(s_view.captions[i], LV_PCT(100));
        lv_label_set_long_mode(s_view.captions[i], LV_LABEL_LONG_MODE_WRAP);

        lv_obj_set_clickable(tile, true);
        lv_obj_add_event_cb(tile, on_source, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }
}

// 再生・停止ボタンと音量スライダーを作る。
static void build_controls(lv_obj_t *card) {
    lv_obj_t *row = nk_box(card, LV_FLEX_FLOW_ROW);

    s_view.toggle = nk_button(row, "再生", true);
    lv_obj_set_width(s_view.toggle, 76);
    lv_obj_add_event_cb(s_view.toggle, on_toggle, LV_EVENT_CLICKED, NULL);

    nk_text(row, "音量", NK_FS_SMALL, false, NK_INK_2);

    s_view.volume = lv_slider_create(row);
    lv_obj_set_height(s_view.volume, 6);
    lv_obj_set_flex_grow(s_view.volume, 1);

    lv_slider_set_range(s_view.volume, 0, 100);
    lv_slider_set_value(s_view.volume, s_volume, LV_ANIM_OFF);

    lv_obj_set_style_bg_color(s_view.volume, NK_CARD_2, LV_PART_MAIN);
    lv_obj_set_style_bg_color(s_view.volume, NK_BRAND, LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(s_view.volume, NK_INK, LV_PART_KNOB);

    lv_obj_add_event_cb(s_view.volume, on_volume, LV_EVENT_VALUE_CHANGED, NULL);
}

// 同じ選択値を保ちながら、カードを組み立て直す。
void nk_ui_sound_build_card(lv_obj_t *parent) {
    read_state();

    lv_obj_t *card = nk_card(parent);
    s_view.card = card;

    lv_obj_add_event_cb(card, on_card_deleted, LV_EVENT_DELETE, NULL);

    nk_card_title(card, "入眠サウンド", NULL);

    build_sources(card);
    build_controls(card);

    lv_obj_t *timers = nk_box(card, LV_FLEX_FLOW_ROW);

    for (int i = 0; i < 4; ++i) {
        s_view.timers[i] = nk_chip(timers, s_timer_names[i], false);

        lv_obj_set_style_border_color(s_view.timers[i], NK_BRAND, 0);
        lv_obj_set_clickable(s_view.timers[i], true);

        lv_obj_add_event_cb(s_view.timers[i], on_timer, LV_EVENT_CLICKED, (void *)(intptr_t)i);
    }

    s_view.status = nk_wrap_text(card, "", NK_FS_SMALL, false, NK_INK_2);

    nk_wrap_text(card,
                 "タイマーは音源・時間の変更時から数え直します。"
                 "朝までを選んだ場合は、起床時に止めてください。",
                 NK_FS_CAPTION, false, NK_INK_3);

    render_state();
}

// UIやSDLの終了前に、音声と再生用サービスの利用を解放する。
void nk_ui_sound_shutdown(void) {
    if (s_update_timer != NULL)
        lv_timer_delete(s_update_timer);

    s_update_timer = NULL;

    nk_sound_player_destroy(s_player);
    s_player = NULL;

    release_platform();

    memset(&s_state, 0, sizeof(s_state));
    s_failed = false;

    render_state();
}

// 利用中の接続先を書き換えず、停止中にだけ登録する。
bool nk_ui_sound_set_platform(const nk_ui_sound_platform_ops *ops) {
    if (s_claimed || s_state.playing || (ops != NULL && (ops->start == NULL || ops->stop == NULL)))
        return false;

    s_platform = ops != NULL ? *ops : (nk_ui_sound_platform_ops){0};

    return true;
}

// 描画の有無にかかわらず、音声と再生用サービスの利用を止める。
void nk_ui_sound_stop(bool refresh_view) {
    if (s_player != NULL && !nk_sound_player_stop(s_player))
        fail_sound();

    read_state();
    s_render_pending = true;

    if (refresh_view)
        render_state();
}

// 再生状態と、音量・フェードを合わせた倍率から判断する。
bool nk_ui_sound_is_audible(void) {
    return s_state.playing && s_state.effective_gain > 0.0f;
}
