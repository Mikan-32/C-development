#ifndef NK_APP_RESULT_VIEW_H
#define NK_APP_RESULT_VIEW_H

#include "feedback_generate.h"
#include "night_analysis.h"

#define NK_APP_RESULT_TEXT_CAPACITY 8192
#define NK_APP_RESULT_PAGE_CAPACITY 1024

/*
 * 完了した分析結果を日本語の表示文へコピーする。visibilityとhas_valueを両方確認する。
 * FAILEDとQ07ではスコアを出さず、INSUFFICIENTは参考値として表示する。
 * 時刻は計測時のtz_minを使う。欠損値は0で補わない。深い・浅いの表示条件も守る。
 * 入力は呼び出し中だけ借用する。出力は呼び出し側が所有し、解放は不要。
 * NULL・容量0はARGUMENT、内容不正・容量不足はFORMAT。失敗時は出力を変更しない。
 * DB・表示履歴・設定は変更しない。
 */
nk_result nk_app_format_night_result(const nk_app_night_analysis *result, char *out_text,
                                     size_t capacity);

/* 根拠・手順を含めて文面をコピーする。設定変更や適用履歴の記録は行わない。 */
nk_result nk_app_format_feedback(const nk_feedback_advice *advice, char *out_text, size_t capacity);

/*
 * UTF-8文を最大10行・半角換算32桁を目安に区切る。pageは0から。
 * 改行位置を優先する。1ページを超える長い行だけ文字境界で区切り、文章は省略しない。
 * 入力は末尾NULを含めTEXT_CAPACITY以内。空文はpage=0だけ成功する。
 * 不正UTF-8・存在しないページ・容量不足はFORMAT。失敗時は両出力を変更しない。
 */
nk_result nk_app_result_text_page(const char *text, size_t page, char *out_text, size_t capacity,
                                  int *out_has_more);

#endif
