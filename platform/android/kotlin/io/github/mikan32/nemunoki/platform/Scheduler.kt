package io.github.mikan32.nemunoki.platform

import android.app.AlarmManager
import android.app.PendingIntent
import android.content.Context
import android.content.Intent
import android.content.SharedPreferences
import android.os.Build
import android.util.Log
import org.json.JSONObject

/**
 * AlarmManager への予約の登録と取り消し。
 *
 * 予約の内容（時刻・種類・通知の文面）は、再起動後に登録し直せるよう保存しておく。
 * 保存先はデバイス保護ストレージ（端末のロックを一度も解除していない状態でも読める）にする。
 * いつ予約するか・次の予約をどうするかは C が決める。ここは登録するだけ。
 */
object Scheduler {
    private const val TAG = "NkScheduler"
    private const val PREFS = "nk_schedule"
    internal const val ACTION_FIRE = "io.github.mikan32.nemunoki.action.FIRE"
    internal const val EXTRA_ID = "io.github.mikan32.nemunoki.extra.SCHEDULE_ID"
    internal const val EXTRA_KIND = "io.github.mikan32.nemunoki.extra.SCHEDULE_KIND"

    /** 再起動などで時刻を過ぎてしまったアラームを、まだ鳴らしてよい時間。 */
    private const val MISSED_ALARM_GRACE_MS = 10 * 60 * 1000L
    private const val REQUEST_SHOW = 1

    // Cのnk_resultと同じ値。JNIの境界でも結果の意味を変えない。
    internal const val RESULT_OK = 0
    internal const val RESULT_ARGUMENT = -1
    internal const val RESULT_IO = -7
    internal const val RESULT_PERMISSION = -9

    data class Entry(
        val id: Int,
        val atMs: Long,
        val kind: Int,
        val flags: Int,
        val timeoutMs: Int,
        val title: String,
        val body: String,
    )

    /** アラームは許可と保存結果を確認し、それ以外の予約は従来の方式で登録する。 */
    @Synchronized
    fun schedule(context: Context, entry: Entry): Boolean {
        if (entry.kind == NativeBridge.SCHED_ALARM) {
            val alarmEntry = entry.copy(timeoutMs = if (entry.timeoutMs == 0) 600_000 else entry.timeoutMs)
            return scheduleAlarm(context, alarmEntry) == RESULT_OK
        }
        prefs(context).edit().putString(key(entry.id), toJson(entry)).commit()
        return register(context, entry)
    }

    /** 許可を確認して予約を保存・登録する。登録失敗時は以前の予約に戻す。 */
    @Synchronized
    fun scheduleAlarm(context: Context, entry: Entry): Int {
        if (entry.id !in 1..99_999 || entry.atMs <= System.currentTimeMillis() ||
            entry.kind != NativeBridge.SCHED_ALARM ||
            entry.flags and NativeBridge.SCHED_FLAG_SNOOZE.inv() != 0 ||
            entry.timeoutMs !in 1..600_000)
            return RESULT_ARGUMENT
        if (!alarmPermissions(context))
            return RESULT_PERMISSION

        val p = prefs(context)
        val previous = p.getString(key(entry.id), null)
        val previousEntry = previous?.let(::fromJson)
        if (previous != null && previousEntry == null)
            return RESULT_IO
        if (previousEntry != null && previousEntry.kind != NativeBridge.SCHED_ALARM)
            return RESULT_ARGUMENT

        if (!p.edit().putString(key(entry.id), toJson(entry)).commit()) {
            restoreEntry(p, entry.id, previous)
            return RESULT_IO
        }
        try {
            if (register(context, entry))
                return RESULT_OK
        } catch (e: Exception) {
            Log.w(TAG, "alarm registration failed (id=${entry.id})", e)
        }

        // 登録途中のPendingIntentを捨て、失敗した新しい予約が復元されるのを防ぐ。
        try {
            cancelOperation(context, entry.id)
        } catch (e: Exception) {
            Log.w(TAG, "alarm cleanup failed (id=${entry.id})", e)
        }
        val restored = restoreEntry(p, entry.id, previous)
        if (previousEntry != null) {
            try {
                register(context, previousEntry)
            } catch (e: Exception) {
                Log.w(TAG, "previous alarm could not be registered (id=${entry.id})", e)
            }
        }
        if (!restored)
            return RESULT_IO
        return if (alarmPermissions(context)) RESULT_IO else RESULT_PERMISSION
    }

    /** 全画面表示は予約の必須条件にせず、正確な時刻と通知の許可を確認する。 */
    private fun alarmPermissions(context: Context): Boolean =
        SystemSettings.capability(context, NativeBridge.CAP_EXACT_ALARM) &&
            SystemSettings.capability(context, NativeBridge.CAP_NOTIFICATIONS)

    /** 予約前の保存内容に戻す。永続化できなかった場合は呼び出し元にも失敗を返す。 */
    private fun restoreEntry(p: SharedPreferences, id: Int, previous: String?): Boolean {
        val editor = p.edit()
        if (previous == null) editor.remove(key(id)) else editor.putString(key(id), previous)
        val restored = editor.commit()
        if (!restored)
            Log.w(TAG, "schedule storage rollback failed (id=$id)")
        return restored
    }

