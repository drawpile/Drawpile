# Drawpile Web ベンチマーク

ビルド済みの Drawpile Web をローカルで配信し、起動時間、転送量、筆圧ストロークの表示遅延、メモリを記録します。Node.js 20 以上と Chrome が必要です。Edge を使う場合は `--channel msedge` を指定します。

## 実行

ハードウェア、ブラウザ、表示モード、ネットワーク設定を揃えて比較してください。既定の配布先は `src/web/dist` です。別の Rust 版と比較するときは `--build` に `test/web-benchmark` からの相対パスか絶対パスを指定できます。

リポジトリのルートから実行します。Rust 1.100.1、wasm-pack 0.14.0、Node.js 20 以上を使います。GPUI 0.3.0 の単一スレッド版を WebGL2 対応ブラウザで動かします。

```powershell
rustup toolchain install 1.100.1 --profile minimal --target wasm32-unknown-unknown
node src/web/build.mjs
cd test/web-benchmark
npm ci
npm run benchmark
```

Rust 版は 2048 × 2048 のキャンバス、筆圧ブラシ、消しゴム、レイヤー、取り消し・やり直し、PNG 保存を実装した試作です。既存の Sketch のサイズ曲線、硬さ、間隔を参考に、64 × 64 のタイルを更新します。通常のベンチマークは単独描画モードを使います。共同描画の実行手順は [Rust Web 版の README](../../src/web/README.md) にあります。

### 長時間試験の送信頻度とペン入力の確認

`DRAWPILE_LOAD_INTERVAL_MS` は模擬クライアントが6点送る間隔です。既定は100 ms、100から1,000の間で6,000を割り切る整数を使い、試験時間は6秒の倍数にします。1サイクルは60回の送信です。300 ms、100サイクルなら約30分間、各人が毎秒20点を送ります。複合編集の頻度も3分の1になります。Chrome のペンは画面の更新頻度のままです。総送信点数と経過時間を分けて比較してください。履歴の上限を変えず、観測は従来どおり約6秒間隔です。

`node rooms.mjs --pen-traffic` は2ページを開き、128点の移動、4回ずつ同じ入力を繰り返す移動、静止の3条件を実行します。結果は `results/rooms-*/pen.json` に保存します。`node rooms.mjs --pen` では、重複の除去、座標の小数部分、筆圧、手ぶれ補正、入力中断、共同描画の Undo / Redo も検証します。

### 画像の書き出し中の応答

Rust 版をビルドしてから `test/web-benchmark` で `npm run image-export` を実行します。Chrome で線を描き、JPEG、可逆 WebP、PNG を順に保存し、Enter からダウンロード開始までの時間、フレーム間隔の最大値、50 ms以上の間隔の回数、画面側の WASM 容量を記録します。結果は `results/export-*/metrics.json` です。フレーム間隔の計測は Enter の直前からダウンロード開始後の2フレームまでで、ワーカーのメモリは含みません。

ワーカーからの応答を確認した後、ワーカーを起動できない条件で全形式を再保存し、ファイルの全バイトを比較します。最後に書き出しを一時保留して加筆し、保存内容と編集後の絵を検証します。ワーカー追加前のビルドを測定するときだけ `node image-export.mjs --legacy` を使います。

`node image-export.mjs --ora` は小さな筆跡と、非表示にしたキャンバス全幅の筆跡で OpenRaster を検証します。通常保存した PNG と合成画像の一致、非表示の画素、レイヤー順、縮小画像、ZIP 内の CRC、ワーカー使用時・停止時のアーカイブの一致を確認します。別ビルドとの比較には環境変数 `DRAWPILE_WEB_DIST` に配布ファイルのあるディレクトリを指定できます。

### 比較

両方の結果ディレクトリを指定します。ブラウザ、回線設定、表示領域、試行数を照合し、中央値、p95、変化率を出力します。

```powershell
node compare.mjs results/BASELINE results/RUST
```

描画量の目安として、線の中央部分の赤成分から黒の被覆量を計算します。各列で中心線の上下4 pxを合計し、真っ黒な画素の数に換算した平均値です。色、線の太さ、透明度の差を含みます。

旧 Qt 版を新たに測定する場合は分岐元 `local-validation` のベンチマークを使います。このブランチでは Rust Web 版だけを起動します。以前に記録した結果ディレクトリは引き続き `compare.mjs` で比較できます。

## 共同描画の遅延と通信量

リポジトリのルートから実行します。Rust版のWebアプリとサーバーをビルドし、テスト専用の部屋でChromeの2セッションを使います。

```powershell
node src/web/build.mjs
cd src/web
cargo +1.100.1 build --locked --release --bin server
cd ../../test/web-benchmark
npm ci
$env:DRAWPILE_SERVER="target/release/server.exe"
npm run realtime
```

