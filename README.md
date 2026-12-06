# libfileclipboard

macOS のビルドには `libcocoa::libcocoa` が必要です。単体で構成するときは、インストール済みの libcocoa を `CMAKE_PREFIX_PATH` から指定します。サブプロジェクトとしては、先に用意した同名の CMake ターゲットを使います。

ファイルマネージャーでコピーしたファイルとフォルダの一覧を、OSのクリップボードから取得するCライブラリです。macOS、Windows、Linux（Wayland・X11）に対応します。OSが渡した項目の順序と重複を保ち、UTF-8のネイティブ絶対パスを返します。パスの存在確認、拡張子による選別、上書き、プロジェクトへの取り込みは利用アプリが行います。

## ビルドとインストール

CMake 3.24以上とC17対応コンパイラが必要です。ヘッダーはC99とC++から利用できます。

| OS | ビルドに必要なもの |
| --- | --- |
| macOS | XcodeまたはCommand Line Tools、macOS SDK |
| Windows | C17対応のVisual Studio 2022とWindows SDK、またはLLVM-MinGW |
| Linux | `pkg-config`、`xcb`、`xcb-xfixes`、`wayland-client` の開発パッケージ（Ubuntuでは `libxcb1-dev libxcb-xfixes0-dev libwayland-dev`） |

