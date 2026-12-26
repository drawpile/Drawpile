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

## 数値の読み方

- MB は10進表記。WASM は観測ページの線形メモリの確保容量で、使用中のオブジェクトの合計や Chrome 全体の RSS とは異なる。サーバーは Windows の PeakWorkingSet64。
- フレーム間隔は requestAnimationFrame の間隔。描画完了までの待ちやコマンド受信の遅れも確認する。途中参加はページ遷移から同期と表示完了までを含む。
- 結果ID はローカルの `test/web-benchmark/results/load-<ID>/` を指す。生ログ、DB、生成物は Git 対象外。[変更履歴](web-implementation.md) も参照。