描画側から筆圧ストロークを20本送り、受信側で最初の点を含むWebSocketメッセージを受けた時刻（`arrivalMs`）と、その線を検出できた最初のCDPフレームの時刻（`visibleMs`）を、それぞれ描画側の pointerdown から計測します。表示時刻はブラウザのフレーム取得頻度に左右されます。最後に両画面の描画結果を照合します。

`txBytes` と `rxBytes` はそれぞれ描画側の送信と受信側の受信のペイロード合計です。接続開始時の同期、WebSocketヘッダー、TCPなどの通信量は含みません。結果は `results/rooms-*/realtime.json` に保存します。計測は同一PCのループバック接続で、外部ネットワークの遅延は含みません。

## 多人数の共同編集

上記の共同描画と同じビルドを使い、Node.js 24 以上で `test/web-benchmark` から実行します。テスト専用のサーバーはループバック上の空きポートで起動し、終了時に停止します。

```powershell
npm run load
npm run load -- 32 64 128
$env:DRAWPILE_LOAD_CYCLES="3"
npm run load -- 128
```

### 描画の途中で別のブラウザが参加する試験

送信開始から指定の秒数で新しい Chrome ページを開きます。送信は止めず、既存のページと追加ページの両方を描画終了まで維持します。次の設定は約60秒のうち37秒後に参加を開始します。

```powershell
$env:DRAWPILE_LOAD_CYCLES="10"
$env:DRAWPILE_LOAD_INTERVAL_MS="100"
$env:DRAWPILE_LOAD_PATTERN="sketch"
$env:DRAWPILE_LOAD_PEN="1"
$env:DRAWPILE_LOAD_UNDO="1"
$env:DRAWPILE_LOAD_JOIN_SECONDS="37"
node load.mjs 128
```

参加時刻は整数秒で、最低6秒の残り時間が必要です。無効にするときは0を指定します。report.json の `midJoin.firstReady` は初めて最新の操作に追いついたときのカーソル・受信量・ナビゲーション開始からの時間です。`midJoin.joinMs` は画面の描画完了を含みます。`midJoin.incumbent` は追加ページの生成から表示までの既存ページのフレーム間隔・同期処理・編集の種類別処理時間と、模擬参加者がその間に受け取った ACK の統計です。追加ページが描画中に追いつき、その後の操作も受け取り、最終 PNG が既存ページと一致することを検証します。終了後の途中参加とキャッシュ検査も続けて行います。

`DRAWPILE_LOAD_JOIN_PROCESS` は次の3種類です。同じ PC 上で Chrome のプロセスやキャッシュの共有範囲による差を測ります。100 ms以上の ACK 件数は全体と約6秒の区間ごとに保存します。最後の区間を採取した後に届く ACK は全体の集計にだけ含まれます。

- `shared`（既定）では同じ Chrome の独立したブラウザコンテキストに参加ページを開きます。
- `tab` では同じコンテキストの別タブに開きます。キャッシュは共有されますが、sessionStorage はタブごとに独立します。
- `separate` では独立した Chrome プロセスを計時前に起動し、参加時に初めてページを開きます。

同じ `DRAWPILE_SERVER` を指定して `node assets.mjs` を実行すると、空の DB で起動したサーバーの常駐量、WASM の gzip 配信、再検証の 304、非圧縮配信のバイト一致を確認できます。ETag 導入前のサーバーに限り `--baseline` を指定します。ブラウザの参加試験では `wasmRequests` で Resource Timing の転送量、`startupMaxGapMs` で追加画面の初期化中の最大フレーム間隔を確認できます。

`historyAllocatedBytes` はアプリが参照している履歴の ArrayBuffer 容量です。16 KiB 単位でまとめたページの空きや、先頭の受信パケットの履歴以外の領域も含みます。論理サイズや V8 の計測に足し合わせないでください。`startup.longestGap` の開始・終了、`startup.runtimeMs`、`startup.contextMs`、`startup.firstBinaryMs` は追加画面のナビゲーション開始からの時刻です。

`DRAWPILE_LOAD_GRAPHICS` で試験全体の描画方式を指定します。実際にキャンバスが取得したコンテキストを記録し、WebGL2 を指定した試験では WebGL2 が選ばれなければ失敗とします。

- `default`（既定）は起動画面の初期設定に従います。現在の共同描画は WebGL2 です。
- `auto`ではアプリの Automatic を使います。
- `select-webgl2` では起動画面の Renderer で WebGL2 を選択します。再読み込み時に URL の指定が維持されることも確認します。
- `webgl2` では試験用のページで navigator.gpu を未定義にし、Automatic のフォールバックを検証します。

途中参加ページの設定だけを変えるには `DRAWPILE_LOAD_JOIN_GRAPHICS` に同じ4種類のいずれかを指定します。たとえば既存の画面を Automatic にしたまま、後から開くページのみ WebGL2 を選ぶときは `$env:DRAWPILE_LOAD_JOIN_GRAPHICS="select-webgl2"` を設定して上の途中参加試験を実行します。

