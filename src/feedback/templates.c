#include "templates.h"

#include <stddef.h>

static const nk_feedback_template templates[] = {
    {.rule = NK_FB_RULE_01,
     .rule_id = "FB-01",
     .priority = 3,
     .title = "寝る時刻をそろえてみませんか",
     .body = "この 1 週間、寝ついた時刻は {earliest}〜{latest} と、{range} の幅がありました。"
             "毎晩の時刻が近いほど、体内時計が整いやすくなります。",
     .evidence = {{"寝ついた時刻の中央値", "{median}"},
                  {"いちばん早い日", "{earliest}"},
                  {"いちばん遅い日", "{latest}"}},
     .steps = {"{median} ごろに布団に入る日を、まず週に 3 日つくる",
               "寝る時刻を先に決めて、お風呂や片づけはそこから逆算する",
               "おやすみの通知を {reminder} にセットする"}},
    {.rule = NK_FB_RULE_02,
     .rule_id = "FB-02",
     .priority = 2,
     .title = "休日の夜も、平日に近い時刻に",
     .body = "休日は平日より {diff} ほど遅く寝ついていました。"
             "差が小さいほど、週明けの朝が楽になりやすいです。",
     .evidence = {{"平日", "{weekday_median}"}, {"休日", "{weekend_median}"}},
     .steps = {"休日の夜も、平日から 1 時間以内に布団に入る",
               "休日の朝も、平日から 1 時間以内に起きる"}},
    {.rule = NK_FB_RULE_03,
     .rule_id = "FB-03",
     .priority = 3,
     .title = "寝る時刻を 15 分だけ早めてみませんか",
     .body = "目標の {target} まで、平均で {short} 届かない夜がありました。"
             "一度に大きく変えるより、15 分ずつ早めるほうが続けやすいです。",
     .evidence = {{"目標に届かなかった夜", "{n}／7 夜"}, {"平均の睡眠時間", "{avg_tst}"}},
     .steps = {"{suggest_bed} ごろに布団に入る"}},
    {.rule = NK_FB_RULE_04,
     .rule_id = "FB-04",
     .priority = 2,
     .title = "寝る前の 30 分を、ゆるやかに",
     .body = "寝つくまでに 30 分以上かかったと推定される夜が {n} 夜ありました。"
             "寝る前の過ごし方を一定にすると、寝つきやすくなることがあります。",
     .steps = {"寝る 30 分前に画面を見る時間を終える", "入眠サウンドを試す",
               "眠くなってから布団に入る"}},
    {.rule = NK_FB_RULE_05,
     .rule_id = "FB-05",
     .priority = 2,
     .title = "サウンドが合っているようです",
     .body = "サウンドを使った夜は、使わなかった夜より寝つきが平均 {diff} 短い傾向がありました。",
     .evidence = {{"サウンドあり", "{with_sol}（{n_with} 夜）"},
                  {"サウンドなし", "{without_sol}（{n_without} 夜）"}},
     .steps = {"今夜も「{sound_name}」を使う"}},
    {.rule = NK_FB_RULE_06,
     .rule_id = "FB-06",
     .priority = 2,
     .title = "夜中の物音をやわらげる工夫を",
     .body = "大きな音のすぐあとに目が覚めたと推定される場面が、{n} 夜ありました。"
             "一定の環境音を小さく流すと、物音が気になりにくくなることがあります。",
     .steps = {"ホワイトノイズを小さめの音量で朝まで流す", "窓やドアのすき間を見直す"}},
    {.rule = NK_FB_RULE_07,
     .rule_id = "FB-07",
     .priority = 2,
     .title = "明け方の光で目が覚めているかもしれません",
     .body = "部屋が明るくなり始めた頃に目覚めた朝が {n} 回ありました。"
             "起きる時刻まで、カーテンを閉めたままにしてみませんか。",
     .evidence = {{"目覚めた時刻", "{wake_times}"}, {"明るくなり始めた時刻", "{light_times}"}},
     .steps = {"カーテンを開ける時刻を {alarm} に合わせる", "遮光の性能が高いカーテンを検討する"}},
    {.rule = NK_FB_RULE_08,
     .rule_id = "FB-08",
     .priority = 2,
     .title = "アラームの少し前に、光を入れてみませんか",
     .body = "スヌーズを 2 回以上使った朝が {n} 回ありました。"
             "アラームの 10 分前にカーテンを開けると、光で目覚めやすくなることがあります。",
     .steps = {"アラームの 10 分前にカーテンを開ける"}},
    {.rule = NK_FB_RULE_09,
     .rule_id = "FB-09",
     .priority = 1,
     .title = "起きたら、まず光を",
     .body = "起きてから 30 分以内に外の光を浴びると、夜に眠くなる時刻が安定しやすくなります。",
     .steps = {"朝はカーテンを開けてから身支度をする",
               "スマートカーテンをつなぐと、起きる前に自動で開けられます"}},
    {.rule = NK_FB_RULE_10,
     .rule_id = "FB-10",
     .priority = 1,
     .title = "いびきが記録された夜が続いています",
     .body = "いびきらしい音が 30 分以上続いた夜が {n} 夜ありました。"
             "横向きで寝ると、いびきが減ることがあります。",
     .steps = {"横向きで寝やすいよう、抱き枕を使う", "寝る直前の飲酒を控えめにする"}},
    {.rule = NK_FB_RULE_11,
     .variant = NK_FB_VARIANT_SCORE_UP,
     .rule_id = "FB-11",
     .priority = 2,
     .title = "スコアが上向いています（直近 7 日の平均 {avg}、前の 7 日より {diff} 点高い）",
     .body = "この調子で続けてみましょう。"},
    {.rule = NK_FB_RULE_11,
     .variant = NK_FB_VARIANT_REGULAR,
     .rule_id = "FB-11",
     .priority = 2,
     .title = "寝る時刻がそろっています（幅 {range}）",
     .body = "この調子で続けてみましょう。"},
    {.rule = NK_FB_RULE_11,
     .variant = NK_FB_VARIANT_TARGET,
     .rule_id = "FB-11",
     .priority = 2,
     .title = "目標の睡眠時間に届いた夜が {n} 夜ありました",
     .body = "この調子で続けてみましょう。"},
    {.rule = NK_FB_RULE_12,
     .rule_id = "FB-12",
     .priority = 1,
     .title = "つらさが続くときは、相談もできます",
     .body = "この 2 週間、寝つきに時間がかかった夜や、短い睡眠の夜が多く記録されています。"
             "日中のつらさが続くときは、医療機関（睡眠外来など）で相談することもできます。"},
    {.rule = NK_FB_RULE_13,
     .rule_id = "FB-13",
     .priority = 2,
     .title = "スマホの置き場所を確かめてみませんか",
     .body = "計測できた時間が少ない夜が続きました。"
             "枕元のマットレスの上に、充電しながら置くと、記録が安定しやすくなります。",
     .steps = {"置き方を確かめる（10 秒の試し計測を開く）"}},
};

const nk_feedback_template *nk_feedback_get_template(nk_feedback_rule rule,
                                                     nk_feedback_variant variant) {
    for (size_t i = 0; i < sizeof(templates) / sizeof(templates[0]); ++i) {
        if (templates[i].rule == rule && templates[i].variant == variant) {
            return &templates[i];
        }
    }
    return NULL;
}
