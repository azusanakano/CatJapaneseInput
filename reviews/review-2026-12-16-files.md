# 2026年12月16日　Rust 移行差分のファイル別レビュー

[指摘、再現条件、全体の再評価](review-2026-12-16.md)に対応する確認記録。範囲は `032c032..60ed404`。Git の差分は63ファイル、追加6,630行、削除2,614行。追加と削除は Git の numstat に従い、パッチ中の行も外側の Git 差分として数えた。MSI はバイナリとして調査した。行数は各ファイル全体の長さを示すものではない。

## 配布物、手順、比較資料

| ファイル | 追加 | 削除 | 確認した点 |
|---|---:|---:|---|
| [.gitignore](../.gitignore) | 1 | 0 | TIP だけを個別テストした場合の target が除外されることを確認。 |
| [README.md](../README.md) | 20 | 7 | 配布リンク、版番号、両アーキテクチャ、Rust の責務と各測定の関係を照合。R02、R04 |
| [dist/CatJapaneseInput-3.35.6383.100/CatJapaneseInput-3.35.6383.100-Windows-x64-unsigned.msi](../dist/CatJapaneseInput-3.35.6383.100/CatJapaneseInput-3.35.6383.100-Windows-x64-unsigned.msi) | - | - | 旧版と現版の Property、Upgrade、Component、File、実行順、SHA-256 を読取専用で比較。R02 |
| [dist/CatJapaneseInput-3.35.6383.100/CatJapaneseInput-3.35.6383.100-Windows-x64-unsigned.msi.sha256](../dist/CatJapaneseInput-3.35.6383.100/CatJapaneseInput-3.35.6383.100-Windows-x64-unsigned.msi.sha256) | 1 | 1 | 実ファイルの SHA-256 とファイル名を照合。R02 |
| [docs/benchmarks/history-evaluation.md](../docs/benchmarks/history-evaluation.md) | 4 | 0 | 比較可能な予測候補がないときの計測値と理由名を C++ と JS に照合。 |
| [docs/benchmarks/rust-history-commit-6383.md](../docs/benchmarks/rust-history-commit-6383.md) | 192 | 0 | 履歴更新と複数文節の比較対象、集計、確認範囲を検査。数値表70行を集計結果と照合。 |
| [docs/benchmarks/rust-multisegment-6383.md](../docs/benchmarks/rust-multisegment-6383.md) | 177 | 0 | 文節抽出を含む測定と確定追跡単体の区別を確認。数値表66行を集計結果と照合。 |
| [docs/benchmarks/rust-native-6383.md](../docs/benchmarks/rust-native-6383.md) | 51 | 0 | 合成出力7組と比較用 CSV の要約を再検査。時間制限と実アプリの検証範囲を確認。 |
| [docs/benchmarks/rust-prediction-6383.md](../docs/benchmarks/rust-prediction-6383.md) | 148 | 0 | 予測、履歴変更と再利用の区別を確認。数値表50行を集計結果と照合。 |

## Mozc との接続と確定追跡