途中参加中の `incumbent.timeline` は既存ページの観測開始を 0 ms とし、追加ページのナビゲーション、開始ボタン押下、初回同期の時刻を記録します。既存ページの可視状態と、フレームコールバック、20 ms タイマー、WebSocket バイナリ受信それぞれの最大間隔・開始・終了が同じ時間軸に並びます。区間中に次のコールバックが来なかった場合も観測終了までを含みます。タイマーは途中参加の計測中だけ動きます。受信間隔は送信頻度にも左右され、通信遅延そのものではありません。単体試験は `node --test join-probe.test.mjs` です。

### 送信条件

既定では8、32、64、128人の描画を順に模擬します。各参加者は自分のレイヤーを作成し、100 msごとに筆圧付きの6点を送り、500 msごとにストロークを終えます。別の接続から自分のレイヤーに対して塗りつぶし、1024×1024の回転複製、取り消し・やり直し、透明度変更、レイヤー複製・結合、表示切り替え、範囲削除などを実行します。1サイクルは約6秒です。履歴の上限は1,048,576バッチまたは128 MiBです。

`historyBufferBytes` は WASM 外で保持する圧縮履歴の論理バイト数です。WASM の容量と合算しても、JS の管理領域、共有バッファの余白、GPU メモリなどは含みません。古い試験の欠測はゼロとして扱いません。`v8` は強制 GC を行わずに Chrome の Runtime.getHeapUsage で観測した値です。`backingStorageSize` は履歴などの計測と重複しうるため、WASM や履歴の値に加算しないでください。

`chrome` は Playwright が既存画面用に起動した Chrome のプロセス群です。CDP の SystemInfo.getProcessInfo で対象を特定して6秒ごとに計測します。別コンテキストや別タブからの参加も同じ Chrome なら合計に含み、`separate` で起動した別 Chrome は除外します。Windows では Private Bytes（プロセス専用にコミットしたメモリ）、Linux では PSS（共有分を按分した常駐量）を表示します。RSS の単純合計は共有ページが重複します。GPU プロセスの値はビデオメモリ使用量と異なります。1プロセスでも欠測なら全体値は欠測です。既存画面は最初の6秒間で累積 CPU 時間が最も大きい renderer の PID を追跡した推定です。

長時間試験の手順は [性能記録](../../docs/web-performance.md) を参照してください。環境変数 `DRAWPILE_LOAD_PATTERN` の既定値 `sweep` は幅1885pxを横切り、`sketch` は各自の128×256pxの範囲に曲線を描き込みます。どちらも入力点数と複合編集は同じです。`DRAWPILE_LOAD_PEN=1` を指定すると、同じ人数の送信に加えて Chrome もフレームごとに合成ペン入力を送ります。`browserPen.dispatchMs` は同期イベント処理の時間で、画面に描画されるまでの時間は含みません。結果ディレクトリの `windows.jsonl` に約6秒ごとのフレーム間隔・受信位置・WASM容量、`live-人数.json` に途中参加前の集計、`report.json` に再現性検証後の全体集計を保存します。

試験開始時の `run.json` に負荷設定、Node.js の版、実行ファイルと配布物の SHA-256 を残します。Windows と Linux では `windows.jsonl` の `serverMemory` にサーバーの常駐量、起動後のピーク、取得からの経過時間を記録します。Windows は別プロセスで約1秒ごとに取得し、2.5秒より古い値は欠測にします。Linux では procfs から読みます。取得できない場合は null です。複数人数を連続実行した場合、ピークは先に終わった試験も含みます。

筆跡の取り消しも測定する場合は `$env:DRAWPILE_LOAD_UNDO="1"` を設定します。描画者の1人が3秒ごとに直前の筆跡を取り消し、100 ms後にやり直します。その間も他の描画者は描画を続けます。

描画と編集の送信はNode.jsのWebSocketで行い、Chromeでリアルタイム描画を1画面観測します。全接続の受信順序と内容を照合し、操作完了後に別のChrome画面で履歴を再生します。描画中の画面と再生後の画面の画素差を確認し、PNG書き出しのSHA-256が一致することを検証します。

結果は `results/load-*/report.json` に保存します。主な項目は以下のとおりです。

