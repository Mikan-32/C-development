# third_party/ — 外部ライブラリ

外部ライブラリは git submodule として置き、版を固定します。
タグが公開されているライブラリは決めたタグを使います。
stb はタグが公開されていないため、下記のコミット ID に固定します。

| ライブラリ | フォルダ | 版（タグ・コミット） | ライセンス | 用途 |
|---|---|---|---|---|
| SDL3 | `SDL/` | `release-3.4.18` | zlib | 画面、タッチ、音の再生、Android の入口 |
| LVGL | `lvgl/` | `v9.6.0` | MIT | GUI 部品 |
| SQLCipher | `sqlcipher/` | `v4.19.0` | BSD 系 | 暗号化したデータベース |
| curl | `curl/` | `curl-8_23_0` | curl（MIT 系） | HTTPS 通信 |
| cJSON | `cJSON/` | `v1.7.19` | MIT | JSON の読み書き |
| Unity | `Unity/` | `v2.7.0` | MIT | C の単体テスト | stb_vorbis | `stb/` | ソース版 1.25（コミット固定、下記参照） | MIT（選択） | Ogg Vorbis の読み込み |
| OpenSSL | `prebuilt/openssl/`（生成物） | 3.5.9（Windows/Android） | Apache-2.0 | 暗号と TLS。Linuxは配布元のOpenSSL 3.xを使用 |
| Noto Sans JP | 未定（アセットとして同梱） | — | SIL OFL 1.1 | 日本語フォント |

## 追加のしかた（リポジトリ管理者が最初に 1 回だけ）

```powershell
.\scripts\add-submodules.ps1
git status
git commit -m "build(third_party): 外部ライブラリを submodule として追加"
```

ほかのメンバーは、取得後に次を実行するだけです。

```powershell
git submodule update --init --recursive --depth 1
```

`--depth 1` を付けないと、ライブラリの全履歴を取りに行くため、とても時間がかかります（lvgl だけで 15 分以上）。

`git submodule update --remote` は使わないでください。ライブラリが決めたタグから最新版に変わり、それをコミットすると版がずれます。コミットする前に、`git status` で `third_party/` が変更に入っていないか確認してください。

## stb_vorbis の固定版

- 配布元：<https://github.com/nothings/stb>
- 固定コミット：`033efa1bcb750136ac98e997d53833b758e0089b`
- 使用するファイル：`stb/stb_vorbis.c`（先頭の版表示は 1.25）
- ライセンス：配布元が提示する MIT と Public Domain のうち、MIT を選択する。
- 配布元の `LICENSE` と、ソース末尾の著作権・許諾表示を保持する。
- アプリへ組み込む際には、配布物のライセンス表示にも MIT の全文を含める。
- 導入方針：ADR-0010 に従い、ライブラリ追加を別 PR で合意してから再生処理へ組み込む。

## 組み込むときの注意

- **cJSON**：`CMakeLists.txt` の `cmake_minimum_required` が古い（3.0）ため、`add_subdirectory` は使わず、`cJSON.c` を直接ビルドに加えます。
- **SQLCipher**：リポジトリのソースからは、そのままでは使えません。`sqlite3.c`（amalgamation）を生成する必要があり、生成には Tcl が要ります。「CI や WSL2 で生成して置いておく」などの方法を Issue で決めてください。
- **OpenSSL**：Android と Windows 向けのビルドには Perl などが必要で、手間がかかります。「CI でビルドしてキャッシュを共有する」などの方法を Issue で決めてください。決まるまでは submodule に入れていません。
- **curl**：使うのは HTTPS だけなので、CMake のオプションで使わないプロトコルを外して小さくします（`HTTP_ONLY` など）。
- **LVGL**：設定ファイルは `src/ui/lv_conf.h` です。同梱の CMake は C++・アセンブラ・ThorVG も有効にするため使わず、`src/` の C ファイルを直接ビルドします（ルートの `CMakeLists.txt`）。v9.6 では `LV_COLOR_DEPTH` などが非推奨になったため、`LV_COLOR_FORMAT_DEFAULT` を使います。C11 にない関数（`strnlen` など）を使うため、LVGL だけ GNU 拡張つき（gnu11）でビルドします。LVGL 同梱の SDL ドライバーは SDL2 用なので、SDL3 との接続は `src/app/main.c` に自前で書いています。
- **SDL3**：`add_subdirectory` で静的ライブラリとして組み込みます（PC 版で DLL を置かずに起動できるように）。X11 も Wayland も入っていない Linux（CI）では、自動でウィンドウなしの構成（`SDL_UNIX_CONSOLE_BUILD`）にします。Android 版への組み込みは、`android/` の Gradle プロジェクトを作るときに行います。

## 版を上げるとき

1. PR を作り、対象のフォルダで新しいタグに切り替えます。
   ```powershell
   git -C third_party/lvgl fetch --depth 1 origin tag v9.x.x
   git -C third_party/lvgl checkout v9.x.x
   git add third_party/lvgl
   ```
2. この表と `docs/tech-stack.md` の版を更新します。

## ライセンス表示

ここにあるライブラリのライセンスに従い、アプリの中にオープンソースのライセンス表示（設定画面など）が必要です。リリース前に用意します。
