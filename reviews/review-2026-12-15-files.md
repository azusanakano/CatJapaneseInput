# ファイル別の確認範囲

[全体レビューに戻る](review-2026-12-15-full.md)　対象は CatJapaneseInput の `fda3613` です。

Git 管理下の227ファイルから、展開済みのソース、ビルド定義、差分、試験用 HTML、セッション命令を抽出しました。行範囲は空行・コメントを含む物理行です。範囲は静的な確認対象を示します。実行した試験の範囲は本文の検証記録を参照してください。

| 分類 | ファイル数 | 行数 |
|---|---:|---:|
| Windows と変換エンジン | 33 | 5,364 |
| Mozc 統合とモデルの配布準備 | 18 | 7,232 |
| モデル、順位、評価と編集試作 | 8 | 1,214 |
| 学習・評価とベンチマーク | 18 | 1,729 |
| 自動試験とブラウザ試験用の画面 | 13 | 1,985 |
| Mozc のセッションコマンド | 7 | 620 |
| 過去の検証用ソース | 8 | 681 |
| 旧版同梱の QA と配布・Qt ビルド用ソース | 8 | 1,741 |
| 同梱 utf8proc と保存済みの参照用コピー | 6 | 37,558 |
| **合計** | **119** | **58,124** |

- 生成表2部の34,282行と参照用の C・ヘッダーの重複1,638行を除くと、確認した範囲は22,204行です。ソースとパッチは行番号を追い、所見は処理単位でまとめました。パッチの前後行と削除行も含むため、実装量や実行カバレッジとは区別してください。
- 生成表は保存済みの参照表と全行・全バイトを照合しました。第1段4,352要素、第2段46,336要素、属性8,385件への参照範囲、系列表12,961要素への開始位置、結合用2表各961要素の対応と並びを検査しました。改行を LF にそろえた SHA-256 は [保存済みの記録](2026-11-17-native-work/reference-downloads.json) と6ファイルとも一致しました。上流からの再取得はしていません。
- 旧版の Qt ビルド用 Python 3本は、改行を統一すると固定版 Mozc の `src/build_tools` の内容と一致しました。旧版ディレクトリ内の圧縮済み Qt 本体、バイナリ、ライセンス・通知文、ログ、結果表はコード行数に含めていません。
- 辞書 TSV と JSONL はデータとして別に構造検査しました。セッション命令を含む TSV はコードとして数えています。

## Windows と変換エンジン

基準ディレクトリは `native/mozc/` です。