- `ackMs` は送信から同じ接続に操作が返るまでの時間です。保存・配信に加えて、負荷を生成するNode.js側の処理時間も含みます。
- `server.cores` はCPU使用時間を経過時間で割った値です。1.0は論理コア1個を使い切る負荷です。Windowsの `rssBytes` は計測終了時のワーキングセットです。
- `browser.frameGapMs` は観測画面の requestAnimationFrame の間隔です。線ごとの表示遅延は共同描画の遅延テストで測ります。 `lateJoinMs` はページ読み込みから履歴同期と描画までの時間です。
- `browser.editMs` は操作の種類ごとに、その操作を含む WebSocket フレームの受信処理時間を集計します。同じフレームの他の操作も含み、画面への描画時間は `frameGapMs` に反映されます。
- `browser.restoredEditMs` は、筆跡の取り消しを有効にした場合に、キャッシュから再参加したブラウザで復元済みの筆跡を取り消してやり直す際の受信処理時間です。各操作後の PNG をリアルタイム描画側と照合します。
- `browser.wasmBytes` はWASMの線形メモリのサイズです。ブラウザ全体のメモリ使用量とは異なります。
- `browser.checkpoint` がある場合、途中参加したブラウザがスナップショットを受け取りました。`offset` は復元したバッチ数、`parts` はメタデータとレイヤーの受信フレーム数、`bytes` はスナップショットの合計転送量です。途中参加の計測は未更新の描画ブロックがなくなるまで待ちます。`browser.lateJoinWasmBytes` はその時点の WASM 線形メモリの容量です。
- `browser.lateJoinBytes` は初回参加時のWebSocketペイロード合計です。スナップショットを受信した場合は線を1本追加し、同じブラウザで再参加してPNGが一致することを確認します。`browser.warm.bytes` はこの再参加の受信量です。HTTPのリソースや通信ヘッダーは含みません。
- `server.joinedRssBytes` と `server.joinedPeakBytes` は、初回参加を終えた時点のサーバーのワーキングセットと、それまでの最大値です。
- `browser.checkpoint.decodeMs` は各パートの受信コールバックで復元にかかった時間の合計です。`browser.zoom16Ms` は16回のホイール入力で最大倍率に拡大し、表示範囲の描画を終えるまでの時間です。その後、パンで画面が変化することと、Fit で元の描画が復元されることを確認します。

## 継続試験の経過を読み取る

`node soak-report.mjs results/load-BUG1bI results/load-0zafYN` は既存の windows.jsonl を読み、6秒ごとの観測を10件ずつまとめて Markdown で表示します。最後の行は10件未満の場合があります。report.json で対応する送信者数とパターンの結果を確認できなければ「最終結果なし」と表示します。未完了の試験では途中参加や画像一致の判定がまだできません。

`node plot-memory.mjs results/load-JqA1C2 results/load-T9OcNW results/comparison.svg` は同条件の完了した2回分の Chrome 全体、既存画面の推定プロセス、WASM 外の履歴をグラフにします。各試験は送信者数を1種類に固定し、Windows の Private Bytes を欠測なく計測してください。出力先は新しいファイル名を指定します。

### IndexedDB と復元の確認

`node history-memory.mjs` は Web ビルドの `history.js` だけを使って IndexedDB の影響を調べます。Playwright の一時コンテキストと一時ディレクトリを使う通常プロファイルの各々で Chrome を起動し、4 KiB と16 KiBの疑似乱数データを合計32 MiB書き込みます。1250 ms待った前後の Chrome プロセス群、保存時間、ストレージ使用量を `results/history-*/` に記録します。復元と同じレコード内にある他のページを削除した後の読み戻しも確認します。描画や WebSocket 接続は行いません。

`--resident` をグラフ生成コマンドの末尾に付けると、3段目は履歴の論理サイズから、既存画面が JS 配列として保持する容量（`historyAllocatedBytes`）に変わります。`historyOffloadedBytes` は退避して配列を手放した容量、`historyRestoredBlocks` は読み戻したブロックの累計です。いずれも IndexedDB 自体のディスク使用量や Chrome が内部で消費するメモリの指標とは異なります。

128人・30分設定に `DRAWPILE_TEST_SPILL=1` を加えると、終盤の Undo で読み戻しがあったことと、退避した履歴を含む DPR の保存、ローカルでの再読み込み、PNG と再保存バイト列の一致を検証します。通常の30分計測が終わった後に保存試験を行います。

ストレージ障害の確認には、新しい PowerShell で `test/web-benchmark` から次を実行します。テストが作成する専用の Chrome コンテキストで、一方は IndexedDB のオープンを拒否し、もう一方はテスト用の退避ページを消してから Undo と Redo を送信します。

```powershell
$env:DRAWPILE_SERVER = "target/browser/release/server.exe"
$env:DRAWPILE_TEST_STORAGE = "1"
$env:DRAWPILE_LOAD_PATTERN = "sketch"
node load.mjs 1
```

25 ms 以上のフレーム間隔を含む約6秒の区間数、最大間隔があった区間の ACK p95 と長いタスク数も表示します。古いログは小数第2位に丸めた最大値で区間を判定します。新しいログの `frameCounts` は丸める前の rAF 間隔から25 / 50 / 100 ms以上をそれぞれ数えます。100 msの間隔は3項目すべてに含みます。実際に表示されなかったフレーム数とは異なります。完了時には最終サンプル以後の同期完了待ちも含めて集計し、未完了時は記録済み区間の合計だけを使います。`node --test frame-pauses.test.mjs join-probe.test.mjs` で境界値、欠測と旧ログの扱いを確認できます。

