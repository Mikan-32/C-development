#include "ui_alarm.h"

#include "data_alarm_settings.h"
#include "nk_widgets.h"
#include "ui_internal.h"

#include <stdint.h>
#include <string.h>

static nk_alarm_settings s_settings;
static bool s_initialized;
static nk_data *s_database;
static char s_schedule_status[256];

static struct {
    lv_obj_t *root;
    lv_obj_t *weekday;
    lv_obj_t *weekend;
    lv_obj_t *snooze;
    lv_obj_t *status;
} s_card;

static struct {
    lv_obj_t *panel;
    lv_obj_t *enabled[2];
    lv_obj_t *hour[2];
    lv_obj_t *minute[2];
    lv_obj_t *snooze_min;
    lv_obj_t *max_count;
    lv_obj_t *error;
} s_dialog;

/* 初めて設定を使うときに、共通の初期値を読み込む。 */
static void ensure_settings(void) {
    if (s_initialized)
        return;
    s_settings = nk_alarm_settings_default();
    s_initialized = true;
}

/* 有効なら時刻、無効ならオフという要約を表示する。 */
static void update_day_label(lv_obj_t *label, const char *name, const nk_alarm_day_setting *day) {
    if (day->enabled)
        lv_label_set_text_fmt(label, "%s %d:%02d", name, day->hour, day->minute);
    else
        lv_label_set_text_fmt(label, "%s オフ", name);
}

/* 作成済みのカードがあれば、現在の設定で要約を更新する。 */
static void refresh_card(void) {
    if (s_card.root == NULL)
        return;
    lv_label_set_text(s_card.status, s_schedule_status);
    lv_obj_set_hidden(s_card.status, s_schedule_status[0] == '\0');
    update_day_label(s_card.weekday, "平日", &s_settings.weekday);
    update_day_label(s_card.weekend, "休日", &s_settings.weekend);
    if (s_settings.max_count == 0)
        lv_label_set_text(s_card.snooze, "スヌーズなし");
    else
        lv_label_set_text_fmt(s_card.snooze, "スヌーズ %d分・%d回まで", s_settings.snooze_min,
                              s_settings.max_count);
}

/* アプリ起動時やテスト開始時に設定を初期値へ戻す。 */
void nk_ui_alarm_reset_settings(void) {
    s_schedule_status[0] = '\0';
    s_settings = nk_alarm_settings_default();
    s_initialized = true;
    refresh_card();
}

/* 保存済み設定を読み終えてから、DBの参照と画面上の設定をまとめて切り替える。 */
nk_result nk_ui_alarm_attach_database(nk_data *data) {
    if (data == NULL)
        return NK_ERROR_ARGUMENT;
    nk_alarm_settings loaded;
    nk_result result = nk_data_alarm_settings_load(data, &loaded);
    if (result != NK_OK)
        return result;
    s_database = data;
    s_settings = loaded;
    s_initialized = true;
    refresh_card();
    return NK_OK;
}

/* 所有者がDBを閉じる前に、借りていた参照を捨てる。 */
void nk_ui_alarm_detach_database(void) {
    s_database = NULL;
}

/* 現在の設定を値としてコピーして返す。 */
nk_alarm_settings nk_ui_alarm_get_settings(void) {
    ensure_settings();
    return s_settings;
}

/* 入力を確認してから設定全体を反映し、表示中の要約も更新する。 */
bool nk_ui_alarm_set_settings(const nk_alarm_settings *settings) {
    if (!nk_alarm_settings_valid(settings))
        return false;
    if (s_database != NULL && nk_data_alarm_settings_save(s_database, settings) != NK_OK)
        return false;
    s_settings = *settings;
    s_initialized = true;
    refresh_card();
    return true;
}

/* OS予約の結果をコピーして保持し、現在のカードにも反映する。 */
void nk_ui_alarm_set_schedule_status(const char *text) {
    (void)lv_snprintf(s_schedule_status, sizeof(s_schedule_status), "%s", text != NULL ? text : "");
    refresh_card();
}

/* カードが画面切り替えで削除されたら、部品への参照を捨てる。 */
static void on_card_deleted(lv_event_t *event) {
    if (lv_event_get_target(event) == s_card.root)
        memset(&s_card, 0, sizeof(s_card));
}

/* 設定画面が閉じられたら、入力部品への参照を捨てる。 */
static void on_dialog_deleted(lv_event_t *event) {
    if (lv_event_get_target(event) == s_dialog.panel)
        memset(&s_dialog, 0, sizeof(s_dialog));
}

