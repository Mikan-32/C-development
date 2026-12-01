#include "result_view.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

typedef struct nk_result_text {
    char text[NK_APP_RESULT_TEXT_CAPACITY];
    size_t used;
    nk_result result;
} nk_result_text;

static void append(nk_result_text *text, const char *format, ...) {
    if (text->result != NK_OK) {
        return;
    }
    va_list arguments;
    va_start(arguments, format);
    int count =
        vsnprintf(text->text + text->used, sizeof(text->text) - text->used, format, arguments);
    va_end(arguments);
    if (count < 0 || (size_t)count >= sizeof(text->text) - text->used) {
        text->result = NK_ERROR_FORMAT;
        return;
    }
    text->used += (size_t)count;
}

static nk_result publish(const nk_result_text *text, char *out_text, size_t capacity) {
    if (text->result != NK_OK) {
        return text->result;
    }
    if (text->used >= capacity) {
        return NK_ERROR_FORMAT;
    }
    memcpy(out_text, text->text, text->used + 1);
    return NK_OK;
}

static void duration(nk_result_text *text, const char *label, nk_optional_double value,
                     int visible) {
    char formatted[64];
    if (!visible || !value.has_value) {
        append(text, "%s: 未算出\n", label);
    } else if (!isfinite(value.value) || value.value < 0 || value.value > 840 ||
               nk_feedback_format_duration(value.value, formatted, sizeof(formatted)) != NK_OK) {
        text->result = NK_ERROR_FORMAT;
    } else {
        append(text, "%s: %s\n", label, formatted);
    }
}

static void clock_text(nk_result_text *text, const char *label, int64_t utc_ms, int tz_min,
                       int visible) {
    if (!visible) {
        append(text, "%s: 未算出\n", label);
        return;
    }
    if (utc_ms < 0) {
        text->result = NK_ERROR_FORMAT;
        return;
    }
    int64_t local_ms = (utc_ms % INT64_C(86400000) + (int64_t)tz_min * 60000) % INT64_C(86400000);
    if (local_ms < 0) {
        local_ms += INT64_C(86400000);
    }
    char formatted[32];
    if (nk_feedback_format_clock((double)local_ms / 60000, formatted, sizeof(formatted)) != NK_OK) {
        text->result = NK_ERROR_FORMAT;
    } else {
        append(text, "%s: %s\n", label, formatted);
    }
}

static void reasons(nk_result_text *text, unsigned int flags) {
    static const char *messages[] = {
        "マイクを使わずに計測しました。いびき・呼吸数は記録していません。",
        "体の動きを計測できませんでした。端末を再起動して、もう一度お試しください。",
        "有効な計測が30分に届かなかったため、分析していません。次の夜も計測してください。",
        "計測できなかった区間があります。電池の最適化の設定を確認してください。",
        "計測できた時間が全体の7割に届きませんでした。充電しながらの計測をお試しください。",
        "計測できた時間が3時間に届かなかったため、参考値です。",
        "スマホがベッドの上にないようでした。枕元のマットレスの上に置いてください。",
        "マイクを使えない時間がありました。ほかのアプリの使用状況を確認してください。",
        "電池残量が少なくなり計測が止まりました。充電しながらの計測をお試しください。",
        "傾向は3夜分の記録がそろうと表示されます。続けて計測してください。",
        "分析を完了できませんでした。保存したデータでもう一度分析してください。"};
    for (size_t i = 0; i < sizeof(messages) / sizeof(messages[0]); ++i) {
        if (flags & (1U << (i + 1))) {
            append(text, "\n%s\n", messages[i]);
        }
    }
}