WASM は区間末の線形メモリ容量で、増分は前の区間末との差です。最大未反映バッチ数は各観測時点で送信目標とブラウザの受信位置の差を取り、区間内の最大値を示します。サンプリング間の瞬間的な遅れは含みません。長いタスクは観測区間ごとの合計です。

## 計測条件

- 既定はヘッドレス Chrome で5回。各回で新しいブラウザを起動し、HTTP キャッシュを無効にします。CDP の回線設定は上下 6 MiB/s、遅延 40 ms です。ループバックの速度で測る場合は `--network local` を指定します。
- 配信は一時的なループバック専用 HTTP サーバーで行います。COOP と COEP を設定し、WASM と JavaScript などは gzip で配信します。
- 2048 × 2048 の白紙から開始します。表示領域は 1280 × 800、DPR は 1、言語は英語です。既定のブラシを使います。
- `--runs 1` で動作確認、`--startup-only` で起動だけの測定、`--headed` でブラウザを表示して実行できます。

## 結果の読み方

`results/<実行日時>/report.json` にビルドのコミット表記、各ファイルの SHA-256、ブラウザバージョン、各回の測定値、中央値と p95 を保存します。p95 は昇順の 95% 番目を切り上げた順位の値です。5回の起動測定では最大値になります。各回の描画前後の PNG でキャンバスとブラシを確認できます。

| 指標 | 測定方法 |
| --- | --- |
| `canvasMs` | Start ボタンのクリックから GPUI の初回描画後に可視 canvas を検出したフレームまで。ページの読み込みは対象外です。 |
| `transferBytes` | `drawpile.js` と `drawpile_bg.wasm` の Resource Timing の transferSize 合計。HTTP ヘッダーを含みます。 |
| `strokeMs` | 各回20本の筆圧ストロークを描き、全試行のサンプルを集計します。ペンの pointerdown から線を検出した最初の CDP フレームまでの時間です。 |
| `startupMemory` / `finalMemory` | 描画前後の WASM 線形メモリの容量とページの JS ヒープ使用量。GPU、ワーカーの JS ヒープ、ブラウザ全体の常駐メモリは対象外です。 |

各ストロークは画面上の x=370 から x=754 まで、12 px ごとに32点を送ります。送信間隔の目安は 8 ms です。実際の入力時間とイベント数は `durationMs` と `inputEvents` に記録します。線の検出は始点から 8〜79 px、中心線の上下 2 px 以内で、白からの赤成分の減少量を合計して 440 以上になった時点です。縮小表示で線が複数行に分かれる場合も検出できます。新しいレイアウトに合わせて始点を変更しました。比較時は両版を同じ条件で再計測してください。

フレーム取得と PNG のデコードは描画負荷に影響します。遅延の値は同じ計測方式での比較に使ってください。画面に光が出るまでの時間や物理ペンの遅延は含みません。線の検出に失敗した場合は、失敗時の PNG を確認してください。

## 保存済みの負荷試験から途中参加だけを再測定する

`test/web-benchmark` で、完了済みの `results/load-…` のディレクトリ名と送信者数を指定します。元の redb を新しい結果ディレクトリへコピーし、試験サーバーはコピーを開きます。新しい試験では部屋名を report.json に記録します。古い試験で部屋名を記録していない場合は環境変数 DRAWPILE_REPLAY_ROOM に試験の UUID を指定します。

```powershell
$env:DRAWPILE_SERVER = "target/native/release/server.exe"
$env:DRAWPILE_REPLAY_SOURCE = "load-BUG1bI"
$env:DRAWPILE_REPLAY_ROOM = "9bb4f304-7329-4a79-a751-964c3a7dad7d"
node load.mjs 128
Remove-Item Env:DRAWPILE_REPLAY_SOURCE, Env:DRAWPILE_REPLAY_ROOM
```

同じ部屋に新しいブラウザコンテキストで3回参加します。最初は非圧縮ログ全体、次は圧縮ログ全体、最後はチェックポイントと圧縮差分を使います。最初の実行にデータベース読み込みを含みます。チェックポイント位置は生成の進み具合で変わるので比較時に確認してください。各ページの受信時間、線形メモリ容量、フレーム数、圧縮フレーム数などを replay.json に出力し、最終位置と PNG の一致を検証します。元の試験終了時に追加した Undo / Redo 等も復元対象です。

長時間の記録で保存と再読み込みも調べるには、実行前に `$env:DRAWPILE_REPLAY_PROJECT = "1"` を指定します。圧縮ログとチェックポイントの2通りでルームに入り、Save で保存した DPR3 を新しい単独描画ページに読み込み、元の PNG と比較します。結果ディレクトリに DPR を残します。終了後は `Remove-Item Env:DRAWPILE_REPLAY_PROJECT` で解除します。

