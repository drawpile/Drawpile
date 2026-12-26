# Drawpile Rust

`rust-only` は Web を優先した共同お絵描きクライアントとルームサーバーの開発ブランチです。描画、個人レイヤー、Undo、履歴圧縮、WebSocket の処理を [Rust ワークスペース](src/web/) で共有します。

| 対象 | 構成 |
| --- | --- |
| Web | Rust / GPUI → WebAssembly。ブラウザでの起動と画像保存には JavaScript も使います |
| Windows x64 | Rust / GPUI / D3D11。MSVC リンカーと Windows SDK が必要です |
| ルームサーバー | Rust / axum / redb。Web 版の配信とルームの永続化を担当します |

## Web 版を起動する

rustup、Node.js 20 以上、wasm-pack 0.14.0 を用意し、リポジトリのルートで実行します。Rust のバージョンと WASM ターゲットは [rust-toolchain.toml](rust-toolchain.toml) で指定しています。

```sh
node src/web/build.mjs
cargo run --release --locked --bin server
```

[ローカルの描画画面](http://127.0.0.1:8080/) の **Start** で単独描画、**New room** で共同描画を開始します。ルートと `src/web` のどちらで起動しても、配布先は `src/web/dist`、既定のデータベースは `src/web/data/rooms.redb` です。待受先は `DRAWPILE_ADDR`、保存先は `DRAWPILE_DB` で変更できます。

## Windows 版を起動する

```sh
cargo run --locked --features desktop --bin drawpile
```

## 検証と移植状況

- [操作方法とテスト手順](src/web/README.md)
- [実装済みの機能と残る課題](docs/web-implementation.md)
- [128人の連続描画の実測値](docs/web-performance.md)と[ベンチマーク手順](test/web-benchmark/README.md)

分岐元は `local-validation` の `c67deaf09` です。旧 Qt 版、C/C++ エンジン、FFI ツールと旧パッケージのビルドは分岐元に保存しています。旧プロトコルとの互換性はありません。アニメーション、チャット、管理機能、ORA 読み込みなどは未移植です。`doc/` は移植の参考用に残した旧仕様です。

[GPL-3.0-or-later](LICENSE.txt) · [原作者と貢献者](AUTHORS) · [同梱フォントのライセンス](src/web/fonts/OFL.txt)