/* オフにした日の時刻部品を無効にする。時刻そのものは保持する。 */
static void update_day_controls(unsigned int index) {
    bool enabled = lv_obj_is_checked(s_dialog.enabled[index]);
    lv_obj_set_disabled(s_dialog.hour[index], !enabled);
    lv_obj_set_disabled(s_dialog.minute[index], !enabled);
}

/* 平日・休日のスイッチ操作を、その日の入力部品へ反映する。 */
static void on_day_changed(lv_event_t *event) {
    unsigned int index = (unsigned int)(uintptr_t)lv_event_get_user_data(event);
    if (index < 2)
        update_day_controls(index);
}

/* スヌーズを0回にしたときは、長さの選択を無効にする。 */
static void on_count_changed(lv_event_t *event) {
    (void)event;
    lv_obj_set_disabled(s_dialog.snooze_min, lv_dropdown_get_selected(s_dialog.max_count) == 0);
}

/* 変更途中の値を反映せずに設定画面を閉じる。 */
static void on_cancel_clicked(lv_event_t *event) {
    (void)event;
    nk_modal_close();
}

/* すべての入力値をまとめ、検証が成功した場合だけ設定を更新する。 */
static void on_apply_clicked(lv_event_t *event) {
    (void)event;
    nk_alarm_settings draft = nk_ui_alarm_get_settings();
    nk_alarm_day_setting *days[] = {&draft.weekday, &draft.weekend};
    for (unsigned int i = 0; i < 2; ++i) {
        days[i]->enabled = lv_obj_is_checked(s_dialog.enabled[i]);
        days[i]->hour = (int)lv_roller_get_selected(s_dialog.hour[i]);
        days[i]->minute = (int)lv_roller_get_selected(s_dialog.minute[i]);
    }
    draft.snooze_min = ((int)lv_dropdown_get_selected(s_dialog.snooze_min) + 1) * 5;
    draft.max_count = (int)lv_dropdown_get_selected(s_dialog.max_count);
    if (nk_ui_alarm_set_settings(&draft))
        nk_modal_close();
    else {
        lv_label_set_text(s_dialog.error, "設定を保存できませんでした。もう一度お試しください。");
        lv_obj_set_hidden(s_dialog.error, false);
        lv_obj_scroll_to_view(s_dialog.error, LV_ANIM_OFF);
    }
}

/* 時は00～23、分は00～59から選ぶローラーを作る。 */
static lv_obj_t *create_time_roller(lv_obj_t *parent, bool hour, int selected) {
    char options[180];
    int count = hour ? 24 : 60;
    for (int i = 0; i < count; ++i) {
        size_t offset = (size_t)i * 3;
        (void)lv_snprintf(options + offset, sizeof(options) - offset,
                          i + 1 == count ? "%02d" : "%02d\n", i);
    }
    lv_obj_t *roller = lv_roller_create(parent);
    lv_obj_set_style_text_font(roller, nk_font(NK_FS_BODY, false), LV_PART_MAIN);
    lv_obj_set_style_text_font(roller, nk_font(NK_FS_BODY, true), LV_PART_SELECTED);
    lv_obj_set_style_text_color(roller, NK_INK_2, LV_PART_MAIN);
    lv_obj_set_style_text_color(roller, NK_INK, LV_PART_SELECTED);
    lv_obj_set_style_bg_color(roller, NK_CARD_2, LV_PART_MAIN);
    lv_obj_set_style_bg_color(roller, NK_SELECT, LV_PART_SELECTED);
    lv_obj_set_style_opa(roller, LV_OPA_40, LV_STATE_DISABLED);
    lv_roller_set_options(roller, options, LV_ROLLER_MODE_NORMAL);
    lv_roller_set_visible_row_count(roller, 3);
    lv_roller_set_selected(roller, (uint32_t)selected, LV_ANIM_OFF);
    lv_obj_set_width(roller, 64);
    return roller;
}