チェックポイント側では再度開いて途中で中止し、編集中の PNG が同じであることも確認します。進捗ボタンが操作できる長さの試験データを使ってください。

保存済み DPR3 のみを再測定する場合は、`DRAWPILE_REPLAY_SOURCE` を設定せずに次を実行します。元の replay.json の PNG ハッシュと再度出力した PNG を照合し、再保存した DPR3 の全バイトも比較します。起動後に最初の requestAnimationFrame コールバックが来るまでの時間を firstFrameMs、最初の5回の経過時間を startupFramesMs に分離し、そこからファイルを開いて描画が終わるまでのフレーム間隔を集計します。resaveMs は Save クリックからダウンロードイベントまでです。

```powershell
$env:DRAWPILE_SERVER = "target/native/release/server.exe"
$env:DRAWPILE_PROJECT_SOURCE = "load-JkMQYx"
node load.mjs 128
Remove-Item Env:DRAWPILE_PROJECT_SOURCE
```

## 複数画面での GPU と Chrome 親プロセスの切り分け

専用の Chrome で128人の描画を144秒間流し、48秒後に同じプロセスの別コンテキストから参加します。リポジトリのサーバーと Web 版をビルド後、このディレクトリで実行します。

```powershell
$env:DRAWPILE_LOAD_PATTERN = "sketch"
$env:DRAWPILE_LOAD_UNDO = "1"
$env:DRAWPILE_LOAD_PEN = "1"
$env:DRAWPILE_LOAD_INTERVAL_MS = "100"
$env:DRAWPILE_LOAD_CYCLES = "24"
$env:DRAWPILE_LOAD_JOIN_SECONDS = "48"
$env:DRAWPILE_LOAD_JOIN_PROCESS = "shared"
$env:DRAWPILE_PROFILE_GL = "1"
$env:DRAWPILE_GL_PERIOD = "7"
node load.mjs 128
node gl-report.mjs results/load-XXXXXX
```

最後のパスを実行時に表示されたディレクトリに変更します。`after` は途中参加が完了した後の完全な6秒区間、`observer` は途中参加側です。親プロセスの増分と両画面の IndexedDB 書き込み量は、区間群の最初と最後の標本の差です。GPU プロセスの CPU 時間と GPU タイマーは別に集計します。

- `DRAWPILE_GL_PERIOD` は計測するフレーム間隔で、既定値は31です。`DRAWPILE_GL_SPLIT=1` では、描画開始から blit 完了、描画開始から blit 直前、blit 単独の3種類を別フレームで交互に測ります。各標本は別々の描画に対応するため足し合わせられません。
- `DRAWPILE_LOAD_JOIN_PROCESS=tab` で同じプロファイル内の2タブを比較できます。さらに `DRAWPILE_DISK_PROFILE=1` を指定すると Playwright の一時ディスクプロファイルを使用します。利用者の Chrome プロファイルは使用しません。このモードでは人数を1種類だけ指定します。
- `DRAWPILE_TEST_CACHE_EXPIRY=1` で、計測終了後に途中参加側のキャッシュの有効期間だけを1 msに短縮し、期限切れ削除とその後の PNG 一致を確認します。比較用の旧版と `separate` では指定しません。
- `DRAWPILE_PROFILE_GL=0` で WebGL の計測を解除します。ディスクプロファイルと期限切れ試験も既定では無効です。

### ディスク保存プロファイルで128人・30分

上の144秒試験と同じく `sketch`、Undo、ペンを有効にしてから次の設定に変更します。1サイクル60回の入力を100サイクル送り、20分時点で2タブ目が参加します。試験終了後に IndexedDB に退避した履歴を使った Undo とプロジェクトの復元を検証します。

```powershell
$env:DRAWPILE_LOAD_INTERVAL_MS = "300"
$env:DRAWPILE_LOAD_CYCLES = "100"
$env:DRAWPILE_LOAD_JOIN_SECONDS = "1200"
$env:DRAWPILE_LOAD_JOIN_PROCESS = "tab"
$env:DRAWPILE_DISK_PROFILE = "1"
$env:DRAWPILE_PROFILE_GL = "0"
$env:DRAWPILE_TEST_SPILL = "1"
node load.mjs 128
node soak-report.mjs results/load-XXXXXX
```

`soak-report.mjs` は WebGL 計測を外しても GPU プロセスの累積 CPU 時間差を実測経過秒で割って表示します。1000 ms/s が論理 CPU 1個分です。PID が変わった区間や欠測は「—」です。既存タブの参加前後の停止は rAF コールバックの実時刻から求め、参加ボタンのクリックをまたぐ間隔はそこで分割します。参加タブの `midJoin.startup.paintFrames` はクリックから参加完了までに `data-painting` を検出したフレーム数です。