| ファイル | 確認範囲 | 着眼点と所見 |
|---|---:|---|
| [BUILD.bazel](../native/mozc/BUILD.bazel) | 1–91 | utf8proc の組み込み、ネイティブライブラリと検査用実行ファイルの依存関係 |
| [catj_commit_tracker.cc](../native/mozc/catj_commit_tracker.cc) | 1–74 | 確定 ID と本文照合、先行欠落・順序逆転・重複、世代交代と最大8件 |
| [catj_commit_tracker.h](../native/mozc/catj_commit_tracker.h) | 1–54 | 確定前後の保持データ、世代・フォーカス・直前文節の寿命 |
| [catj_commit_tracker_test.cc](../native/mozc/catj_commit_tracker_test.cc) | 1–72 | 受信順の逆転、失効した通知、上限超過と区切りを検査。単体実行済み |
| [catj_context.cc](../native/mozc/catj_context.cc) | 1–405 | 前後の切断と正規化、未確定文の連結、履歴・小窓の文言。R10 |
| [catj_context.h](../native/mozc/catj_context.h) | 1–76 | 所有文字列と借用ビューの関係、一時オブジェクトからの呼び出し禁止 |
| [catj_context_model.cc](../native/mozc/catj_context_model.cc) | 1–449 | 125–162行の整数加算、246–285行の読込、304行以降の旧行集約と再利用。R08・R12 |
| [catj_context_model.h](../native/mozc/catj_context_model.h) | 1–105 | 3行と7行の寸法、履歴と候補のビューの寿命。準備結果を保持する場合は元文字列も所有 |
| [catj_context_model_test.cc](../native/mozc/catj_context_model_test.cc) | 1–204 | 形式不正、長い履歴、両版・両モードのスコア。Node から検査用バイナリを実行 |
| [catj_context_test.cc](../native/mozc/catj_context_test.cc) | 1–198 | UTF-16 の端、NFC、左右と表示文、文脈の合成と表示。単体実行済み |
| [catj_correction_history.cc](../native/mozc/catj_correction_history.cc) | 1–266 | 92行の片側3文字、144行のキー置換、直列化、打ち直しの照合。R04・R05 |
| [catj_correction_history.h](../native/mozc/catj_correction_history.h) | 1–62 | 保存件数とフィールド上限、読み・前後のアンカー、復元 API |
| [catj_correction_history_test.cc](../native/mozc/catj_correction_history_test.cc) | 1–192 | 同一キーの更新、部分一致、破損、打ち直しの境界。単体実行済み。連続選択は R04 |
| [catj_packaged_model.cc](../native/mozc/catj_packaged_model.cc) | 1–57 | 埋め込みモデル、Windows の SHA-256、辞書が一致しない場合の無効化 |
| [catj_packaged_model.h](../native/mozc/catj_packaged_model.h) | 1–17 | 辞書データを受け取る公開境界と読み取り専用モデルの共有 |
| [engine/catj_reranker.cc](../native/mozc/engine/catj_reranker.cc) | 1–274 | 105–164行の訂正と通常昇格を比較。149行の時刻確認から158行の交換までに正規化が入る。交換直前の再確認を推奨 |
| [engine/catj_reranker.h](../native/mozc/engine/catj_reranker.h) | 1–46 | 比較対象の文節、期限、訂正の候補適格性と採点の呼び出し規約 |
| [engine/catj_reranker_test.cc](../native/mozc/engine/catj_reranker_test.cc) | 1–237 | 文節・属性・期限の境界と候補順。実 Mozc でのテストは未実行 |
| [win32/BUILD.bazel](../native/mozc/win32/BUILD.bazel) | 1–63 | ワーカー、履歴ファイル、フィールド追跡と Windows 依存ライブラリの分離 |
| [win32/capture_lease.h](../native/mozc/win32/capture_lease.h) | 1–13 | ウィンドウプロパティの世代。終了時の解除は R06 |
| [win32/caret_context.cc](../native/mozc/win32/caret_context.cc) | 1–236 | 35–111行の対象照合と統合、160–199行の再取得・失効・有効期限。R06 |
| [win32/caret_context.h](../native/mozc/win32/caret_context.h) | 1–20 | 非同期の予約、破棄、統合を呼ぶ側との契約 |
| [win32/field_context.h](../native/mozc/win32/field_context.h) | 1–192 | 確定文の連続性、UTF-16 範囲、削除と置換、未確定範囲、再入力の追跡 |
| [win32/field_context_test.cc](../native/mozc/win32/field_context_test.cc) | 1–135 | フィールドと位置の不一致、打ち直し、切断。単体実行済み |
| [win32/history_storage.cc](../native/mozc/win32/history_storage.cc) | 1–225 | 83–165行の復元、168–205行の圧縮・暗号化・置換、207行以降の削除マーカー。R01・R03 |
| [win32/history_storage.h](../native/mozc/win32/history_storage.h) | 1–41 | 32 KiB 制限と Snapshot。読取状態を返す型が必要。R01 |
| [win32/input_history.cc](../native/mozc/win32/input_history.cc) | 1–208 | 容量・最初の区切り・削除世代と再試行。起動時だけ読み取りを止めて再現。R01 |
| [win32/input_history.h](../native/mozc/win32/input_history.h) | 1–64 | メンバーの初期化順、同期、停止、世代ごとの状態保持 |
| [win32/input_history_test.cc](../native/mozc/win32/input_history_test.cc) | 1–357 | V1/V2、破損、削除、書込失敗の試験を確認。初回読込の一時失敗を追加したい。R01 |
| [win32/tip/catj_context_preview_window.cc](../native/mozc/win32/tip/catj_context_preview_window.cc) | 1–224 | 小窓のサイズ・描画、モニター作業領域、非アクティブ表示。R10 |
| [win32/tip/catj_context_preview_window.h](../native/mozc/win32/tip/catj_context_preview_window.h) | 1–36 | ウィンドウの寿命と非表示の契約 |
| [win32/visible_text.cc](../native/mozc/win32/visible_text.cc) | 1–625 | UIA の要素・祖先とマスク、表示矩形、本文判定、579–598行の通知登録。R06 |
| [win32/visible_text.h](../native/mozc/win32/visible_text.h) | 1–46 | COM 参照と通知世代、キャレット付き取得結果、失効時のリセット |