nk_result nk_app_format_night_result(const nk_app_night_analysis *result, char *out_text,
                                     size_t capacity) {
    if (result == NULL || out_text == NULL || capacity == 0) {
        return NK_ERROR_ARGUMENT;
    }
    if (result->session_id <= 0 || result->computed_ms < 0 || result->tz_min < -840 ||
        result->tz_min > 840 ||
        memchr(result->night_date, '\0', sizeof(result->night_date)) == NULL ||
        result->stages.quality.quality < NK_ANALYSIS_QUALITY_OK ||
        result->stages.quality.quality > NK_ANALYSIS_QUALITY_FAILED ||
        !isfinite(result->metrics.valid_min) || result->metrics.valid_min < 0 ||
        result->metrics.valid_min > 840) {
        return NK_ERROR_FORMAT;
    }
    nk_result_text text = {0};
    int failed = result->stages.quality.quality == NK_ANALYSIS_QUALITY_FAILED;
    int insufficient = result->stages.quality.quality == NK_ANALYSIS_QUALITY_INSUFFICIENT;
    int metrics = !failed && result->visibility.show_metrics;
    int reference = insufficient || result->visibility.confidence == NK_CONFIDENCE_LOW;
    int score_visible = metrics && result->visibility.show_score && result->score.score.has_value &&
                        result->score.usable_weight >= 70 &&
                        !(result->stages.quality.reasons & NK_ANALYSIS_Q07);
    if (result->night_date[0] != '\0') {
        append(&text, "%s の計測\n", result->night_date);
    }
    append(&text, "品質: %s\n",
           failed         ? "取得不足・分析未完了"
           : insufficient ? "不足"
                          : "分析可能");
    duration(&text, "取得できた時間", (nk_optional_double){1, result->metrics.valid_min}, 1);
    if (!score_visible) {
        append(&text, "スコア: 未算出\n");
    } else if (result->score.score.value < 0 || result->score.score.value > 100) {
        return NK_ERROR_FORMAT;
    } else {
        int score = result->score.score.value;
        const char *label =
            insufficient || result->score.reference_only || result->visibility.score_reference_only
                ? "参考値"
            : score >= 85 ? "とても良い"
            : score >= 70 ? "良い"
            : score >= 55 ? "まずまず"
                          : "回復を優先";
        append(&text, "スコア: %d点（%s）\n", score, label);
    }
    duration(&text, reference ? "睡眠時間（参考値）" : "睡眠時間（推定）", result->metrics.tst_min,
             metrics);
    duration(&text, reference ? "寝つくまで（参考値）" : "寝つくまで（推定）",
             result->metrics.sol_min, metrics);
    duration(&text, reference ? "中途覚醒（参考値）" : "中途覚醒（推定）", result->metrics.waso_min,
             metrics);
    if (metrics && result->metrics.se.has_value) {
        double efficiency = result->metrics.se.value;
        if (!isfinite(efficiency) || efficiency < 0 || efficiency > 1) {
            return NK_ERROR_FORMAT;
        }
        append(&text, "睡眠効率%s: %d%%\n", reference ? "（参考値）" : "（推定）",
               (int)floor(efficiency * 100 + 0.5));
    } else {
        append(&text, "睡眠効率: 未算出\n");
    }
    int interval = metrics && result->metrics.has_sleep_interval;
    if (interval && result->metrics.final_wake_ms < result->metrics.onset_ms) {
        return NK_ERROR_FORMAT;
    }
    clock_text(&text, reference ? "寝ついた時刻（参考値）" : "寝ついた時刻（推定）",
               result->metrics.onset_ms, result->tz_min, interval);
    clock_text(&text, reference ? "最後に目覚めた時刻（参考値）" : "最後に目覚めた時刻（推定）",
               result->metrics.final_wake_ms, result->tz_min, interval);
    if (metrics && result->visibility.show_stages && result->visibility.show_stage_breakdown &&
        !insufficient) {
        int stage_reference = result->visibility.stage_confidence == NK_CONFIDENCE_LOW;
        duration(&text, stage_reference ? "深い眠り（参考値）" : "深い眠り（推定）",
                 result->metrics.deep_min, 1);
        duration(&text, stage_reference ? "浅い眠り（参考値）" : "浅い眠り（推定）",
                 result->metrics.light_min, 1);
    }
    if (metrics) {
        duration(&text, reference ? "覚醒（参考値）" : "覚醒（推定）", result->metrics.wake_min, 1);
        duration(&text, "計測できなかった時間",
                 (nk_optional_double){1, result->metrics.unknown_min}, 1);
    }
    int microphone = !failed && !(result->stages.quality.reasons & NK_ANALYSIS_Q01);
    if (microphone && result->visibility.show_snore && result->audio.snore_min.has_value) {
        duration(&text, "いびき", result->audio.snore_min, 1);
    } else {
        append(&text, "いびき: この夜は記録していません\n");
    }
    if (microphone && result->visibility.show_breath && result->audio.breath_bpm.has_value) {
        double breath = result->audio.breath_bpm.value;
        if (!isfinite(breath) || breath <= 0) {
            return NK_ERROR_FORMAT;
        }
        append(&text, "呼吸数（推定）: %.1f回/分\n", breath);
    } else {
        append(&text, "呼吸数: この夜は記録していません\n");
    }
    if (score_visible) {
        static const char *names[] = {"睡眠時間", "寝つき", "連続性", "効率", "規則性"};
        static const int weights[] = {30, 15, 25, 15, 15};
        append(&text, "\nスコアの内訳\n");
        for (size_t i = 0; i < NK_SCORE_PART_COUNT; ++i) {
            nk_optional_double part = result->score.parts[i];
            if (!part.has_value) {
                append(&text, "%s: 未算出\n", names[i]);
            } else if (!isfinite(part.value) || part.value < 0 || part.value > weights[i]) {
                return NK_ERROR_FORMAT;
            } else {
                append(&text, "%s: %.2f / %d点\n", names[i], part.value, weights[i]);
            }
        }
    }
    reasons(&text, result->stages.quality.reasons);
    return publish(&text, out_text, capacity);
}

