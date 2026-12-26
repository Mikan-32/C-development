#include "data_consent.h"
#include "lvgl.h"
#include "nk_app_state.h"
#include "nk_db.h"
#include "nk_events.h"
#include "nk_theme.h"
#include "pc_debug.h"
#include "ui.h"
#include "ui_agreement.h"
#include "ui_alarm.h"
#include "ui_font.h"
#include "ui_permissions.h"
#include "ui_privacy_settings.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <string.h>

// mainの共通UIに合わせた画面サイズ。
#define WINDOW_WIDTH  390
#define WINDOW_HEIGHT 844

// キーボード入力を一時的に保持する件数。
#define KBD_QUEUE_SIZE 512

static lv_display_t *s_disp = NULL;
static lv_indev_t *s_mouse_indev = NULL;
static lv_indev_t *s_kbd_indev = NULL;
static lv_group_t *s_default_group = NULL;
static SDL_Window *s_window = NULL;
static SDL_Renderer *s_renderer = NULL;
static SDL_Texture *s_texture = NULL;
static void *s_font_data = NULL;
static size_t s_font_size = 0;
static bool s_running = true;
// CS-8側の初期化処理などで発生した終了コードを保持する。
static int s_exit_code;

// PCデバッグ機能が画面を保存するときに使う描画内容。
static uint32_t s_capture_fb[WINDOW_WIDTH * WINDOW_HEIGHT];

// キーボード入力の待ち行列と、現在の押下状態。
static uint32_t s_kbd_queue[KBD_QUEUE_SIZE];
static size_t s_kbd_head = 0;
static size_t s_kbd_tail = 0;
static uint32_t s_kbd_last_key = 0;
static bool s_kbd_pressed = false;
static void goto_permissions(void);
static void goto_main_ui(void);

static void kbd_push(uint32_t key) {
    size_t next = (s_kbd_head + 1) % KBD_QUEUE_SIZE;
    if (next == s_kbd_tail) {
        return;
    }
    s_kbd_queue[s_kbd_head] = key;
    s_kbd_head = next;
}

static void kbd_push_utf8(const char *text) {
    const unsigned char *p = (const unsigned char *)text;
    while (p != NULL && *p != '\0') {
        kbd_push((uint32_t)(*p));
        p++;
    }
}

static void kbd_read_cb(lv_indev_t *indev, lv_indev_data_t *data) {
    (void)indev;
    if (s_kbd_pressed) {
        data->key = s_kbd_last_key;
        data->state = LV_INDEV_STATE_RELEASED;
        s_kbd_pressed = false;
        if (s_kbd_head != s_kbd_tail) {
            data->continue_reading = true;
        }
        return;
    }

    if (s_kbd_head != s_kbd_tail) {
        uint32_t key = s_kbd_queue[s_kbd_tail];
        s_kbd_tail = (s_kbd_tail + 1) % KBD_QUEUE_SIZE;
        s_kbd_last_key = key;
        s_kbd_pressed = true;
        data->key = key;
        data->state = LV_INDEV_STATE_PRESSED;
        data->continue_reading = true;
        return;
    }

    data->key = s_kbd_last_key;
    data->state = LV_INDEV_STATE_RELEASED;
}

static void handle_sdl_key_down(const SDL_KeyboardEvent *kev) {
    if (nk_pc_debug_handle_key(kev, s_capture_fb, WINDOW_WIDTH, WINDOW_HEIGHT)) {
        return;
    }

    if (kev->key == SDLK_ESCAPE) {
        (void)nk_ui_back();
        return;
    }

    if ((kev->mod & SDL_KMOD_CTRL) != 0 && kev->key == SDLK_V) {
        char *clip = SDL_GetClipboardText();
        if (clip != NULL) {
            kbd_push_utf8(clip);
            SDL_free(clip);
        }
        return;
    }

    switch (kev->key) {
    case SDLK_BACKSPACE:
        kbd_push(LV_KEY_BACKSPACE);
        break;
    case SDLK_DELETE:
        kbd_push(LV_KEY_DEL);
        break;
    case SDLK_RETURN:
    case SDLK_KP_ENTER:
        kbd_push(LV_KEY_ENTER);
        break;
    case SDLK_LEFT:
        kbd_push(LV_KEY_LEFT);
        break;
    case SDLK_RIGHT:
        kbd_push(LV_KEY_RIGHT);
        break;
    case SDLK_HOME:
        kbd_push(LV_KEY_HOME);
        break;
    case SDLK_END:
        kbd_push(LV_KEY_END);
        break;
    default:
        break;
    }
}