## Mozc 統合とモデルの配布準備

基準ディレクトリは `tools/mozc/` です。

| ファイル | 確認範囲 | 着眼点と所見 |
|---|---:|---|
| [capture.mjs](../tools/mozc/capture.mjs) | 1–260 | 要求の対応、応答パース、変換失敗の保持、固定コミット、フラグファイル、後処理 |
| [capture.test.mjs](../tools/mozc/capture.test.mjs) | 1–170 | パース・異常応答の検査。実変換器での Windows 日本語パス試験のみスキップ |
| [catj-brand.patch](../tools/mozc/catj-brand.patch) | 1–677 | 製品名、共存用識別子、インストーラー、バージョン表記の差分。R12 |
| [catj-context-licenses.patch](../tools/mozc/catj-context-licenses.patch) | 1–105 | 固定版インストーラーのクレジット追加。パッチ適用を検証 |
| [catj-engine.patch](../tools/mozc/catj-engine.patch) | 1–1,067 | モデルの所有権、文脈選択、採点の期限、訂正・確定順、テスト。R04・R08・R10 |
| [catj-english-dictionary.patch](../tools/mozc/catj-english-dictionary.patch) | 1–38 | 追加辞書の組み込みと半角の読みを保つ専用印の扱い |
| [catj-protocol.patch](../tools/mozc/catj-protocol.patch) | 1–234 | 一回限りの本文の除去、確定通知の再送抑止、削除の戻り値、設定の既定値。R03 |
| [catj-session.patch](../tools/mozc/catj-session.patch) | 1–1,124 | 変換、予測、確定通知、履歴世代と削除処理。R02・R03・R06・R07 |
| [catj-settings.patch](../tools/mozc/catj-settings.patch) | 1–164 | 設定画面と設定値の往復、インストーラー差分。一括削除の呼び出し元は R03 |
| [catj-tsf.patch](../tools/mozc/catj-tsf.patch) | 1–2,333 | 入力スコープ、事前キーと本処理、前後文の入手、確認通知、コンテキスト切替、取得権の解除。R02・R06・R07 |
| [catj-upgrade-6381.patch](../tools/mozc/catj-upgrade-6381.patch) | 1–409 | 6381 からのセッション、確定追跡、TIP、版番号の更新。逆適用後に再検査 |
| [catj-upgrade-6382-context.patch](../tools/mozc/catj-upgrade-6382-context.patch) | 1–134 | 6382 の期限指定とコンテキスト試験の更新。前段との差分順を検査 |
| [catj-upgrade-6382.patch](../tools/mozc/catj-upgrade-6382.patch) | 1–135 | 6382 の予測試験と期限の指定。新規適用と同じ結果になるか検査 |
| [catj-version.patch](../tools/mozc/catj-version.patch) | 1–13 | OSS ビルド番号6382。再ビルド品の識別にはハッシュも必要 |
| [export-model.mjs](../tools/mozc/export-model.mjs) | 1–42 | 固定ヘッダー、モードビット、尺度、重み順、新規出力 |
| [export-model.test.mjs](../tools/mozc/export-model.test.mjs) | 1–75 | バイナリ形式、両バージョンの JS と C++ のスコアを比較。プローブ指定で成功 |
| [stage-context-ime.ps1](../tools/mozc/stage-context-ime.ps1) | 1–104 | 適用の冪等性、辞書の3形態、上書き範囲、モデル事前検査。R12 |
| [verify-context-ime.ps1](../tools/mozc/verify-context-ime.ps1) | 1–148 | Bazel、Node、TSV 末尾到達、辞書、MSI 照合。試験ターゲットの追加は R12 |