同じ `DRAWPILE_DISK_PROFILE=1` で `node join-isolation.mjs blank join prepared raw` を実行すると、条件ごとに新しいディスクプロファイルで既存タブのペン送信とフレーム間隔を測れます。`blank` は空タブの作成のみ、`join` は新しいタブで参加、`prepared` はあらかじめ開いた空タブで参加、`raw` は新しいタブで参加中に生のペン入力も発行します。この切り分け試験の入力は模擬ペン1本です。

### タブ作成時の画面更新と入力を調べる

ディスク保存プロファイルの設定で `node join-isolation.mjs blank join prepared raw` を実行すると、空タブ、通常参加、準備済みタブ、フレームに依存しないペン入力を比較できます。`node join-isolation.mjs raw raw raw raw raw` は新規プロファイルで5回測定します。`wall` はブラウザの rAF コールバック、`blit` は WebGL2 の最終コピー呼び出し、`max send gap` は WebSocket 送信の最大間隔です。コピー完了後にモニターに表示された時刻は測っていません。

128人試験の `DRAWPILE_LOAD_PEN=1` に `DRAWPILE_LOAD_RAW_PEN=1` を追加すると、rAF ごとの pointermove の代わりに16 msタイマーで pointerrawupdate を送ります。既存の rAF 間隔の計測はそのままです。`soak-report.mjs` と `midJoin.incumbent.timeline.maxBlitGap` で途中参加中の既存画面の転送間隔を確認できます。描画要求がない時間も含むため、連続入力時に比較します。ブラウザ試験の `run.json` は WASM と JS バインディングのハッシュを区別します。

### Chrome の合成画像とペン入力を照合する

ディスク保存プロファイルでの30分試験に次の設定を追加します。72秒の比較では `DRAWPILE_LOAD_CYCLES=4`、`DRAWPILE_LOAD_JOIN_SECONDS=30`、`DRAWPILE_TEST_SPILL=0` にします。

```powershell
$env:DRAWPILE_LOAD_PEN = "1"
$env:DRAWPILE_LOAD_RAW_PEN = "1"
$env:DRAWPILE_RAW_INTERVAL_MS = "8"
$env:DRAWPILE_PRESENT = "1"
$env:DRAWPILE_PROFILE_ACK = "1"
$env:DRAWPILE_PROFILE_GL = "1"
$env:DRAWPILE_GL_PERIOD = "31"
node load.mjs 128
node soak-report.mjs results/load-XXXXXX
```

WebGL2、1280×800、倍率1の専用 Chrome を使います。raw 入力間隔は8 msまたは16 ms（既定）。`DRAWPILE_PRESENT=1` で参加中の既存タブを計測します。60秒以上の試験では全体の25%と85%でも各1.2秒測ります。参加開始の前後8秒と重なる定常計測は省きます。`node join-isolation.mjs raw raw raw` でも利用できます。`DRAWPILE_TRACE_JOIN` とは併用できません。

- 試験中だけ、WebGL の最終コピー後にツールバー左上の24 px四方2か所へ12ビットの連番を描きます。CDP で取得した320×200の PNG から番号を読み、Chrome のフレーム時刻と照合します。サーバーの履歴や作品の PNG には含めません。画像自体は保存しません。
- `report.json` の `presentation` と `midJoin.incumbent.presentation` に結果を記録します。`tagged` は確認した固有の番号、`copies` は番号を付けた転送数です。`gapMs` は確認した番号の間隔、`penToCaptureMs` はその転送の直前のペンイベントから合成画像まで、`allPenToCaptureMs` はそれ以前の入力も含めて、同じか後の番号が最初に見えるまでの時間です。最後まで確認できない入力は `unobservedPens` に分離します。取得できなかったフレームが実際に落ちたかは判別できません。
- `rasterFlushMs` はトレース区間中の Chrome 全体の `RasterDecoderImpl::DoEndRasterCHROMIUM::Flush` です。ページごとの値ではありません。画面取得とトレースにも負荷があるため、同一設定同士で比較してください。ペンの物理的な入力時刻やモニターが発光した時刻は対象外です。

### 保存と描画コマンドを同時に測る

上記の30分設定で `node load.mjs 128` の実行前に `DRAWPILE_PROFILE_ACK=1`、`DRAWPILE_PROFILE_GL=1`、`DRAWPILE_GL_PERIOD=31` を環境変数で指定します。短時間の比較ではサイクル数を5、参加を30秒、計測間隔を7にして、`DRAWPILE_TEST_SPILL=0` にします。計測後に次を実行します。

```powershell
node ack-report.mjs results/load-XXXXXX
node gl-report.mjs results/load-XXXXXX
node soak-report.mjs results/load-XXXXXX
$env:DRAWPILE_BENCH_DBS = (Resolve-Path results/load-XXXXXX/rooms.redb).Path
cargo test --locked --manifest-path ../../Cargo.toml --bin server room_log_stats -- --ignored --nocapture
```