Visual Studioなどのマルチ構成ジェネレーターでは、ビルドとインストールに `--config Release`、CTestに `-C Release` を指定します。

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
cmake --install build --prefix "$PWD/build/install"
```

既定では静的ライブラリをビルドします。共有ライブラリは `-DBUILD_SHARED_LIBS=ON` で選べます。サンプルを省くには `-DFILECLIPBOARD_BUILD_EXAMPLE=OFF`、試験を省くには `-DBUILD_TESTING=OFF` を指定します。

利用側のCMakeではパッケージ名 `fileclipboard` とターゲット名 `fileclipboard::fileclipboard` を使います。

```cmake
find_package(fileclipboard CONFIG REQUIRED)
target_link_libraries(my_app PRIVATE fileclipboard::fileclipboard)
```

利用側の構成時には、必要に応じて `-DCMAKE_PREFIX_PATH=/path/to/install` を指定します。インストール先だけを参照するC99とC++のサンプルを、ライブラリとは別のビルドディレクトリから実行できます。

```sh
cmake -S tests/consumer -B build/consumer -DCMAKE_PREFIX_PATH="$PWD/build/install"
cmake --build build/consumer --parallel
ctest --test-dir build/consumer --output-on-failure
```

## 公開C API

公開ヘッダーは [`<fileclipboard/fileclipboard.h>`](include/fileclipboard/fileclipboard.h) です。

| 操作 | 関数 |
| --- | --- |
| コンテキストの生成と破棄 | `fileclipboard_create`、`fileclipboard_destroy` |
| ファイル一覧の有無を照会 | `fileclipboard_probe` |
| クリップボード全体の変更を照会 | `fileclipboard_get_change_token` |
| 読み取りの開始、回収、取消し | `fileclipboard_read_start`、`fileclipboard_read_take`、`fileclipboard_read_cancel` |
| 結果の参照と解放 | `fileclipboard_result_count`、`fileclipboard_result_path`、`fileclipboard_result_free` |

`fileclipboard_probe` はパスのデータを要求せず、形式情報だけで `FILECLIPBOARD_PRESENCE_YES`（あり）、`FILECLIPBOARD_PRESENCE_NO`（なし）、`FILECLIPBOARD_PRESENCE_UNKNOWN`（不明）を返します。「あり」は形式が提示されたことを示します。利用アプリは「なし」のときに貼り付けメニューを無効にでき、「不明」のときは貼り付け操作から実際の読み取りを試せます。

変更トークンは同じコンテキストで得た値同士を `==` で比較します。ファイル一覧がテキスト等に置き換わった場合にも値が変わります。値の大小や別のコンテキストの値には意味を持たせないでください。

1. 貼り付け操作を受けたら `fileclipboard_read_start` を呼びます。`FILECLIPBOARD_OK` は要求を受け付けたことを示します。
2. `fileclipboard_read_take` で状態と結果を回収します。`FILECLIPBOARD_PENDING` の間は要求が有効です。ホストのイベントループで進行を待ってから再度回収します。macOSでは最初の回収で結果が確定します。
3. `FILECLIPBOARD_OK` で回収した結果は呼び出し側が所有し、コンテキスト破棄後も有効です。各パスは結果が所有するNUL終端文字列です。結果を使い終わったら `fileclipboard_result_free` でまとめて解放します。パスを結果の寿命より長く保持する場合は利用側でコピーしてください。

各コンテキストに保持できる要求は1件です。完了・取消し済みの要求も、回収するまではスロットを占有します。取消し後の回収は `FILECLIPBOARD_CANCELLED` を返します。破棄は要求と未回収の結果を解放します。取消し・期限切れ後の遅延応答は要求IDで破棄し、バックエンドは破棄時に応答の配送経路を解放します。回収が成功しなかった場合、結果ポインターはNULLになり、部分一覧は返りません。

| 状態 | 意味 |
| --- | --- |
| `FILECLIPBOARD_OK` | 操作成功。回収時は1件以上のパス |
| `FILECLIPBOARD_PENDING` | 読み取り中 |
| `FILECLIPBOARD_NO_FILES` | 対象のファイル・フォルダが0件 |
| `FILECLIPBOARD_BUSY` | 未回収の要求あり |
| `FILECLIPBOARD_CHANGED` | 読み取り開始から回収までにクリップボードの変更を検出 |
| `FILECLIPBOARD_CANCELLED` | 読み取りの取消し |
| `FILECLIPBOARD_TIMED_OUT` | 読み取り期限切れ |
| `FILECLIPBOARD_INVALID_DATA` | 不正なファイルURLやパス |
| `FILECLIPBOARD_LIMIT_EXCEEDED` | 項目数または受信・出力サイズの上限超過 |
| `FILECLIPBOARD_OS_ERROR` | OSからの読み取り、ファイル参照からのパス取得、または時刻取得に失敗 |
| `FILECLIPBOARD_OUT_OF_MEMORY` | ライブラリ内のメモリ確保に失敗 |
| `FILECLIPBOARD_INVALID_ARGUMENT` | 引数または呼び出しスレッドが不正 |
| `FILECLIPBOARD_NO_REQUEST` | 回収または取消しの対象となる要求がない |

## 利用条件と上限

- コンテキストの操作は作成したスレッドで直列に行い、API実行中の再入は避けてください。取得済みの結果はコンテキストから独立しています。結果の参照・解放の同期は利用アプリが行います。
- 1回の読み取りにつき、ファイル・フォルダは最大4,096項目、受信データは合計8 MiB、UTF-8パスは終端NULを含めて合計4 MiBです。受信データはmacOSではシリアライズされたファイルURL、Windowsでは `CF_HDROP` ブロック、Linuxでは転送されたパス一覧です。同期OS APIから最初に返るバッファはOS側で確保されることがあります。
- 読み取り期限は単調時計で開始から5秒です。同期OS APIの待機中は中断できず、復帰後に期限を確認します。`PENDING` を返す環境では、待ち時間を管理できるようホスト側のタイマーでも `fileclipboard_read_take` を呼んでください。
- パスに含まれる埋め込みNULや不正なUnicodeは一覧全体のエラーになります。ライブラリはパスのUnicode正規化やシンボリックリンク解決、ファイルの存在確認や読み書きを行いません。

### macOS

コンテキストの操作はメインスレッドで行います。GUIアプリは通常のAppKitイベントループを動かし、貼り付け操作で `read_start` と `read_take` を呼びます。ライブラリ専用のイベント処理は不要です。実データへのアクセスはOSのペーストボード設定や貼り付け操作の扱いに従います。[Appleのペーストボードプライバシーの説明](https://developer.apple.com/documentation/updates/appkit?language=objc)

`NSPasteboard.generalPasteboard` の `public.file-url` を項目順に読み、`changeCount` を取得前後および結果の引き渡し前に確認します。Finderのファイル参照URLからは、Foundationで現在のパスを取得します。[Appleのファイル参照URLの説明](https://developer.apple.com/documentation/corefoundation/cfurlcreatefilepathurl(_:_:_:))

### Windows

`fileclipboard_create` はメッセージ専用ウィンドウを作ります。同じスレッドで通常のWin32メッセージループを動かしてください。`WM_CLIPBOARDUPDATE` の処理と読み取り時の確認は、どちらも `GetClipboardSequenceNumber` を参照します。取得前、取得後、引き渡し前に変更を照合します。別プロセスがクリップボードを開いている間は `PENDING` になることがあります。この場合はメッセージループに戻り、タイマー等で回収を再試行します。[Microsoftのクリップボード通知の説明](https://learn.microsoft.com/en-us/windows/win32/dataxchg/using-the-clipboard)

`CF_HDROP` の項目を `DragQueryFileW` で読み、UTF-16からUTF-8へ変換します。ドライブ付き絶対パスとUNCパスを、受信した表記のまま返します。遅延レンダリングによってシーケンス番号が変わった場合も `CHANGED` として扱います。

### Linux Wayland

[`<fileclipboard/wayland.h>`](include/fileclipboard/wayland.h) の `fileclipboard_wayland_create` に、ホストが使う `wl_display` を渡します。対象seatのクリップボード選択を受け取るホストの `wl_data_device` を使います。Waylandセッションではこの初期化が必要です。[Waylandの選択とデータ転送の説明](https://wayland.freedesktop.org/docs/book/Protocol.html)

1. `wl_data_offer.offer` で各offerが広告するMIMEを記録します。`text/uri-list` には `FILECLIPBOARD_WAYLAND_URI_LIST`、`x-special/gnome-copied-files` には `FILECLIPBOARD_WAYLAND_GNOME_FILES` を設定します。
2. `wl_data_device.selection` の受信ごとに `fileclipboard_wayland_set_selection` へofferとビットの論理和を渡します。空の選択は `NULL, 0`、テキスト等の選択はそのofferと `0` を渡します。クリップボード選択を観測できなくなったら `fileclipboard_wayland_selection_lost` を呼びます。
3. `fileclipboard_read_start` が転送を要求したら、ホストのイベントループでWaylandの要求をフラッシュし、displayの受信イベントをディスパッチします。`fileclipboard_wayland_get_fd` で受信用FDを監視し、読み取り可能・HUP・タイマーで `fileclipboard_read_take` を呼びます。同時にdisplayと転送FDが準備できた場合は、選択イベントを先に処理します。FDはライブラリが読み取り、閉じます。
4. offerの所有権はホストにあります。古いofferは選択の切り替え・喪失をライブラリに通知したあとで解放できます。`wl_display` を切断する前にコンテキストを破棄します。

変更トークンはホストが観測した選択を表します。最初の選択通知を受ける前と観測を失った後は、形式の有無は不明です。

### Linux X11

X11セッションでは `fileclipboard_create` が `DISPLAY` に独自のXCB接続を開きます。明示的に選ぶときは [`<fileclipboard/x11.h>`](include/fileclipboard/x11.h) の `fileclipboard_x11_create` を使います。XサーバーにはXFixes 2.0以上が必要です。XFixesの通知を使い、同じ所有者が選択を再設定した場合も変更トークンを進めます。

`fileclipboard_x11_get_fd` のFDが読み取り可能になったら `fileclipboard_x11_dispatch` を呼び、必要に応じて `probe` や `read_take` を再実行します。形式の照会は `TARGETS` を要求し、応答が届くまでは不明です。読み取りは通常の応答と `INCR` の分割転送を処理します。取消し・期限切れ時は、要求専用ウィンドウを破棄します。[X11 ICCCMの選択転送仕様](https://www.x.org/docs/ICCCM/icccm.pdf)

### Linuxで受け取る形式

`text/uri-list` を優先し、`x-special/gnome-copied-files` を代替形式として扱います。Thunar 4.18.8で両形式の広告を確認し、X11とWeston 13上のWaylandで `text/uri-list` からパスを読み取りました。代替形式の `copy` と `cut` はヘッダーとして読み、両方ともパス一覧を返します。ローカルの `file:` URI（ホストなし、または `localhost`）をデコードし、その他のURIは一覧から除外します。[text/uri-listの仕様](https://www.rfc-editor.org/rfc/rfc2483.html) · [file URIの仕様](https://www.rfc-editor.org/info/rfc8089/)

## サンプルと試験

```sh
# macOS
open build/fileclipboard_example.app