## モデル、順位、評価と編集試作

基準ディレクトリは `lib/` です。

| ファイル | 確認範囲 | 着眼点と所見 |
|---|---:|---|
| [candidate.mjs](../lib/candidate.mjs) | 1–24 | 属性による保護、部分消費と消費文節数、正規化前後の長さ。R09 |
| [context.mjs](../lib/context.mjs) | 1–149 | CRLF・UTF-16 切断、書記素の境界、左右の保持方向、空と取得不能の区別 |
| [edit-protocol.mjs](../lib/edit-protocol.mjs) | 1–224 | 再送、準備・適用・確定、期限と復旧。両端で識別情報が欠落した場合は R11 |
| [evaluate.mjs](../lib/evaluate.mjs) | 1–203 | 26–64行の到達経路、91–101行の指標別 oracle、125–157行の分母。R09・R11 |
| [model-features.mjs](../lib/model-features.mjs) | 1–132 | 読みと候補のハッシュ列、改行をまたがないプール、周辺文節の結合 |
| [model.mjs](../lib/model.mjs) | 1–263 | 正解群、学習モードの判定、乱数、量子化、モデル破損の検査。121行以降は R11 |
| [product.mjs](../lib/product.mjs) | 1–53 | 32 KiB 切断を NFC より前に実施。予測の履歴限定、変換時の優先順、0.15 と 0.25 |
| [ranking.mjs](../lib/ranking.mjs) | 1–166 | ID 重複検査、先頭4文節・通常8枠、保護位置と順位の安定性 |

## 学習・評価とベンチマーク

基準ディレクトリは `tools/` です。

| ファイル | 確認範囲 | 着眼点と所見 |
|---|---:|---|
| [train.mjs](../tools/train.mjs) | 1–49 | 辞書の一致、シードとエポック、学習元のハッシュ、排他出力。R11 |
| [samples.mjs](../tools/samples.mjs) | 1–17 | UTF-8 エラー、空行、JSONL の行番号。全件取得のため大規模化時にメモリを計測 |
| [evaluate.mjs](../tools/evaluate.mjs) | 1–97 | モデルの2 MiB 上限、辞書 SHA-256、しきい値の検査、行番号の伝達 |
| [evaluate-corrections.mjs](../tools/evaluate-corrections.mjs) | 1–64 | 端末表示の分母と JSON 形式、新規ファイルへの排他出力 |
| [benchmarks/correction/evaluate.mjs](../tools/benchmarks/correction/evaluate.mjs) | 1–225 | ラベルの検証、NFC、学習と対照の分類、分母、欠落正解。R04・R05 |
| [benchmarks/correction/native.mjs](../tools/benchmarks/correction/native.mjs) | 1–94 | 一時ビルド、入出力の符号化、返された順列とタイムアウト、後処理 |
| [benchmarks/correction/probe.cc](../tools/benchmarks/correction/probe.cc) | 1–163 | 実際の訂正処理と代替コンテナをつなぐ。製品の TSF や実時間制限を含まない |
| [benchmarks/correction/standalone/absl/functional/function_ref.h](../tools/benchmarks/correction/standalone/absl/functional/function_ref.h) | 1–8 | 未使用の採点引数用に std::function で代替。実際の参照寿命の検査には使えない |
| [benchmarks/correction/standalone/converter/attribute.h](../tools/benchmarks/correction/standalone/converter/attribute.h) | 1–16 | 最小限の候補属性。上流追加時に対象の一致を再確認したい |
| [benchmarks/correction/standalone/converter/candidate.h](../tools/benchmarks/correction/standalone/converter/candidate.h) | 1–15 | 候補の読み、表記、属性、消費数の代替 |
| [benchmarks/correction/standalone/converter/segments.h](../tools/benchmarks/correction/standalone/converter/segments.h) | 1–45 | 文節と候補のコンテナ、交換・参照。実 Mozc の文節再分割を含まない |
| [benchmarks/history/benchmark.bazel.txt](../tools/benchmarks/history/benchmark.bazel.txt) | 1–26 | ベンチ用のビルド規則。拡張子は txt だが挿入する Bazel コードとして確認 |
| [benchmarks/history/build.mjs](../tools/benchmarks/history/build.mjs) | 1–200 | 既知ハッシュ、単一箇所への計測挿入、ツリー隔離と辞書照合。現行の組み合わせを認識 |
| [benchmarks/history/check-results.mjs](../tools/benchmarks/history/check-results.mjs) | 1–115 | 独立した CSV 再集計、順序・欠損、分位点、理由別件数。異なる環境は警告のみ |
| [benchmarks/history/native/engine/catj_bench_trace.h](../tools/benchmarks/history/native/engine/catj_bench_trace.h) | 1–28 | スレッド単位の観測値。キー操作ごとの初期化と記録境界 |
| [benchmarks/history/native/session/catj_bench_html.h](../tools/benchmarks/history/native/session/catj_bench_html.h) | 1–69 | 結果表と棒の共通尺度、メタ情報のエスケープ、少数標本への注記 |
| [benchmarks/history/native/session/catj_bench_results.h](../tools/benchmarks/history/native/session/catj_bench_results.h) | 1–160 | 4順序の割付、正確なバイト長、失敗分類と分位点。人工データで照合 |
| [benchmarks/history/native/session/catj_history_bench.cc](../tools/benchmarks/history/native/session/catj_history_bench.cc) | 1–338 | 隔離プロファイル、初期化順、350 ms の待ち、計測の境界と例外時の出力 |