| ファイル | 追加 | 削除 | 確認した点 |
|---|---:|---:|---|
| [native/mozc/BUILD.bazel](../native/mozc/BUILD.bazel) | 6 | 14 | サーバー用 Rust ライブラリの公開範囲、システム依存、utf8proc の重複リンク解消を確認。 |
| [native/mozc/catj_commit_tracker.cc](../native/mozc/catj_commit_tracker.cc) | 116 | 74 | 8枠の再利用、飛ばした枠の解放、直前の文節への移動、コピーとリセットを確認。 |
| [native/mozc/catj_commit_tracker.h](../native/mozc/catj_commit_tracker.h) | 72 | 20 | テンプレートの選択、借用と所有、Protobuf のコールバック中の寿命を確認。 |
| [native/mozc/catj_commit_tracker_test.cc](../native/mozc/catj_commit_tracker_test.cc) | 106 | 5 | 通知の逆順、複製、転送、NUL、周回、途中の通知欠落と訂正の順序を確認。 |
| [native/mozc/catj_context.cc](../native/mozc/catj_context.cc) | 91 | 345 | UTF-16LE の長さ、行フラグ、プレビューの所有権、再出現加点の受け渡しを確認。R04、R06 |
| [native/mozc/catj_context.h](../native/mozc/catj_context.h) | 23 | 4 | 文脈の取得状態と未使用理由、履歴採用条件の宣言を Rust と照合。 |
| [native/mozc/catj_context_model.cc](../native/mozc/catj_context_model.cc) | 51 | 158 | 正規化の一回実行、モデル切替、候補表記の共有、準備済み履歴の寿命を確認。R04、R09 |
| [native/mozc/catj_context_model.h](../native/mozc/catj_context_model.h) | 29 | 3 | スナップショットが持つ元サイズ、可変キャッシュの同期、弱参照を確認。 |
| [native/mozc/catj_context_model_test.cc](../native/mozc/catj_context_model_test.cc) | 33 | 1 | 共有と再準備、得点一致を検査する条件とプローブの経路を確認。 |
| [native/mozc/catj_correction_history.h](../native/mozc/catj_correction_history.h) | 6 | 0 | 訂正一覧へのアクセス範囲、所有権とコピーの制約を確認。R08 |
| [native/mozc/engine/catj_reranker.cc](../native/mozc/engine/catj_reranker.cc) | 140 | 226 | 候補と文節を指すビューの寿命、期限判定、入れ替えと明示選択の記録を照合。 |

## Rust と Unicode

| ファイル | 追加 | 削除 | 確認した点 |
|---|---:|---:|---|
| [native/mozc/rust/build.rs](../native/mozc/rust/build.rs) | 37 | 0 | Cargo の再ビルド条件、外部コマンドの失敗伝播、C オブジェクトのリンクを確認。 |
| [native/mozc/rust/src/context.rs](../native/mozc/rust/src/context.rs) | 532 | 0 | 左右と欄外の範囲、書記素境界、改行、欠測・空行、プレビューの省略を比較。R06 |
| [native/mozc/rust/src/correction.rs](../native/mozc/rust/src/correction.rs) | 60 | 39 | 訂正の正規化、文脈の照合、重複排除、古い記録の読取を確認。R08 |
| [native/mozc/rust/src/history.rs](../native/mozc/rust/src/history.rs) | 599 | 0 | 初回復元、削除と保存の優先順、終了、世代、スナップショット無効化を確認。R03、R08 |
| [native/mozc/rust/src/lib.rs](../native/mozc/rust/src/lib.rs) | 21 | 45 | 空配列、参照先の寿命、例外の境界、C と Rust の項目順を照合。 |
| [native/mozc/rust/src/model.rs](../native/mozc/rust/src/model.rs) | 175 | 43 | 履歴の行境界、特徴量の再利用と正規化、INT8 の計算順と得点を照合。R04 |
| [native/mozc/rust/src/rerank.rs](../native/mozc/rust/src/rerank.rs) | 470 | 0 | 候補保護、部分一致、閾値、期限切れ、訂正優先と文節上限を比較。 |
| [native/mozc/rust/src/scoring.rs](../native/mozc/rust/src/scoring.rs) | 126 | 0 | 履歴採用条件、時間配分、完全一致の加点と UTF-8 検査の回数を確認。R04 |
| [native/mozc/rust/src/segments.rs](../native/mozc/rust/src/segments.rs) | 148 | 0 | 品詞境界、単一・複数トークン、32文節と96バイトの上限、全文一致を確認。 |
| [native/mozc/rust/src/tracker.rs](../native/mozc/rust/src/tracker.rs) | 210 | 488 | 連番と世代、8ビットのマスク、全256通りの確認パターンと打ち直しの成立条件を確認。 |
| [native/mozc/rust/src/unicode.rs](../native/mozc/rust/src/unicode.rs) | 218 | 0 | 半角カナの変換、部分 NFC、Hangul、結合記号の上限と再配列を確認。R09 |
| [native/mozc/rust/src/visible.rs](../native/mozc/rust/src/visible.rs) | 962 | 0 | 取得要求、世代、イベント、有効期限、座標、行の選択と併合順を確認。R01、R05、R07 |
| [native/mozc/rust/tip/Cargo.lock](../native/mozc/rust/tip/Cargo.lock) | 7 | 0 | TIP の固定依存と外部クレートがないことを確認。 |
| [native/mozc/rust/tip/Cargo.toml](../native/mozc/rust/tip/Cargo.toml) | 16 | 0 | 静的ライブラリ、ホスト内のパニック時の扱い、テスト時の構成を確認。 |
| [native/mozc/rust/tip/lib.rs](../native/mozc/rust/tip/lib.rs) | 409 | 0 | 入力末尾の保持、置換と削除の状態遷移、表示位置の飽和演算と画素処理を確認。 |
| [native/mozc/rust/unicode_tables.c](../native/mozc/rust/unicode_tables.c) | 18 | 0 | 固定した utf8proc の版、結合・分解のプロパティを C で読む処理を確認。R09 |
| [native/mozc/rust/unicode_tables.cmd](../native/mozc/rust/unicode_tables.cmd) | 12 | 0 | MSVC の x64 初期化、コンパイル、アーカイブ、異常終了コードの伝播を確認。 |