# Linux X11
./build/fileclipboard_example

# Windows (single-config generator)
.\build\fileclipboard_example.exe
```

- `core` はモックで、空の結果、3値照会、トークン、状態遷移、入力検証、上限、取消しと遅延応答を検証します。
- `macos` は専用の名前付きペーストボードで、ファイルURLのデコード、順序・重複、ファイル参照、テキストへの置換、破損データ、受信上限を検証します。
- `package` は一時的なインストール先から、別ビルドのC99とC++の利用側を構成、リンク、実行します。

macOSのGUIでは、日本語・絵文字・空白を含む名前の複数ファイルとフォルダをFinderで選び、⌘Cでコピーします。サンプルで **Edit → Paste**（⌘V）を実行し、表示された絶対パスと順序を確認します。次にTextEditなどでテキストをコピーします。サンプルでトークンが変化し、古い一覧が消え、貼り付けが無効になります。

WindowsとX11のサンプルは、ファイルマネージャーでコピーしたあとに実行すると、パスを標準出力に表示します。Waylandは上記のホスト連携APIを使います。

- Linuxの `linux` は両データ形式の解析を試験します。`x11` は `xvfb-run` がある場合に、独立したXサーバーで選択変更、`INCR`、タイムアウト、取消し、遅延応答の破棄を試験します。`wayland` は `wayland-server` の開発パッケージがある場合に、模擬コンポジタとのプロトコル通信、パイプ転送、選択変更、取消しを試験します。
- Windowsの `windows` はセッションのクリップボードを書き換えるため既定では無効です。試験用セッションで `cmake -S . -B build -DFILECLIPBOARD_TEST_WINDOWS_CLIPBOARD=ON` を指定してビルドし、`ctest --test-dir build -L windows --output-on-failure` を実行します。

## ライセンス

ライセンスは未決定です。採用候補はMIT Licenseです。権利表示と許諾文の保持を条件に、ライブラリの改変やアプリへの組み込み・再配布を認めるシンプルな条件のためです。採用と配布条件は権利者の決定を待ちます。[Open Source InitiativeのMIT License本文](https://opensource.org/license/mit)