`room_log_stats` は終了した試験の DB をメモリ上にコピーして調べます。複数の絶対パスは Windows ではセミコロン、Linux ではコロンで区切ります。`stored` はキーと値、`metadata` は索引など、`fragmentation` はページの未使用領域、`saved` は LZ4 で削減したバイト数です。`packed` は圧縮行数です。DB 全体のため、初期設定、ヘッダーと試験後の動作確認も含みます。

### ACK の経路を測る

上のディスク保存試験と同じ設定で、サーバーも計測対応版にビルドしてから次の項目を変更します。2分間の高頻度入力で比較する例です。

```powershell
$env:DRAWPILE_PROFILE_ACK = "1"
$env:DRAWPILE_LOAD_INTERVAL_MS = "100"
$env:DRAWPILE_LOAD_CYCLES = "20"
$env:DRAWPILE_LOAD_JOIN_SECONDS = "36"
$env:DRAWPILE_TEST_SPILL = "0"
node load.mjs 128
node ack-report.mjs results/load-XXXXXX
```

ACK は Node が送信する直前から同じ編集が WebSocket で送信元に戻るまでを測ります。初期設定、Chrome のペン、試験後のキャッシュ確認は集計から外します。計測は人数1種類のライブ試験用です。通常運用では `DRAWPILE_PROFILE_ACK` を外します。

- `commits.txt` はサーバーが保存した操作の範囲（先頭を含み末尾を含まない）と各工程のマイクロ秒、`echoes.json` は操作位置ごとの往復ミリ秒です。描画データやクライアントIDは記録しません。
- `ack-report.mjs` は操作位置で照合し、模擬ユーザーの編集を含むコミットごとに4区間を集計します。`queueMs` は先頭の編集のデコード後からキュー取り出しまで、`prepareMs` は権限検証・符号化・書き込み開始待ち・挿入、`commitMs` は redb コミット、`publishMs` は保存後の履歴更新と配信通知までです。ソケット書き出し、通信、Node の受信待ちは往復時間に含まれます。区間ごとの p95 は加算できません。
- `senderLoopMaxMs` は Node のイベントループの遅れを10 ms分解能で記録した6秒ごとの最大値です。`worst` に往復時間が最長の3グループが出ます。キュー時間はグループ先頭の値なので、最長の編集自身の待ち時間とは異なることがあります。
- `allCommitMs` は初期設定を除いた全コミットの所要時間です。`penOnlyWorst` は模擬ユーザーを含まないペン専用コミットのうち保存が最も遅いものです。
- `afterSlow` は計測区間で8 ms以上かかったコミットの直後の1グループを集計します。`queueMs` は後続グループ先頭のキュー待ち、`ackMs` と `penMs` はそのグループ内の模擬ユーザーと Chrome ペンの往復時間です。直前の保存中に到着したかどうかは区別しません。該当サンプルがゼロの項目は null です。
- 新しい `commits.txt` の末尾2列は redb の挿入時間（µs）と履歴行数です。`db.insertMs` は書き込み開始後のテーブル取得から挿入・テーブル解放までで、`prepareMs` の一部です。`db.burstInsertMs` は8編集以上のグループだけを集計します。`db.records` は初期設定を除いた履歴行数、`db.batches` は同じ区間の編集数です。ペンだけのグループも含みます。以前のログでは `db` を省略します。
- ブラウザのペンも有効なら `pen-echoes.json` に操作位置と送信からエコー受信までの時間を記録します。ペンの往復時間は `pen.ackMs`、最も遅かった操作と同じコミットの所要時間は `pen.worstPen` を参照してください。画面への反映時間や実機のペン入力遅延は含みません。以前のペン往復時間のないログではこれらの欄を省きます。
- GPU の比較で `DRAWPILE_PROFILE_GL=1` と `DRAWPILE_GL_SPLIT=1` を組み合わせると描画と最終コピーを別々に測れます。`DRAWPILE_GL_ALPHA=0` または `1` は WebGL2 の表示バッファのアルファ設定だけを上書きします。通常の設定を検証する場合はこの変数を外します。
- `node gl-report.mjs results/load-XXXXXX` の `commandMs` は `DRAWPILE_GL_PERIOD` フレームごとに WASM レンダラーからブラウザの時計を読みます。`bind` はインスタンスの更新とアトラスの準備、`encode` はコマンドの記録完了まで、`submit` は wgpu のキュー送信から呼び出しが戻るまで、`total` は3区間全体の経過時間です。GPU の完了は待ちません。WebGL の最初の draw から blit までの呼び出し時間は `submitMs`、GPU タイマークエリの値は `drawToBlitMs` です。計測自体の負荷を含むので、同じ条件で比較してください。