## Windows と TSF

| ファイル | 追加 | 削除 | 確認した点 |
|---|---:|---:|---|
| [native/mozc/win32/BUILD.bazel](../native/mozc/win32/BUILD.bazel) | 14 | 1 | TIP の x86 と x64 の選択、サーバー用 Rust 依存の分離を確認。 |
| [native/mozc/win32/caret_context.cc](../native/mozc/win32/caret_context.cc) | 105 | 191 | COM スレッドと Rust ワーカーの寿命、取得権の照合、通常欄の設定を確認。R01、R05 |
| [native/mozc/win32/field_context.h](../native/mozc/win32/field_context.h) | 68 | 139 | 固定長構造体のサイズとフィールド順、ポインターの識別、両アーキテクチャを確認。 |
| [native/mozc/win32/history_storage.cc](../native/mozc/win32/history_storage.cc) | 79 | 129 | 読取、圧縮、暗号化、置換、削除マーカーの順序と失敗処理を確認。R03 |
| [native/mozc/win32/history_storage.h](../native/mozc/win32/history_storage.h) | 26 | 28 | 保存状態コード、コールバック、パスの寿命を Rust と照合。 |
| [native/mozc/win32/input_history.cc](../native/mozc/win32/input_history.cc) | 102 | 200 | 本文と訂正のキャッシュ、世代、ロックの順序、ワーカーの終了を確認。R03、R08 |
| [native/mozc/win32/input_history.h](../native/mozc/win32/input_history.h) | 4 | 19 | スナップショット共有、確定世代、呼び出し元への戻り値を確認。 |
| [native/mozc/win32/input_history_test.cc](../native/mozc/win32/input_history_test.cc) | 54 | 0 | 復元、形式互換、ロック、削除後の通知、スナップショットのテストを確認。R03 の複合条件を追加検証。 |
| [native/mozc/win32/tip/catj_context_preview_window.cc](../native/mozc/win32/tip/catj_context_preview_window.cc) | 9 | 54 | モニター範囲、カーソル回避、DIB の画素数とアルファの受け渡しを確認。 |
| [native/mozc/win32/visible_text.cc](../native/mozc/win32/visible_text.cc) | 114 | 167 | 対象の識別、イベント登録、取消後の読み取り、矩形探索と文字取得の順序を確認。R05、R07 |
| [native/mozc/win32/visible_text.h](../native/mozc/win32/visible_text.h) | 18 | 20 | ウィンドウ、プロセス、世代、表示設定、座標の表現と ABI を照合。 |

