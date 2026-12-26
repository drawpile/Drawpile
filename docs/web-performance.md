# Web 版の連続描画性能

2026-12-27、ローカルの Rust release サーバーと Chrome を使用。128 本の WebSocket がそれぞれ専用レイヤーで毎秒60点を送る。別の1接続が塗りつぶし、回転複製、レイヤー操作などを繰り返す。観測用 Chrome は1ページで、描画終了後に別ページを開き、両者の表示と書き出した PNG を比較する。128台の実ブラウザやインターネット経由の測定は含まない。

## 再現

依存の準備は [ベンチマーク手順](../test/web-benchmark/README.md) を参照。PowerShell でリポジトリのルートから実行する。

```powershell
Set-Location src/web
cargo +1.100.1 build --release --locked --bin server --target-dir target/soak
node build.mjs
Set-Location ../../test/web-benchmark
$env:DRAWPILE_SERVER = "target/soak/release/server.exe"
$env:DRAWPILE_LOAD_UNDO = "1"
$env:DRAWPILE_LOAD_PATTERN = "sketch"
$env:DRAWPILE_LOAD_CYCLES = "30"
node load.mjs 128
```

1サイクルは約6秒。sketch は各人が128×256pxに曲線を重ねる。sweep は各人が幅1885pxを横切り、約0.5秒ごとに場所を変える。負荷が異なるので同じ種類・同じ長さで比較する。

## 画面を横切る試験（sweep）

| 版 | 秒 | WASM MB | フレーム間隔 p95 / 最大 ms | 50ms以上のタスク | 途中参加 秒 | サーバーピーク MB | 結果ID |
|---|---:|---:|---:|---:|---:|---:|---|
| 7949afab1 | 6 | 210 | 33.5 / 50.3 | 0 | 1.29〜1.33 | 181 | 7echmI, y8ae5w |
| 7949afab1 | 24 | 840 | 183.4 / 383.4 | 243 | 32.21 | 403 | OKyFqP |

24秒で30,900バッチ、184,224点。ACK p95 は14.3ms。途中参加はチェックポイントが届かず、3.31 MB のログを再生した。PNG は一致。6秒の値だけでは継続時のメモリ増加と遅延を見落とす。

## 局所描画（sketch）

Ryzen 7 5700X、Chrome 159.0.8154.113。3分間で230,918バッチ、1,381,680点。毎サイクル、筆者1人が2回ずつ Undo と Redo を行い、別接続からも複合編集と Undo / Redo を行う。

| 版 | 秒 | WASM MB | 途中参加 WASM MB | フレーム間隔 p95 / 最大 ms | 50ms以上のタスク | 途中参加 / 再読込 秒 | サーバーピーク MB | 結果ID |
|---|---:|---:|---:|---:|---:|---:|---:|---|
| bd4646c1a | 180 | 293.4 | 148.0 | 16.88 / 33.30 | 0 | 1.14 / 0.80 | 391 | qE7lWw |
| 履歴圧縮 v11 | 180 | 122.0 | 87.0 | 16.88 / 33.55 | 0 | 0.93 / 0.87 | 314 | 9TAL84 |

| 結果ID | 30秒 MB | 60秒 MB | 90秒 MB | 120秒 MB | 150秒 MB | 180秒 MB | Undo / Redo p95 ms |
|---|---:|---:|---:|---:|---:|---:|---:|
| qE7lWw | 82.0 | 112.4 | 171.3 | 171.3 | 293.4 | 293.4 | 5.16 / 5.03 |
| 9TAL84 | 85.7 | 85.7 | 90.9 | 100.1 | 109.5 | 122.0 | 0.94 / 0.93 |

保存・Undo 履歴をページ圧縮した v11 は3分後の WASM 容量を58%削減。両試験の PNG ハッシュは一致。スナップショットは50.62 MBから52.34 MBに増加し、復元直後の初回 Undo は24.28 msから26.76 msになった。変形を含む受信処理の p95 も12.60 msから17.84 msに増えた。各1回の測定で、さらに長いセッションでは履歴に比例してメモリが増え続ける。

## 数値の読み方

- MB は10進表記。WASM は観測ページの線形メモリの確保容量で、使用中のオブジェクトの合計や Chrome 全体の RSS とは異なる。サーバーは Windows の PeakWorkingSet64。
- フレーム間隔は requestAnimationFrame の間隔。描画完了までの待ちやコマンド受信の遅れも確認する。途中参加はページ遷移から同期と表示完了までを含む。
- 結果ID はローカルの `test/web-benchmark/results/load-<ID>/` を指す。生ログ、DB、生成物は Git 対象外。[変更履歴](web-implementation.md) も参照。