static int valid_text(const char *text, size_t capacity) {
    return text[0] != '\0' && memchr(text, '\0', capacity) != NULL;
}

nk_result nk_app_format_feedback(const nk_feedback_advice *advice, char *out_text,
                                 size_t capacity) {
    if (advice == NULL || out_text == NULL || capacity == 0) {
        return NK_ERROR_ARGUMENT;
    }
    const nk_feedback_message *message = &advice->message;
    if (message->rule < NK_FB_RULE_01 || message->rule > NK_FB_RULE_13 ||
        !valid_text(message->title, sizeof(message->title)) ||
        !valid_text(message->body, sizeof(message->body)) || message->evidence_count > 3 ||
        message->step_count > 3) {
        return NK_ERROR_FORMAT;
    }
    nk_result_text text = {0};
    append(&text, "%s\n\n%s\n", message->title, message->body);
    if (message->evidence_count != 0) {
        append(&text, "\n根拠\n");
    }
    for (size_t i = 0; i < message->evidence_count; ++i) {
        const nk_feedback_evidence *item = &message->evidence[i];
        if (!valid_text(item->name, sizeof(item->name)) ||
            !valid_text(item->value, sizeof(item->value))) {
            return NK_ERROR_FORMAT;
        }
        append(&text, "%s: %s\n", item->name, item->value);
    }
    if (message->step_count != 0) {
        append(&text, "\nできること\n");
    }
    for (size_t i = 0; i < message->step_count; ++i) {
        if (!valid_text(message->steps[i], sizeof(message->steps[i]))) {
            return NK_ERROR_FORMAT;
        }
        append(&text, "%zu. %s\n", i + 1, message->steps[i]);
    }
    return publish(&text, out_text, capacity);
}

static size_t utf8_length(const unsigned char *text, size_t remaining) {
    if (text[0] < 0x80) {
        return 1;
    }
    size_t count = text[0] >= 0xc2 && text[0] <= 0xdf   ? 2
                   : text[0] >= 0xe0 && text[0] <= 0xef ? 3
                   : text[0] >= 0xf0 && text[0] <= 0xf4 ? 4
                                                        : 0;
    if (count == 0 || count > remaining) {
        return 0;
    }
    for (size_t i = 1; i < count; ++i) {
        if (text[i] < 0x80 || text[i] > 0xbf) {
            return 0;
        }
    }
    if ((text[0] == 0xe0 && text[1] < 0xa0) || (text[0] == 0xed && text[1] >= 0xa0) ||
        (text[0] == 0xf0 && text[1] < 0x90) || (text[0] == 0xf4 && text[1] >= 0x90)) {
        return 0;
    }
    return count;
}

nk_result nk_app_result_text_page(const char *text, size_t page, char *out_text, size_t capacity,
                                  int *out_has_more) {
    if (text == NULL || out_text == NULL || capacity == 0 || out_has_more == NULL) {
        return NK_ERROR_ARGUMENT;
    }
    size_t length = 0;
    while (length < NK_APP_RESULT_TEXT_CAPACITY && text[length] != '\0') {
        ++length;
    }
    if (length == NK_APP_RESULT_TEXT_CAPACITY) {
        return NK_ERROR_FORMAT;
    }
    for (size_t offset = 0; offset < length;) {
        size_t count = utf8_length((const unsigned char *)text + offset, length - offset);
        if (count == 0) {
            return NK_ERROR_FORMAT;
        }
        offset += count;
    }
    size_t offset = 0;
    size_t current = 0;
    do {
        size_t begin = offset;
        size_t last_line_end = begin;
        size_t rows = 1;
        size_t columns = 0;
        while (offset < length) {
            size_t count = utf8_length((const unsigned char *)text + offset, length - offset);
            if (text[offset] == '\n' || text[offset] == '\r' ||
                (count == 3 && memcmp(text + offset, "\xe2\x80\xa8", 3) == 0) ||
                (count == 3 && memcmp(text + offset, "\xe2\x80\xa9", 3) == 0)) {
                offset += count;
                last_line_end = offset;
                columns = 0;
                if (++rows > 10) {
                    break;
                }
                continue;
            }
            size_t width = count == 1 ? (text[offset] == '\t' ? 32 : 1) : 2;
            if (columns + width > 32) {
                if (++rows > 10) {
                    break;
                }
                columns = 0;
            }
            columns += width;
            offset += count;
        }
        /* 収まる行は途中で切らず、次のページへ送る。長い1行だけは文字境界で分割する。 */
        if (offset < length && last_line_end > begin) {
            offset = last_line_end;
        }
        if (current == page) {
            size_t count = offset - begin;
            if (count >= capacity) {
                return NK_ERROR_FORMAT;
            }
            memmove(out_text, text + begin, count);
            out_text[count] = '\0';
            *out_has_more = offset < length;
            return NK_OK;
        }
        ++current;
    } while (offset < length);
    return NK_ERROR_FORMAT;
}