## テストと計測

| ファイル | 追加 | 削除 | 確認した点 |
|---|---:|---:|---|
| [test/history-bench/results_test.cc](../test/history-bench/results_test.cc) | 16 | 1 | 候補が1件と2件の場合の区別、理由別の件数と集計を確認。 |
| [test/stage-context-ime.test.ps1](../test/stage-context-ime.test.ps1) | 4 | 2 | 辞書のみ、新規、再適用、旧10段階の順序と TIP の両ライブラリを確認。 |
| [tools/benchmarks/correction/native.mjs](../tools/benchmarks/correction/native.mjs) | 6 | 10 | 単体プローブでのヘッダーと Rust 静的ライブラリの結合、C の重複コンパイル解消を確認。 |
| [tools/benchmarks/history/build.mjs](../tools/benchmarks/history/build.mjs) | 36 | 1 | 対象版のハッシュ、コピー後の検査、実際の時間判定・採点を観測する挿入箇所を確認。 |
| [tools/benchmarks/history/check-results.mjs](../tools/benchmarks/history/check-results.mjs) | 6 | 3 | 履歴あり・候補不足時の制限時間、使用量、非有限値、昇格の検査を C++ と照合。 |
| [tools/benchmarks/history/native/session/catj_bench_results.h](../tools/benchmarks/history/native/session/catj_bench_results.h) | 5 | 0 | 比較を省略した場合の理由と失敗条件を JS および合成テストと照合。 |

## Mozc パッチとビルド手順

| ファイル | 追加 | 削除 | 確認した点 |
|---|---:|---:|---|
| [tools/mozc/catj-engine.patch](../tools/mozc/catj-engine.patch) | 69 | 74 | 履歴と本文の優先順、予算の開始、得点、再出現加点、期限切れを追跡。R04、R09 |
| [tools/mozc/catj-session.patch](../tools/mozc/catj-session.patch) | 47 | 95 | 通常欄の判定、履歴取得、予測と手動変換、確定通知、世代と削除を追跡。R01、R05 |
| [tools/mozc/catj-tsf.patch](../tools/mozc/catj-tsf.patch) | 6 | 5 | TIP の依存変更と、スコープ確認から取得権の付与・破棄までの関連処理を確認。R01、R05 |
| [tools/mozc/catj-upgrade-6383-prediction.patch](../tools/mozc/catj-upgrade-6383-prediction.patch) | 260 | 0 | 旧版の履歴を共有スナップショットに置き換える差分とテスト、次段との接続を照合。 |
| [tools/mozc/catj-upgrade-6383-rust.patch](../tools/mozc/catj-upgrade-6383-rust.patch) | 99 | 0 | 文節抽出の Rust 呼び出しと TSF ライブラリ依存への更新を照合。 |
| [tools/mozc/catj-upgrade-6383-scoring.patch](../tools/mozc/catj-upgrade-6383-scoring.patch) | 136 | 0 | 採点条件、予算、加点と表示理由を Rust に移す更新と現行パッチを照合。 |
| [tools/mozc/catj-upgrade-6383-segments.patch](../tools/mozc/catj-upgrade-6383-segments.patch) | 48 | 0 | 文節の全文照合から逐次照合への変更を確認。最終行に差分検査の指摘あり。 |
| [tools/mozc/stage-context-ime.ps1](../tools/mozc/stage-context-ime.ps1) | 10 | 2 | 更新順、辞書だけの分岐、両 TIP ライブラリの配置、コピー前の競合検査を確認。 |
| [tools/mozc/verify-context-ime.ps1](../tools/mozc/verify-context-ime.ps1) | 2 | 0 | TIP 単体テストの終了判定と、MSI の検査で保証する範囲を確認。R02 |