/* 平日または休日の有効スイッチと時刻の入力部品を作る。 */
static void build_day_controls(lv_obj_t *panel, unsigned int index, const char *name,
                               const nk_alarm_day_setting *day) {
    lv_obj_t *heading = nk_box(panel, LV_FLEX_FLOW_ROW);
    nk_text(heading, name, NK_FS_BODY, true, NK_INK);
    s_dialog.enabled[index] = nk_switch(heading, day->enabled);

    lv_obj_t *row = nk_box(panel, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    s_dialog.hour[index] = create_time_roller(row, true, day->hour);
    nk_text(row, "時", NK_FS_BODY, false, NK_INK_2);
    s_dialog.minute[index] = create_time_roller(row, false, day->minute);
    nk_text(row, "分", NK_FS_BODY, false, NK_INK_2);

    lv_obj_add_event_cb(s_dialog.enabled[index], on_day_changed, LV_EVENT_VALUE_CHANGED,
                        (void *)(uintptr_t)index);
    update_day_controls(index);
}

/* ラベルと、スヌーズの設定を選ぶドロップダウンを作る。 */
static lv_obj_t *create_choice(lv_obj_t *panel, const char *label, const char *options,
                               uint32_t selected) {
    lv_obj_t *row = nk_box(panel, LV_FLEX_FLOW_ROW);
    lv_obj_t *caption = nk_wrap_text(row, label, NK_FS_BODY, false, NK_INK);
    lv_obj_set_width(caption, 0);
    lv_obj_set_flex_grow(caption, 1);
    lv_obj_t *choice = lv_dropdown_create(row);
    lv_dropdown_set_symbol(choice, "▼");
    lv_dropdown_set_options(choice, options);
    lv_dropdown_set_selected(choice, selected);
    lv_obj_set_width(choice, 100);
    lv_obj_set_style_text_font(choice, nk_font(NK_FS_BODY, false), 0);
    lv_obj_set_style_text_color(choice, NK_INK, 0);
    lv_obj_set_style_bg_color(choice, NK_CARD_2, 0);
    lv_obj_set_style_opa(choice, LV_OPA_40, LV_STATE_DISABLED);
    lv_obj_set_style_text_font(lv_dropdown_get_list(choice), nk_font(NK_FS_BODY, false), 0);
    return choice;
}

/* 現在の値を入力部品へコピーし、変更用の画面を開く。 */
static void on_open_clicked(lv_event_t *event) {
    (void)event;
    ensure_settings();
    lv_obj_t *panel = nk_modal_create("アラームの設定");
    s_dialog.panel = panel;
    lv_obj_add_event_cb(panel, on_dialog_deleted, LV_EVENT_DELETE, NULL);
    lv_obj_set_height(panel, LV_PCT(94));
    lv_obj_set_scrollable(panel, true);
    lv_obj_set_scroll_dir(panel, LV_DIR_VER);
    s_dialog.error = nk_wrap_text(panel, "", NK_FS_SMALL, false, NK_WARN);
    lv_obj_set_hidden(s_dialog.error, true);
    build_day_controls(panel, 0, "平日", &s_settings.weekday);
    build_day_controls(panel, 1, "休日", &s_settings.weekend);
    s_dialog.snooze_min = create_choice(panel, "スヌーズの長さ", "5分\n10分\n15分",
                                        (uint32_t)(s_settings.snooze_min / 5 - 1));
    s_dialog.max_count = create_choice(panel, "スヌーズの回数", "0回\n1回\n2回\n3回\n4回\n5回",
                                       (uint32_t)s_settings.max_count);
    lv_obj_add_event_cb(s_dialog.max_count, on_count_changed, LV_EVENT_VALUE_CHANGED, NULL);
    on_count_changed(NULL);
    lv_obj_t *apply = nk_button(panel, "適用する", true);
    lv_obj_add_event_cb(apply, on_apply_clicked, LV_EVENT_CLICKED, NULL);
    lv_obj_t *cancel = nk_button(panel, "キャンセル", false);
    lv_obj_add_event_cb(cancel, on_cancel_clicked, LV_EVENT_CLICKED, NULL);
}

/* 既存の睡眠モード画面に、設定を変更できるアラームカードを組み込む。 */
void nk_ui_alarm_build_card(lv_obj_t *parent) {
    ensure_settings();
    s_card.root = nk_card(parent);
    lv_obj_add_event_cb(s_card.root, on_card_deleted, LV_EVENT_DELETE, NULL);
    nk_card_title(s_card.root, "アラーム", NULL);
    s_card.weekday = nk_text(s_card.root, "", NK_FS_TITLE, true, NK_INK);
    s_card.weekend = nk_text(s_card.root, "", NK_FS_BODY, false, NK_INK_2);
    s_card.snooze = nk_wrap_text(s_card.root, "", NK_FS_SMALL, false, NK_INK_2);
    s_card.status = nk_wrap_text(s_card.root, "", NK_FS_SMALL, false, NK_INK_2);
    refresh_card();
    lv_obj_t *button = nk_button(s_card.root, "時刻・スヌーズを変更", false);
    lv_obj_add_event_cb(button, on_open_clicked, LV_EVENT_CLICKED, NULL);
}