## 自動試験とブラウザ試験用の画面

基準ディレクトリは `test/` です。

| ファイル | 確認範囲 | 着眼点と所見 |
|---|---:|---|
| [context.test.mjs](../test/context.test.mjs) | 1–100 | 空行・CRLF、代理対、結合文字と右端の切断 |
| [corrections.test.mjs](../test/corrections.test.mjs) | 1–215 | 10組40件の比較、対照群の分母、属性、順序独立性。再訂正の追加は R04・R05 |
| [edit-protocol.test.mjs](../test/edit-protocol.test.mjs) | 1–232 | 確定期限、応答喪失、取消・再送、世代変更と多重実行。R11 |
| [evaluate.test.mjs](../test/evaluate.test.mjs) | 1–192 | 正解の相関、全文の探索、未達の上限、固定・コマンド候補。R09 |
| [fixtures/caret-context-browser.html](../test/fixtures/caret-context-browser.html) | 1–66 | 返信欄の種類、挿入位置、別欄と画面外識別文。スクロール中の試験にも利用可能 |
| [history-bench.test.mjs](../test/history-bench.test.mjs) | 1–120 | コピーの隔離、挿入位置、一致するソース、CSV 異常。適用先を指定して3件実行 |
| [history-bench/results_test.cc](../test/history-bench/results_test.cc) | 1–157 | 人工トレースでの分位点、期限、欠損、重複、HTML エスケープ。34検査成功 |
| [model.test.mjs](../test/model.test.mjs) | 1–135 | 量子化と再読込、両モード、複数正解、右文脈と離れた文節 |
| [package-release.test.ps1](../test/package-release.test.ps1) | 1–178 | 代替署名ツールで5ケースを再実行。チェックサム公開だけの失敗は未検査 |
| [product.test.mjs](../test/product.test.mjs) | 1–139 | 予測時の履歴限定、厳密なしきい値、UTF-8 保持境界、学習と評価の整合 |
| [ranking.test.mjs](../test/ranking.test.mjs) | 1–254 | 保護属性と元順位、部分消費、複数文節、非有限値。妥当な文節またぎは R09 |
| [stage-context-ime.test.ps1](../test/stage-context-ime.test.ps1) | 1–57 | 固定コミットの別コピーに新規・繰り返し・旧版更新を適用。既存の利用者ツリーを変更しない |
| [verify-context-ime.test.ps1](../test/verify-context-ime.test.ps1) | 1–140 | 代替ツールで呼び出し対象、異常終了、プロファイル分離、MSI 検査を確認。R12 |

