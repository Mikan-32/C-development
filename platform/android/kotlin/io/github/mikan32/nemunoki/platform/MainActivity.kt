package io.github.mikan32.nemunoki.platform

import android.content.Intent
import android.content.pm.ApplicationInfo
import android.os.Build
import android.os.Bundle
import android.view.KeyEvent
import android.view.WindowInsetsController
import android.view.WindowManager
import android.window.OnBackInvokedCallback
import android.window.OnBackInvokedDispatcher
import org.libsdl.app.SDLActivity

/**
 * アプリの画面（SDL3＋LVGL）。画面そのものは C が描く。
 * ここでは、起動理由を C に伝えることと、アラームのときにロック画面の上に表示することだけを行う。
 */
class MainActivity : SDLActivity() {
    private var backInvokedCallback: OnBackInvokedCallback? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        // ライブラリの読み込みは SDL（super.onCreate）に任せる
        NativeBridge.init(applicationContext, loadNative = false)
        super.onCreate(savedInstanceState)
        applyDarkSystemBars()
        registerBackHandler()
        NativeBridge.attachActivity(this)
        handleLaunch(intent)
    }

    private fun registerBackHandler() {
        if (Build.VERSION.SDK_INT >= 33) {
            val cb = OnBackInvokedCallback {
                SDLActivity.onNativeKeyDown(KeyEvent.KEYCODE_BACK)
                SDLActivity.onNativeKeyUp(KeyEvent.KEYCODE_BACK)
            }
            backInvokedCallback = cb
            onBackInvokedDispatcher.registerOnBackInvokedCallback(
                OnBackInvokedDispatcher.PRIORITY_DEFAULT,
                cb,
            )
        }
    }

    private fun applyDarkSystemBars() {
        if (Build.VERSION.SDK_INT >= 30) {
            window.insetsController?.setSystemBarsAppearance(
                0,
                WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS or
                    WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS,
            )
        }
    }

    override fun onNewIntent(intent: Intent) {
        super.onNewIntent(intent)
        setIntent(intent)
        handleLaunch(intent)
    }

    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        if (Build.VERSION.SDK_INT >= 33 && event.keyCode == KeyEvent.KEYCODE_BACK) {
            // Android 13+ では KEYCODE_BACK の完了時に OnBackInvokedCallback が呼ばれるため、
            // SDLSurface.onKey() との二重送信を防ぎ OnBackInvokedCallback へ一本化する。
            return false
        }
        return super.dispatchKeyEvent(event)
    }

    override fun onDestroy() {
        if (Build.VERSION.SDK_INT >= 33) {
            backInvokedCallback?.let { onBackInvokedDispatcher.unregisterOnBackInvokedCallback(it) }
            backInvokedCallback = null
        }
        NativeBridge.detachActivity(this)
        super.onDestroy()
    }

    override fun getLibraries(): Array<String> = NativeBridge.LIBRARIES

    override fun getArguments(): Array<String> {
        val isDebug = applicationInfo.flags and ApplicationInfo.FLAG_DEBUGGABLE != 0
        return if (isDebug && intent?.getBooleanExtra(EXTRA_TM02_REPORT_ONLY, false) == true) {
            arrayOf("--tm02-report-only")
        } else {
            emptyArray()
        }
    }

    private fun handleLaunch(intent: Intent?) {
        if (intent == null) return
        val reason = intent.getIntExtra(EXTRA_REASON, NativeBridge.LAUNCH_NORMAL)
        val id = intent.getIntExtra(EXTRA_ID, -1)
        setShowOverLockScreen(reason == NativeBridge.LAUNCH_ALARM)
        NativeBridge.onLaunch(reason, id)
        // 画面の回転などで同じ理由を 2 回伝えないように、処理済みの値を消す
        intent.removeExtra(EXTRA_REASON)
        intent.removeExtra(EXTRA_ID)
    }

    internal fun setShowOverLockScreen(on: Boolean) {
        if (Build.VERSION.SDK_INT >= 27) {
            setShowWhenLocked(on)
            setTurnScreenOn(on)
        } else {
            @Suppress("DEPRECATION")
            val flags = WindowManager.LayoutParams.FLAG_SHOW_WHEN_LOCKED or WindowManager.LayoutParams.FLAG_TURN_SCREEN_ON
            if (on) window.addFlags(flags) else window.clearFlags(flags)
        }
    }

    companion object {
        private const val EXTRA_TM02_REPORT_ONLY = "io.github.mikan32.nemunoki.extra.TM02_REPORT_ONLY"
        internal const val EXTRA_REASON = "io.github.mikan32.nemunoki.extra.REASON"
        internal const val EXTRA_ID = "io.github.mikan32.nemunoki.extra.ID"
    }
}