// SDL3 経由でマイクアクセスを試行し、結果を ON-03 画面へ反映する
static void request_sdl3_permissions(void) {
    SDL_AudioSpec spec = {SDL_AUDIO_S16, 1, 16000};
    SDL_AudioDeviceID dev = SDL_OpenAudioDevice(SDL_AUDIO_DEVICE_DEFAULT_RECORDING, &spec);

    if (dev != 0) {
        SDL_CloseAudioDevice(dev);
        nk_ui_permissions_set_mic_status(NK_PERM_STATUS_GRANTED);
    } else {
        SDL_Log("Microphone permission/device denied: %s", SDL_GetError());
        nk_ui_permissions_set_mic_status(NK_PERM_STATUS_DENIED);
    }

    // PC版では通知権限は許可扱いとする
    nk_ui_permissions_set_notification_status(NK_PERM_STATUS_GRANTED);
}

/* 既存UIを初期化したあと、暗号化DBからアラーム設定を読み込む。 */
static void start_main_ui(void) {
    nk_ui_init();
    nk_result result = nk_ui_alarm_attach_database(nk_db_get_data());
    if (result != NK_OK) {
        SDL_Log("Could not load alarm settings: %d", (int)result);
        s_exit_code = 1;
        s_running = false;
    }
}

// 次のイベントループ周回で安全に権限画面を破棄してホーム画面（HM-01）を開く
static void switch_to_main_ui_async(void *unused) {
    (void)unused;
    lv_obj_t *main_scr = lv_obj_create(NULL);
    lv_screen_load(main_scr);
    nk_ui_permissions_destroy();
    start_main_ui();
}

static void goto_main_ui(void) {
    (void)lv_async_call(switch_to_main_ui_async, NULL);
}

static void switch_to_permissions_async(void *unused) {
    (void)unused;
    nk_ui_agreement_destroy();
    nk_ui_permissions_create(goto_main_ui, request_sdl3_permissions);
}

static void goto_permissions(void) {
    (void)lv_async_call(switch_to_permissions_async, NULL);
}

static void flush_cb(lv_display_t *d, const lv_area_t *area, uint8_t *px_map) {
    int32_t w = lv_area_get_width(area);
    int32_t h = lv_area_get_height(area);
    const uint32_t *src = (const uint32_t *)px_map;
    for (int32_t row = 0; row < h; row++) {
        int32_t dy = area->y1 + row;
        if (dy >= 0 && dy < WINDOW_HEIGHT && area->x1 >= 0 && area->x1 + w <= WINDOW_WIDTH) {
            memcpy(&s_capture_fb[dy * WINDOW_WIDTH + area->x1], &src[row * w],
                   (size_t)w * sizeof(uint32_t));
        }
    }
    if (s_texture != NULL) {
        SDL_Rect rect = {area->x1, area->y1, w, h};
        SDL_UpdateTexture(s_texture, &rect, px_map, w * 4);
    }
    lv_display_flush_ready(d);
}

static void mouse_read_cb(lv_indev_t *indev, lv_indev_data_t *data) {
    (void)indev;
    float mouse_x = 0.0f;
    float mouse_y = 0.0f;
    SDL_MouseButtonFlags buttons = SDL_GetMouseState(&mouse_x, &mouse_y);
    data->point.x = (int32_t)mouse_x;
    data->point.y = (int32_t)mouse_y;
    data->state = (buttons & SDL_BUTTON_LMASK) ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
}