## Mozc のセッションコマンド

基準ディレクトリは `test/fixtures/` です。

| ファイル | 確認範囲 | 着眼点と所見 |
|---|---:|---|
| [mozc-context-smoke.tsv](../test/fixtures/mozc-context-smoke.tsv) | 1–107 | 前後の文、確定文、表示文、保護欄、設定オフ、Space と変換キー |
| [mozc-english-conversion.tsv](../test/fixtures/mozc-english-conversion.tsv) | 1–184 | 英字・企業名、同音異表記、仮名モードと複合文の確定 |
| [mozc-incident-conversion.tsv](../test/fixtures/mozc-incident-conversion.tsv) | 1–105 | 事件関連の読み、同音候補、全角・半角と選択後の確定 |
| [mozc-input-history-smoke.tsv](../test/fixtures/mozc-input-history-smoke.tsv) | 1–61 | 確定入力の通知、履歴の有無と予測・変換。旧形式通知を含む |
| [mozc-manga-conversion.tsv](../test/fixtures/mozc-manga-conversion.tsv) | 1–78 | 漫画辞書の各仮名モード、文中選択、確定結果 |
| [mozc-retyped-correction.tsv](../test/fixtures/mozc-retyped-correction.tsv) | 1–22 | 打ち直し前後の確定通知と次回の訂正反映 |
| [mozc-statistics-conversion.tsv](../test/fixtures/mozc-statistics-conversion.tsv) | 1–63 | 統計用語の仮名モード、先頭候補と選択確定 |

## 過去の検証用ソース

基準ディレクトリは `reviews/` です。

| ファイル | 確認範囲 | 着眼点と所見 |
|---|---:|---|
| [2026-11-17-model-checks.mjs](../reviews/2026-11-17-model-checks.mjs) | 1–230 | 保護属性、全列挙、CLI 検査。46–51行など旧版の不具合を期待するため現行テストに直接組み込めない |
| [2026-11-17-native-work/build.ps1](../reviews/2026-11-17-native-work/build.ps1) | 1–26 | コンパイラの初期化と試験バイナリの生成場所。再検査は隔離してビルド |
| [2026-11-17-native-work/download-reference.py](../reviews/2026-11-17-native-work/download-reference.py) | 1–25 | 参照データの取得と既存ファイルへの上書き。今回は保存済みのハッシュを照合 |
| [2026-11-17-native-work/model-probe.cc](../reviews/2026-11-17-native-work/model-probe.cc) | 1–95 | 旧モデル検査のコマンドとバイナリ変異。入力形式は試験用の信頼済みデータを想定 |
| [2026-11-17-native-work/probe.cc](../reviews/2026-11-17-native-work/probe.cc) | 1–74 | NFC・読みと書記素の検査。現行のオブジェクトと再リンクして実行 |
| [2026-11-17-native-work/unicode-check.mjs](../reviews/2026-11-17-native-work/unicode-check.mjs) | 1–115 | 参照正規化、書記素境界、ランダム文脈と不正 UTF-8。隔離コピーで実行 |
| [reproduce-native-path.mjs](../reviews/reproduce-native-path.mjs) | 1–44 | 日本語パスの比較、独立プロファイル、終了と後処理。実変換器が必要 |
| [reproduce-review-findings.mjs](../reviews/reproduce-review-findings.mjs) | 1–72 | 古い再現条件と現在の回帰試験を比較。失敗当時の結果を期待する資料 |

## 旧版同梱の QA と配布・Qt ビルド用ソース

基準ディレクトリは `dist/CatJapaneseInput-0.1.0/` です。

