# ねむのき：C 部分のビルド設定（PC 版と Android 版で共通）
# 使い方は README.md の「はじめかた」と、CMakePresets.json を参照
cmake_minimum_required(VERSION 3.25)
project(nemunoki VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(NK_BUILD_PC_UI "Build the SDL/LVGL PC applications" ON)
option(NK_BUILD_TESTS "単体テスト（Unity）をビルドする" ON)
option(NK_ENABLE_SANITIZERS "AddressSanitizer と UndefinedBehaviorSanitizer を有効にする（Linux の clang 用）" OFF)
option(NK_WARNINGS_AS_ERRORS "警告をエラーとして扱う（CI では ON）" OFF)

# ------------------------------------------------------------------
# 全コンポーネント共通のコンパイル設定
# 各コンポーネントのターゲットは、これを target_link_libraries でリンクする
# ------------------------------------------------------------------
add_library(nk_options INTERFACE)

if(CMAKE_C_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    # clang-cl（Windows）
    # /utf-8：画面の日本語（UTF-8 のソース）を文字化けさせないため。clang-cl では既定と同じ
    target_compile_options(nk_options INTERFACE /W4 /utf-8)
    # fopen などの標準 C の関数に「fopen_s を使え」と出る警告を止める（fopen_s は Linux・Android にない）
    target_compile_definitions(nk_options INTERFACE _CRT_SECURE_NO_WARNINGS)
    if(NK_WARNINGS_AS_ERRORS)
        target_compile_options(nk_options INTERFACE /WX)
    endif()
else()
    # clang（Linux・Android）
    target_compile_options(nk_options INTERFACE
        -Wall -Wextra -Wpedantic -Wshadow -Wstrict-prototypes -Wmissing-prototypes)
    if(NK_WARNINGS_AS_ERRORS)
        target_compile_options(nk_options INTERFACE -Werror)
    endif()
endif()

if(NK_ENABLE_SANITIZERS)
    target_compile_options(nk_options INTERFACE
        -fsanitize=address,undefined -fno-sanitize-recover=undefined -fno-omit-frame-pointer)
    target_link_options(nk_options INTERFACE -fsanitize=address,undefined)
endif()

if(ANDROID)
    # Google Play の 16KB ページサイズ要件への対応。
    # NDK r28 以降は既定でこの設定になるが、古い NDK で誤ってビルドしたときの保険として明示する
    target_link_options(nk_options INTERFACE "LINKER:-z,max-page-size=16384")
endif()

# ------------------------------------------------------------------
# 外部ライブラリ（third_party に submodule を追加したら有効にする）
# 注意点は third_party/README.md を参照
# ------------------------------------------------------------------
if(ANDROID)
    set(NK_ANDROID_OPENSSL_DIR
        "${CMAKE_CURRENT_SOURCE_DIR}/third_party/prebuilt/openssl/3.5.9/android-${ANDROID_ABI}/release")
    set(OPENSSL_ROOT_DIR "${NK_ANDROID_OPENSSL_DIR}" CACHE PATH "" FORCE)
    set(OPENSSL_INCLUDE_DIR "${NK_ANDROID_OPENSSL_DIR}/include" CACHE PATH "" FORCE)
    set(OPENSSL_CRYPTO_LIBRARY "${NK_ANDROID_OPENSSL_DIR}/lib/libcrypto.a" CACHE FILEPATH "" FORCE)
    set(OPENSSL_SSL_LIBRARY "${NK_ANDROID_OPENSSL_DIR}/lib/libssl.a" CACHE FILEPATH "" FORCE)
    list(APPEND CMAKE_FIND_ROOT_PATH "${NK_ANDROID_OPENSSL_DIR}")
endif()

find_package(OpenSSL QUIET)
find_package(CURL QUIET)
if(NOT CURL_FOUND AND EXISTS "${PROJECT_SOURCE_DIR}/third_party/curl/CMakeLists.txt")
    set(BUILD_CURL_EXE OFF CACHE BOOL "" FORCE)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
    set(ENABLE_CURL_MANUAL OFF CACHE BOOL "" FORCE)
    set(BUILD_LIBCURL_DOCS OFF CACHE BOOL "" FORCE)
    set(BUILD_MISC_DOCS OFF CACHE BOOL "" FORCE)
    set(CURL_DISABLE_INSTALL ON CACHE BOOL "" FORCE)
    set(HTTP_ONLY ON CACHE BOOL "" FORCE)
    set(CURL_USE_LIBPSL OFF CACHE BOOL "" FORCE)
    set(CURL_USE_LIBSSH2 OFF CACHE BOOL "" FORCE)
    set(USE_LIBIDN2 OFF CACHE BOOL "" FORCE)
    set(USE_NGHTTP2 OFF CACHE BOOL "" FORCE)
    set(CURL_BROTLI OFF CACHE BOOL "" FORCE)
    set(CURL_ZSTD OFF CACHE BOOL "" FORCE)
    set(CURL_ZLIB OFF CACHE BOOL "" FORCE)
    if(WIN32 AND NOT OpenSSL_FOUND)
        set(CURL_USE_SCHANNEL ON CACHE BOOL "" FORCE)
    elseif(OpenSSL_FOUND)
        set(CURL_USE_OPENSSL ON CACHE BOOL "" FORCE)
    endif()
    add_subdirectory(third_party/curl EXCLUDE_FROM_ALL SYSTEM)
endif()

# 画面（SDL3＋LVGL）は、まず PC 版で動かす。
# Android 版への組み込みは、android/ の Gradle プロジェクトを作るときに行う（SDL3 は共有ライブラリにする）
if(NOT ANDROID AND NK_BUILD_PC_UI)
    # SDL3：静的ライブラリにしてアプリに入れる（PC 版で DLL を置かずに起動できるように）
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_TESTS OFF CACHE BOOL "" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT DEFINED SDL_UNIX_CONSOLE_BUILD)
        # X11 も Wayland も入っていない環境（CI）では、ウィンドウなしの SDL にする。
        # 単体テストは SDL を使わないので、ウィンドウなしでも動く
        find_package(X11 QUIET)
        find_package(PkgConfig QUIET)
        if(PkgConfig_FOUND)
            pkg_check_modules(NK_WAYLAND QUIET wayland-client)
        endif()
        if(NOT X11_FOUND AND NOT NK_WAYLAND_FOUND)
            message(STATUS "X11 と Wayland が見つからないため、SDL をウィンドウなしでビルドします")
            set(SDL_UNIX_CONSOLE_BUILD ON)
endif()
    endif()
    add_subdirectory(third_party/SDL EXCLUDE_FROM_ALL SYSTEM)
endif()

if(ANDROID OR NK_BUILD_PC_UI)
    # LVGL：third_party/lvgl/src の C ファイルを直接ビルドする。
    # 同梱の CMake は C++・アセンブラ・ThorVG も有効にするため使わない。設定は src/ui/lv_conf.h
    file(GLOB_RECURSE NK_LVGL_SOURCES CONFIGURE_DEPENDS
         "${PROJECT_SOURCE_DIR}/third_party/lvgl/src/*.c")
    add_library(lvgl STATIC ${NK_LVGL_SOURCES})
    target_include_directories(lvgl SYSTEM PUBLIC "${PROJECT_SOURCE_DIR}/third_party/lvgl")
    target_include_directories(lvgl PRIVATE "${PROJECT_SOURCE_DIR}/src/ui")
    target_compile_definitions(lvgl PUBLIC LV_CONF_INCLUDE_SIMPLE LV_LVGL_H_INCLUDE_SIMPLE
                                           LV_KCONFIG_IGNORE)
    # LVGL は C11 にない関数（strnlen など）を使う。-std=c11 のままだと Linux（glibc）で
    # 宣言されず、clang 16 以降はエラーになるため、LVGL だけ GNU 拡張つき（gnu11）でビルドする
    set_target_properties(lvgl PROPERTIES C_EXTENSIONS ON)
    if(CMAKE_C_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
        target_compile_options(lvgl PRIVATE /W0 /utf-8)
    else()
        target_compile_options(lvgl PRIVATE -w)
    endif()
    if(CMAKE_C_COMPILER_ID STREQUAL "MSVC")
        # MSVC の cl では、LVGL の可変長引数のマクロに標準どおりのプリプロセッサが要る
        target_compile_options(lvgl PUBLIC /Zc:preprocessor)
    endif()
    if(UNIX)
        target_link_libraries(lvgl PUBLIC m)
    endif()
endif()

# ------------------------------------------------------------------
# コンポーネント（実装を始めたら追加する）
# 各コンポーネントは静的ライブラリ nk_<名前> として定義し、nk_options をリンクする
# ------------------------------------------------------------------
add_subdirectory(src/common)
# data：データベース（SQLite）と同意・睡眠記録。画面を使わないので Android 版でもビルドする
add_subdirectory(src/data)
add_subdirectory(src/curtain_api)
add_subdirectory(src/curtain)
add_subdirectory(src/automode)
add_subdirectory(src/analysis)
add_subdirectory(src/app/analysis)
add_subdirectory(src/feedback)
add_subdirectory(src/sensing)
add_subdirectory(src/session)
add_subdirectory(src/alarm)
add_subdirectory(src/sound)
if(ANDROID OR NK_BUILD_PC_UI)
    add_subdirectory(src/ui)
endif()
if(NOT ANDROID AND NK_BUILD_PC_UI)
    add_subdirectory(src/app)
    # 初回起動の同意と権限の画面（UX-1・Issue #28）を、単独で動かして確かめる PC 版
endif()
if(NOT ANDROID)
    add_subdirectory(platform/pc)
endif()

# Androidアプリの起動用ライブラリ
if(ANDROID)
    set(SDL_SHARED ON CACHE BOOL "" FORCE)
    set(SDL_STATIC OFF CACHE BOOL "" FORCE)
    set(SDL_TESTS OFF CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)

    add_subdirectory(third_party/SDL EXCLUDE_FROM_ALL)

    # Android Studioの同期時に、生成前のPCHを参照しないようにする
    set_property(TARGET SDL3-shared PROPERTY
        DISABLE_PRECOMPILE_HEADERS ON
    )

    add_library(main SHARED
        platform/android/c/android_main.c
        platform/android/c/android_lvgl.c
        platform/android/c/android_alarm_schedule.c
        platform/android/c/android_alarm_events.c
        platform/android/c/android_alarm_runtime.c
        platform/android/c/android_bridge.c
        platform/android/c/android_night_service.c
        platform/android/c/android_consent.c
        platform/android/c/android_night.c
        platform/android/c/android_accel.c
        platform/android/c/android_recording.c
        platform/android/c/android_saved_report.c
        platform/android/c/android_analysis.c
        platform/android/c/android_analysis_flow.c
    )

    target_link_libraries(main PRIVATE
        SDL3::SDL3
        nk_data
        nk_ui
        nk_curtain
        nk_curtain_api
        nk_automode
        nk_session
        nk_sensing
        nk_alarm
        nk_options
        nk_app_analysis
        android
        log
    )
endif()

# Androidを含め、SDL3のターゲットが作られた後に再生部品を追加する。
if(TARGET SDL3::SDL3)
    add_subdirectory(src/sound/player)
endif()

# ------------------------------------------------------------------
# テスト（PC 版のみ）
# ------------------------------------------------------------------
if(NK_BUILD_TESTS AND NOT ANDROID)
    enable_testing()
    add_subdirectory(tests)
endif()