    /** 未発火のアラームだけを取り消す。別の種類の予約は変更しない。 */
    @Synchronized
    fun cancelAlarm(context: Context, id: Int): Int {
        if (id !in 1..99_999)
            return RESULT_ARGUMENT
        val p = prefs(context)
        val raw = p.getString(key(id), null)
        val entry = raw?.let(::fromJson)
        if (raw != null && entry == null)
            return RESULT_IO
        if (entry != null && entry.kind != NativeBridge.SCHED_ALARM)
            return RESULT_ARGUMENT
        cancelOperation(context, id)
        return if (p.edit().remove(key(id)).commit()) RESULT_OK else RESULT_IO
    }

    /** 従来の汎用取り消し。保存に失敗した場合はNativeBridgeのguardに知らせる。 */
    @Synchronized
    fun cancel(context: Context, id: Int) {
        cancelOperation(context, id)
        check(prefs(context).edit().remove(key(id)).commit()) { "schedule removal failed" }
    }

    /** Androidに渡した予約とPendingIntentを取り消す。通知の鳴動はここでは止めない。 */
    private fun cancelOperation(context: Context, id: Int) {
        val pending = PendingIntent.getBroadcast(
            context, id, fireIntent(context, id, -1),
            PendingIntent.FLAG_NO_CREATE or PendingIntent.FLAG_IMMUTABLE,
        )
        if (pending != null) {
            alarmManager(context).cancel(pending)
            pending.cancel()
        }
    }

    /** 時刻・種類が一致した予約だけを1回取り出す。未来の予約は消さない。 */
    @Synchronized
    fun take(context: Context, id: Int, kind: Int): Entry? {
        val p = prefs(context)
        val entry = p.getString(key(id), null)?.let(::fromJson) ?: return null
        if (entry.kind != kind || entry.atMs > System.currentTimeMillis())
            return null
        if (!p.edit().remove(key(id)).commit()) {
            Log.w(TAG, "fired schedule could not be removed (id=$id)")
            return null
        }
        return entry
    }

    /** 再起動後・アプリの更新後・正確なアラームの許可が戻ったときに、保存してある予約を登録し直す。 */
    @Synchronized
    fun restoreAll(context: Context) {
        val p = prefs(context)
        val now = System.currentTimeMillis()
        for ((k, v) in p.all) {
            val entry = (v as? String)?.let(::fromJson)
            when {
                entry == null -> p.edit().remove(k).commit()
                entry.atMs > now -> register(context, entry)
                entry.kind == NativeBridge.SCHED_ALARM && now - entry.atMs <= MISSED_ALARM_GRACE_MS -> {
                    val retry = entry.copy(
                        atMs = now + 2_000,
                        timeoutMs = if (entry.timeoutMs == 0) 600_000 else entry.timeoutMs,
                    )
                    scheduleAlarm(context, retry)
                }
                else -> p.edit().remove(k).commit()
            }
        }
    }

    private fun register(context: Context, entry: Entry): Boolean {
        val am = alarmManager(context)
        val operation = PendingIntent.getBroadcast(
            context, entry.id, fireIntent(context, entry.id, entry.kind),
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE,
        )
        return try {
            if (entry.kind == NativeBridge.SCHED_ALARM) {
                // 目覚まし時計として登録する（Doze 中でも時刻どおりに鳴り、ステータスバーに時計の印が出る）
                val show = PendingIntent.getActivity(
                    context, REQUEST_SHOW, Intent(context, MainActivity::class.java),
                    PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE,
                )
                am.setAlarmClock(AlarmManager.AlarmClockInfo(entry.atMs, show), operation)
                true
            } else if (Build.VERSION.SDK_INT >= 31 && !am.canScheduleExactAlarms()) {
                // 正確なアラームの許可がない：だいたいの時刻で登録し、false を返して C に知らせる
                am.setAndAllowWhileIdle(AlarmManager.RTC_WAKEUP, entry.atMs, operation)
                false
            } else {
                am.setExactAndAllowWhileIdle(AlarmManager.RTC_WAKEUP, entry.atMs, operation)
                true
            }
        } catch (e: SecurityException) {
            Log.w(TAG, "exact alarm is not permitted (id=${entry.id})", e)
            false
        }
    }

    private fun fireIntent(context: Context, id: Int, kind: Int): Intent =
        Intent(context, ScheduleReceiver::class.java)
            .setAction(ACTION_FIRE)
            .putExtra(EXTRA_ID, id)
            .putExtra(EXTRA_KIND, kind)

    private fun alarmManager(context: Context): AlarmManager = context.getSystemService(AlarmManager::class.java)

    private fun prefs(context: Context): SharedPreferences =
        context.createDeviceProtectedStorageContext().getSharedPreferences(PREFS, Context.MODE_PRIVATE)

    private fun key(id: Int) = "e$id"

    private fun toJson(e: Entry): String = JSONObject()
        .put("id", e.id).put("at", e.atMs).put("kind", e.kind).put("flags", e.flags)
        .put("timeout", e.timeoutMs).put("title", e.title).put("body", e.body)
        .toString()

    private fun fromJson(s: String): Entry? = try {
        val o = JSONObject(s)
        Entry(
            o.getInt("id"), o.getLong("at"), o.getInt("kind"), o.optInt("flags", 0),
            o.optInt("timeout", 0), o.optString("title", ""), o.optString("body", ""),
        )
    } catch (e: Exception) {
        Log.w(TAG, "broken schedule entry", e)
        null
    }
}