| ファイル | 確認範囲 | 着眼点と所見 |
|---|---:|---|
| [CatJapaneseInput-0.1.0-Windows-x64/qt-source/qtbase-6.9.1-mozc.patch](../dist/CatJapaneseInput-0.1.0/CatJapaneseInput-0.1.0-Windows-x64/qt-source/qtbase-6.9.1-mozc.patch) | 1–14 | Qt の ARM 用分岐。build_qt.py の置換処理と対応 |
| [CatJapaneseInput-0.1.0-Windows-x64/qt-source/tools/build_qt.py](../dist/CatJapaneseInput-0.1.0/CatJapaneseInput-0.1.0-Windows-x64/qt-source/tools/build_qt.py) | 1–905 | 160–233行の展開フィルター、372行の共通リストへの追記、667–670行の dryrun で環境全体を表示する点、825–845行のディレクトリ削除に注意。旧版ツールの再利用時は専用の出力先を使い環境表示を絞る |
| [CatJapaneseInput-0.1.0-Windows-x64/qt-source/tools/progress_printer.py](../dist/CatJapaneseInput-0.1.0/CatJapaneseInput-0.1.0-Windows-x64/qt-source/tools/progress_printer.py) | 1–95 | 非端末時の無出力、端末幅、出力間隔と終了時のクリア |
| [CatJapaneseInput-0.1.0-Windows-x64/qt-source/tools/vs_util.py](../dist/CatJapaneseInput-0.1.0/CatJapaneseInput-0.1.0-Windows-x64/qt-source/tools/vs_util.py) | 1–227 | VS 2022 優先の探索、対象アーキテクチャ、vcvarsall 実行と環境継承 |
| [QA/CatJapaneseInput-0.1.0-Clean-Test.wsb](../dist/CatJapaneseInput-0.1.0/QA/CatJapaneseInput-0.1.0-Clean-Test.wsb) | 1–18 | 5・10行のホストパスが固定。入力は読み取り専用、出力先は書き込み可 |
| [QA/Input/CleanInstallTest.cs](../dist/CatJapaneseInput-0.1.0/QA/Input/CleanInstallTest.cs) | 1–306 | 18–22行の旧版識別、既存環境の検出、例外時の後処理。174–186行は検証ボタンを押した時点の状態を確認 |
| [QA/Input/query_profile.cc](../dist/CatJapaneseInput-0.1.0/QA/Input/query_profile.cc) | 1–49 | COM 初期化、明示指定でのプロファイル有効化、取得と解放。別プロセスの検査である点に注意 |
| [package-release.ps1](../dist/CatJapaneseInput-0.1.0/package-release.ps1) | 1–127 | 署名と ZIP 内照合。103–121行の最終チェックサム公開失敗も試験したい |

## 同梱 utf8proc と保存済みの参照用コピー

| ファイル | 確認範囲 | 着眼点と所見 |
|---|---:|---|
| [native/mozc/third_party/utf8proc/utf8proc.c](../native/mozc/third_party/utf8proc/utf8proc.c) | 1–838 | デコード・書記素状態・分解と合成・バッファ管理。正規化の計算量は R08 |
| [native/mozc/third_party/utf8proc/utf8proc.h](../native/mozc/third_party/utf8proc/utf8proc.h) | 1–800 | バージョン、整数型、列挙値、静的リンク、長さ・所有権の API 契約 |
| [native/mozc/third_party/utf8proc/utf8proc_data.c](../native/mozc/third_party/utf8proc/utf8proc_data.c) | 1–17,141 | 生成表。全行比較と6配列の構造検査、Unicode 試験。数値ごとの手作業の意味検証は対象外 |
| [reviews/2026-11-17-native-work/upstream-utf8proc.c](../reviews/2026-11-17-native-work/upstream-utf8proc.c) | 1–838 | 保存済み参照実装。現行の utf8proc.c と全行・バイト一致 |
| [reviews/2026-11-17-native-work/upstream-utf8proc.h](../reviews/2026-11-17-native-work/upstream-utf8proc.h) | 1–800 | 保存済み参照ヘッダー。現行の utf8proc.h と全行・バイト一致 |
| [reviews/2026-11-17-native-work/upstream-utf8proc_data.c](../reviews/2026-11-17-native-work/upstream-utf8proc_data.c) | 1–17,141 | 保存済み生成表。現行の utf8proc_data.c と全行・バイト一致 |