int main(int argc, char *argv[]) {
    nk_pc_debug_options dbg_opts;
    nk_pc_debug_parse_args(argc, argv, &dbg_opts);
    bool headless_capture = (dbg_opts.capture_dir != NULL && dbg_opts.capture_dir[0] != '\0');

    Uint32 sdl_flags =
        headless_capture ? SDL_INIT_EVENTS : (SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_EVENTS);
    if (!SDL_Init(sdl_flags)) {
        SDL_Log("SDL_Init failed: %s", SDL_GetError());
        return 1;
    }

    (void)nk_events_init();

    const char *dev_key = "nemunoki_dev_key";

    // 画面キャプチャ専用の起動では、保存済みDBを開かない。
    if (!headless_capture) {
        if (nk_db_open("nemunoki_pc_encrypted.db", dev_key, (int)strlen(dev_key)) != SQLITE_OK) {
            SDL_Log("Cannot open the encrypted PC development database");
            SDL_Quit();
            return 1;
        }

        nk_data_consent_init();
    }

    // 通常起動ではウィンドウを1つ作る。キャプチャ専用の起動では作らない。
    if (!headless_capture) {
        s_window = SDL_CreateWindow("nemunoki", WINDOW_WIDTH, WINDOW_HEIGHT, 0);

        if (s_window == NULL) {
            SDL_Log("SDL_CreateWindow failed: %s", SDL_GetError());
            nk_db_close();
            SDL_Quit();
            return 1;
        }

        s_renderer = SDL_CreateRenderer(s_window, NULL);

        if (s_renderer == NULL) {
            SDL_Log("SDL_CreateRenderer failed: %s", SDL_GetError());
            SDL_DestroyWindow(s_window);
            nk_db_close();
            SDL_Quit();
            return 1;
        }

        s_texture = SDL_CreateTexture(s_renderer, SDL_PIXELFORMAT_ARGB8888,
                                      SDL_TEXTUREACCESS_STREAMING, WINDOW_WIDTH, WINDOW_HEIGHT);

        if (s_texture == NULL) {
            SDL_Log("SDL_CreateTexture failed: %s", SDL_GetError());
            SDL_DestroyRenderer(s_renderer);
            SDL_DestroyWindow(s_window);
            nk_db_close();
            SDL_Quit();
            return 1;
        }
    }

    lv_init();

    static uint32_t buf[WINDOW_WIDTH * 40];
    s_disp = lv_display_create(WINDOW_WIDTH, WINDOW_HEIGHT);
    lv_display_set_color_format(s_disp, LV_COLOR_FORMAT_ARGB8888);
    lv_display_set_buffers(s_disp, buf, NULL, sizeof(buf), LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(s_disp, flush_cb);

    // オンボーディング用フォント（ui_font）とメイン画面用テーマフォント（nk_theme）の両方を初期化
    if (!nk_ui_font_init(s_disp, "assets/fonts/NotoSansJP-Regular.ttf", 16)) {
        SDL_Log("Warning: Failed to load ui_font NotoSansJP.");
    }
    s_font_data = SDL_LoadFile("assets/fonts/NotoSansJP-Regular.ttf", &s_font_size);
    if (s_font_data == NULL) {
        SDL_Log("Warning: Failed to load NotoSansJP font for theme.");
    }
    nk_theme_init(s_font_data, s_font_size, NULL, 0);

    if (headless_capture) {
        nk_ui_init();
        if (dbg_opts.fast_forward_min != 0) {
            nk_app_state_fast_forward_ms(dbg_opts.fast_forward_min * INT64_C(60000));
        }
        int cap_rc = nk_pc_capture_all_ux7(dbg_opts.capture_dir, s_disp, s_capture_fb, WINDOW_WIDTH,
                                           WINDOW_HEIGHT);
        nk_ui_deinit();
        nk_app_state_deinit();
        nk_theme_deinit();
        lv_display_delete(s_disp);
        nk_ui_font_deinit();
        if (s_font_data != NULL) {
            SDL_free(s_font_data);
        }
        SDL_Quit();
        return cap_rc;
    }

    s_default_group = lv_group_create();
    lv_group_set_default(s_default_group);

    s_mouse_indev = lv_indev_create();
    lv_indev_set_type(s_mouse_indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(s_mouse_indev, mouse_read_cb);

    s_kbd_indev = lv_indev_create();
    lv_indev_set_type(s_kbd_indev, LV_INDEV_TYPE_KEYPAD);
    lv_indev_set_read_cb(s_kbd_indev, kbd_read_cb);
    lv_indev_set_group(s_kbd_indev, s_default_group);

    (void)SDL_StartTextInput(s_window);

    bool direct_debug = (dbg_opts.initial_state != NK_UX7_NONE || dbg_opts.open_debug_screen);

    // 初回同意・再同意が必要ならオンボーディング、同意済み・デバッグ起動なら直接メイン UI を開く
    if (!direct_debug && nk_data_consent_needs_reagreement(NK_DATA_CONSENT_CURRENT_VERSION)) {
        bool is_reagree = nk_data_consent_is_agreed();
        nk_ui_agreement_create(goto_permissions, is_reagree);
    } else {
        // CS-8側で使用していた開始処理を残す。
        start_main_ui();

        // mainで追加された中断計測の確認と、電池状態の取得を行う。
        (void)nk_app_state_check_interrupted_db(nk_db_get_data());
        nk_app_state_refresh_battery();

        // PCデバッグ用の時刻早送りを反映する。
        if (dbg_opts.fast_forward_min != 0) {
            nk_app_state_fast_forward_ms(dbg_opts.fast_forward_min * INT64_C(60000));
        }

        // 指定されたデバッグ画面、または確認対象の状態を開く。
        if (dbg_opts.open_debug_screen) {
            nk_ui_open(NK_UI_DEBUG);
        } else if (dbg_opts.initial_state != NK_UX7_NONE) {
            nk_app_state_set_debug_state(dbg_opts.initial_state);

            const nk_ux7_state_meta *meta = nk_ux7_state_info(dbg_opts.initial_state);

            if (meta != NULL) {
                nk_ui_open(meta->default_screen);
            }
        }
    }

    uint64_t last_tick = SDL_GetTicks();

    while (s_running) {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (nk_ui_handle_sdl_event(&event)) {
                continue;
            }
            if (event.type == SDL_EVENT_QUIT) {
                s_running = false;
            } else if (event.type == SDL_EVENT_MOUSE_WHEEL) {
                nk_ui_scroll_by((int32_t)(event.wheel.y * 40.0f));
            } else if (event.type == SDL_EVENT_TEXT_INPUT) {
                kbd_push_utf8(event.text.text);
            } else if (event.type == SDL_EVENT_KEY_DOWN) {
                handle_sdl_key_down(&event.key);
            }
        }

        uint64_t current_tick = SDL_GetTicks();
        lv_tick_inc((uint32_t)(current_tick - last_tick));
        last_tick = current_tick;

        lv_timer_handler();

        SDL_RenderClear(s_renderer);
        SDL_RenderTexture(s_renderer, s_texture, NULL, NULL);
        SDL_RenderPresent(s_renderer);

        SDL_Delay(5);
    }

    (void)SDL_StopTextInput(s_window);
    nk_ui_agreement_destroy();
    nk_ui_permissions_destroy();
    nk_ui_privacy_destroy();
    nk_ui_deinit();
    nk_app_state_deinit();
    nk_theme_deinit();
    lv_display_delete(s_disp);
    nk_ui_font_deinit();
    if (s_font_data != NULL) {
        SDL_free(s_font_data);
    }
    nk_db_close();

    SDL_DestroyTexture(s_texture);
    SDL_DestroyRenderer(s_renderer);
    SDL_DestroyWindow(s_window);
    SDL_Quit();

    return s_exit_code;
}
