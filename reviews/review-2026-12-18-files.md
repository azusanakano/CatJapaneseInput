# 全行レビューの確認範囲（2026年12月18日）

[所見と検証結果](review-2026-12-18.md) に対応する、変更前の `60b7a07b379157f6ad84234030627b19555be9cc` の記録です。対象は170ファイル、31,528行です。空行とコメントも数え、再読した分は加算していません。パッチでは差分ファイル自体の行を数えています。変更後の差分と新規ファイルは別に確認しました。

## ルートと旧版の配布・試験（7ファイル、853行）

| パス | 行数 | 既読範囲 | 役割 | 所見・確認点 |
|---|---:|---:|---|---|
| `.gitignore` | 14 | 1–14 | 除外設定 | 一時ビルド、測定結果、Rust 出力、DPAPI 鍵の扱い |
| `README.md` | 338 | 1–338 | 利用・ビルド手順 | 実際の評価・変換と署名時のサイズ制限を追記 |
| `dist/.gitattributes` | 1 | 1 | 配布物の Git 属性 | 署名付きの latest-x64.txt の改行を LF に固定 |
| `dist/CatJapaneseInput-0.1.0/QA/CatJapaneseInput-0.1.0-Clean-Test.wsb` | 18 | 1–18 | 旧版の Sandbox 設定 | ホスト側の固定パス、入出力共有とクリップボード無効化 |
| `dist/CatJapaneseInput-0.1.0/QA/Input/CleanInstallTest.cs` | 306 | 1–306 | 旧版の導入試験 | MSI のハッシュ、導入結果、プロファイル確認と記録先 |
| `dist/CatJapaneseInput-0.1.0/QA/Input/query_profile.cc` | 49 | 1–49 | 旧版のプロファイル照会 | TSF の照会結果と COM の終了処理 |
| `dist/CatJapaneseInput-0.1.0/package-release.ps1` | 127 | 1–127 | 旧版の配布処理 | 署名と検証の終了コード、ZIP とチェックサムの復元 |

## JavaScript ライブラリ（9ファイル、1,290行）

| パス | 行数 | 既読範囲 | 役割 | 所見・確認点 |
|---|---:|---:|---|---|
| `lib/candidate.mjs` | 36 | 1–36 | 候補属性 | 保護属性と部分消費、消費文節数の既定値、特徴長 |
| `lib/context.mjs` | 158 | 1–158 | 文脈抽出 | 行境界、正規化、書記素単位の切り詰め |
| `lib/edit-protocol.mjs` | 231 | 1–231 | 編集プロトコルの試作 | 送信前の複製、失効、再送、終端記録に本文を残さない条件 |
| `lib/evaluate.mjs` | 193 | 1–193 | 候補評価 | 表示と確定の到達可能性、固定文節をまたぐ場合の操作数 |
| `lib/labels.mjs` | 33 | 1–33 | 正解ラベル | 空文字と文節数の不一致を拒否し、予測の正解を区別 |
| `lib/model-features.mjs` | 145 | 1–145 | モデルの特徴量 | 語の長さ、文脈位置、ハッシュの範囲、保護候補の除外 |
| `lib/model.mjs` | 270 | 1–270 | モデルの学習・推論 | 辞書とパラメーターの検査を変換側と共有し、格納順を固定 |
| `lib/product.mjs` | 57 | 1–57 | 製品設定での評価 | 予測・変換の文脈選択、履歴一致加点と昇格の閾値 |
| `lib/ranking.mjs` | 167 | 1–167 | 候補の並べ替え | 最大4文節と各8枠、保護位置と同点時の元順序 |

## Mozc の C++ 接続と追加辞書（25ファイル、3,978行）

| パス | 行数 | 既読範囲 | 役割 | 所見・確認点 |
|---|---:|---:|---|---|
| `native/mozc/BUILD.bazel` | 110 | 1–110 | サーバーの Bazel 定義 | Rust 静的ライブラリ、モデル埋め込み、テストの依存先 |
| `native/mozc/catj_commit_tracker.cc` | 153 | 1–153 | 確定通知の受け渡し | キューと確定内容の所有を分け、通知済みスロットを解放 |
| `native/mozc/catj_commit_tracker.h` | 123 | 1–123 | 確定追跡の宣言 | Protobuf の借用期間とセッションごとの保持範囲 |
| `native/mozc/catj_commit_tracker_test.cc` | 248 | 1–248 | 確定追跡試験 | 逆順通知、重複、失効、複数文節の扱い |
| `native/mozc/catj_context.cc` | 184 | 1–184 | 文脈の C++ 実装 | UTF-16 と UTF-8 の境界、Rust からの結果のコピー |
| `native/mozc/catj_context.h` | 102 | 1–102 | 文脈のデータ定義 | 取得不能と空の区別、左右の文脈と表示文の枠 |
| `native/mozc/catj_context_model.cc` | 203 | 1–203 | モデルの C++ 実装 | 読み込み失敗時の扱いと準備済みデータの寿命 |
| `native/mozc/catj_context_model.h` | 142 | 1–142 | モデルのインターフェース | モード別の学習有無と採点用の引数 |
| `native/mozc/catj_context_model_test.cc` | 311 | 1–311 | ネイティブ版の採点試験 | 形式、辞書、量子化値の異常と JS 版との一致 |
| `native/mozc/catj_context_test.cc` | 216 | 1–216 | 文脈抽出試験 | 改行、サロゲート、長い行、空行の境界 |
| `native/mozc/catj_correction_history.cc` | 132 | 1–132 | 訂正履歴の C++ 実装 | 借用中の格納領域を変更せず、返却値をコピー |
| `native/mozc/catj_correction_history.h` | 88 | 1–88 | 訂正履歴のデータ定義 | 変更前の先頭候補と前後の読みの保持 |
| `native/mozc/catj_correction_history_test.cc` | 239 | 1–239 | 訂正履歴試験 | 誤った文脈への適用、重複、保存形式の検査 |
| `native/mozc/catj_packaged_model.cc` | 57 | 1–57 | 組み込みモデルの読み込み | 辞書の SHA-256 を計算し、ハッシュ失敗時は無効化 |
| `native/mozc/catj_packaged_model.h` | 17 | 1–17 | 組み込みモデルの宣言 | 辞書不一致時の空の戻り値 |
| `native/mozc/catj_rust.cc` | 23 | 1–23 | Rust とのデータ変換 | 文字列を借用する処理と複製する処理の境界 |
| `native/mozc/catj_rust.h` | 53 | 1–53 | Rust との共有型 | バイナリを含む長さ付きの参照と C ABI の対応 |
| `native/mozc/engine/catj_reranker.cc` | 204 | 1–204 | Mozc 候補の並べ替え | 候補参照、訂正と通常昇格の違い、期限再確認 |
| `native/mozc/engine/catj_reranker.h` | 54 | 1–54 | 並べ替えのインターフェース | 適用した訂正と入力中の他文節の受け渡し |
| `native/mozc/engine/catj_reranker_test.cc` | 333 | 1–333 | 並べ替え試験 | 保護枠、同じ読み、部分消費、時間切れ時の候補順 |
| `native/mozc/english-dictionary.tsv` | 263 | 1–263 | 英字辞書 | 読み、品詞 ID、コスト、英字の大文字・小文字 |
| `native/mozc/incident-dictionary.tsv` | 161 | 1–161 | 事件関連語辞書 | 同じ読みの表記違いとコスト |
| `native/mozc/katakana-english-terms-dictionary.tsv` | 208 | 1–208 | カタカナ由来の英語辞書 | 読みと英語表記の組、辞書結合時の列順 |
| `native/mozc/listed-companies-dictionary.tsv` | 336 | 1–336 | 上場企業名辞書 | 略称、読みの揺れと表記の対応 |
| `native/mozc/manga-dictionary.tsv` | 18 | 1–18 | 漫画用語辞書 | 各読み、表記と変換試験の関係 |

## Rust、学習データ、更新ツール（23ファイル、5,910行）

| パス | 行数 | 既読範囲 | 役割 | 所見・確認点 |
|---|---:|---:|---|---|
| `native/mozc/rust/Cargo.lock` | 7 | 1–7 | サーバーの依存固定 | 直接のパッケージのみで外部クレートなし |
| `native/mozc/rust/Cargo.toml` | 12 | 1–12 | サーバーの Cargo 設定 | 静的ライブラリ名とリリース設定 |
| `native/mozc/rust/build.rs` | 37 | 1–37 | Unicode 処理のビルド | ローカルの utf8proc を使い、コンパイル失敗を伝播 |
| `native/mozc/rust/src/context.rs` | 572 | 1–572 | 文脈の抽出・表示 | 左3、右2、表示文2の独立した枠と書記素境界 |
| `native/mozc/rust/src/correction.rs` | 622 | 1–622 | 訂正履歴の照合・記録 | 履歴上限、前後の読み、訂正の優先順位とデコード |
| `native/mozc/rust/src/history.rs` | 616 | 1–616 | 入力履歴の管理 | 32 KiB 制限、読み込みと追記の競合、消去後の再保存防止 |
| `native/mozc/rust/src/lib.rs` | 102 | 1–102 | Rust の公開境界 | 入力バイト列の寿命、C ABI、例外境界 |
| `native/mozc/rust/src/model.rs` | 779 | 1–779 | モデル形式と推論 | v1 と v2 の次元、INT8、無効な尺度と未学習モード |
| `native/mozc/rust/src/rerank.rs` | 476 | 1–476 | 順位決定 | 通常候補の走査上限、昇格差、非有限値や期限切れでの中止 |
| `native/mozc/rust/src/scoring.rs` | 104 | 1–104 | 採点方針 | 履歴の使用条件、再出現加点と時間配分 |
| `native/mozc/rust/src/segments.rs` | 148 | 1–148 | 確定文節の分離 | 読みと表記の範囲を検証し、不完全な確定を除外 |
| `native/mozc/rust/src/tracker.rs` | 291 | 1–291 | 確定待ちキュー | 8枠の周回、通知順、世代の一致と解放 |
| `native/mozc/rust/src/unicode.rs` | 329 | 1–329 | Unicode 変換 | 正規化、長い結合記号列の扱い、バッファ所有者 |
| `native/mozc/rust/src/visible.rs` | 1011 | 1–1011 | 画面上の文脈選択 | 前面ウィンドウ、世代、有効時間と古い非同期応答の棄却 |
| `native/mozc/rust/tip/Cargo.lock` | 7 | 1–7 | 入力 DLL の依存固定 | サーバー側と分離し、外部クレートなし |
| `native/mozc/rust/tip/Cargo.toml` | 16 | 1–16 | 入力 DLL の Cargo 設定 | 静的リンク、32・64 ビット共通のビルド対象 |
| `native/mozc/rust/tip/lib.rs` | 409 | 1–409 | 入力欄とプレビューの状態 | 欄の切り替え、打ち直し、固定長の状態と描画計算 |
| `native/mozc/rust/unicode_tables.c` | 18 | 1–18 | Unicode 属性の C 接続 | 同じコンパイラーでビットフィールドを読み出す |
| `native/mozc/rust/unicode_tables.cmd` | 12 | 1–12 | Unicode ビルドの起動 | x64 ツールの選択とコンパイル結果 |
| `native/mozc/smoke-training-input.jsonl` | 56 | 1–56 | 合成学習データ | 各行の入力、文脈、変換・予測の正解表記 |
| `native/mozc/statistics-dictionary.tsv` | 55 | 1–55 | 統計用語辞書 | 読み、品詞 ID、コスト、表記の5列 |
| `native/mozc/update/Updater.cs` | 230 | 1–230 | Windows 更新クライアント | 署名とハッシュ、版比較、MSI の受信上限を署名側と照合 |
| `native/mozc/update/public-key.xml` | 1 | 1 | 検証用の公開鍵 | 公開部分だけを同梱し、配布済みの署名を照合 |

## Windows 固有の処理（16ファイル、2,607行）

| パス | 行数 | 既読範囲 | 役割 | 所見・確認点 |
|---|---:|---:|---|---|
| `native/mozc/win32/BUILD.bazel` | 83 | 1–83 | Windows の Bazel 定義 | CPU に合う TIP ライブラリの選択と試験対象 |
| `native/mozc/win32/capture_lease.h` | 13 | 1–13 | 文脈取得の許可 | 編集中の所有者だけが世代を設定し、属性に本文を持たせない |
| `native/mozc/win32/caret_context.cc` | 153 | 1–153 | キャレット周辺の取得 | 別 MTA での UI Automation 処理と結果の破棄 |
| `native/mozc/win32/caret_context.h` | 20 | 1–20 | 文脈取得の API | セッションとフォーカス世代に対する予約・破棄・統合 |
| `native/mozc/win32/field_context.h` | 121 | 1–121 | 入力欄の状態 | 文書と欄の識別、打ち直しの開始・失効 |
| `native/mozc/win32/field_context_test.cc` | 135 | 1–135 | 入力欄の試験 | カーソル範囲、UTF-16 の位置、欄の変更と期限 |
| `native/mozc/win32/history_storage.cc` | 232 | 1–232 | 履歴の永続化 | 圧縮と DPAPI、消去マーカー、保留中の保存と復旧 |
| `native/mozc/win32/history_storage.h` | 54 | 1–54 | 履歴ストレージの宣言 | ワーカー終了までのパス寿命とエラー分類 |
| `native/mozc/win32/input_history.cc` | 143 | 1–143 | 履歴の C++ 接続 | Rust 所有の履歴から取得する読み取り専用データの再利用 |
| `native/mozc/win32/input_history.h` | 49 | 1–49 | 履歴の公開 API | 追記、訂正、消去と世代の関係 |
| `native/mozc/win32/input_history_test.cc` | 632 | 1–632 | 履歴の保存・再起動試験 | 旧形式の復元、ロック時の再試行、終了・消去との競合 |
| `native/mozc/win32/tip/catj_context_preview_window.cc` | 179 | 1–179 | 文脈プレビュー描画 | フォーカスを奪わない表示、色、配置と描画資源の解放 |
| `native/mozc/win32/tip/catj_context_preview_window.h` | 36 | 1–36 | プレビューの宣言 | TSF 入力スレッドがウィンドウを所有 |
| `native/mozc/win32/visible_text.cc` | 586 | 1–586 | 可視テキスト取得 | 前面、パスワード、範囲の再検査と COM オブジェクトの解放 |
| `native/mozc/win32/visible_text.h` | 62 | 1–62 | UI Automation との接続 | スレッドをまたいで保持する値とプロバイダーからの再入 |
| `native/mozc/win32/visible_text_test.cc` | 109 | 1–109 | 表示範囲の試験 | 読み取り許可、配列の型、座標、要素数と下限 |

## 過去の調査で作成した実行コード（10ファイル、870行）

| パス | 行数 | 既読範囲 | 役割 | 所見・確認点 |
|---|---:|---:|---|---|
| `reviews/2026-11-17-model-checks.mjs` | 230 | 1–230 | 旧モデル検証 | 過去のモデル比較条件、異常データ、実行先を確認 |
| `reviews/2026-11-17-native-work/build.ps1` | 26 | 1–26 | 旧検証用コンパイル | 固定の作業パスと当時のソース構成に依存 |
| `reviews/2026-11-17-native-work/download-reference.py` | 25 | 1–25 | 旧参照データ取得 | 外部の参照元、保存先、ハッシュの記録 |
| `reviews/2026-11-17-native-work/model-probe.cc` | 95 | 1–95 | 旧採点プローブ | ファイルからモデルを読み、文脈別の採点値を出力 |
| `reviews/2026-11-17-native-work/probe.cc` | 74 | 1–74 | 旧 Unicode プローブ | 文脈抽出と Unicode 処理の入出力 |
| `reviews/2026-11-17-native-work/unicode-check.mjs` | 115 | 1–115 | 旧 Unicode 複合試験 | 参照データとの比較と結果の保存先 |
| `reviews/2026-12-17/model-bench.mjs` | 57 | 1–57 | モデル性能比較 | 実行順の交代と固定した入力での比較 |
| `reviews/2026-12-17/score-bench.cc` | 132 | 1–132 | ネイティブ採点計測 | 対応する Rust ライブラリとモデルを使用 |
| `reviews/reproduce-native-path.mjs` | 44 | 1–44 | 旧パス問題の再現 | Windows の一時プロファイルと起動引数 |
| `reviews/reproduce-review-findings.mjs` | 72 | 1–72 | 旧不具合の再現 | 当時の不具合を期待値にしているため現行の合否から除外 |

## 試験と入力例（30ファイル、3,374行）

| パス | 行数 | 既読範囲 | 役割 | 所見・確認点 |
|---|---:|---:|---|---|
| `test/compare-installed-ime.ps1` | 40 | 1–40 | 新規導入と更新後の比較 | 別ディレクトリの4ファイルの版と SHA-256 を照合 |
| `test/context.test.mjs` | 140 | 1–140 | 文脈抽出の試験 | CRLF、部分サロゲート、書記素、右側と表示文の区別 |
| `test/corrections.test.mjs` | 220 | 1–220 | 訂正学習の試験 | 確定済みだけを学習し、誤った転用と既存の誤りを区別 |
| `test/edit-protocol.test.mjs` | 263 | 1–263 | 編集手順の試験 | 未着、応答消失、順序逆転、期限直前の反映、部分失敗 |
| `test/evaluate.test.mjs` | 265 | 1–265 | 評価の試験 | 候補欠落、分割・複数文節、操作数の上限と辞書の一致 |
| `test/fixtures/.gitattributes` | 2 | 1–2 | 試験データの Git 属性 | 訂正用 JSONL のハッシュが変化しないよう LF を指定 |
| `test/fixtures/candidates.jsonl` | 3 | 1–3 | 候補の例 | 文脈、消費区分、許容表記を持つ入力 |
| `test/fixtures/caret-context-browser.html` | 66 | 1–66 | ブラウザー試験ページ | 返信欄と表示文の位置関係、クエリによる話題変更 |
| `test/fixtures/caret-context-evaluation.jsonl` | 10 | 1–10 | キャレット周辺の評価例 | 左右の文脈と近くの発言で変わる正解 |
| `test/fixtures/corrections.jsonl` | 10 | 1–10 | 訂正学習の例 | 候補選択と打ち直しの学習、異なる文脈での確認 |
| `test/fixtures/mozc-context-smoke.tsv` | 107 | 1–107 | 文脈変換の試験入力 | スナップショットの符号化と順位・出力の期待値 |
| `test/fixtures/mozc-english-conversion.tsv` | 184 | 1–184 | 英字変換の試験入力 | 読みから英字候補が得られるかを検査 |
| `test/fixtures/mozc-incident-conversion.tsv` | 105 | 1–105 | 事件名変換の試験入力 | 固有名詞の読みと期待候補の対応 |
| `test/fixtures/mozc-input-history-smoke.tsv` | 61 | 1–61 | 入力履歴の試験入力 | 確定した入力を使う変換と予測 |
| `test/fixtures/mozc-manga-conversion.tsv` | 78 | 1–78 | 漫画用語の試験入力 | 追加辞書の読みと期待候補 |
| `test/fixtures/mozc-retyped-correction.tsv` | 22 | 1–22 | 打ち直しの試験入力 | 確定通知2回を伴う訂正の再現 |
| `test/fixtures/mozc-statistics-conversion.tsv` | 63 | 1–63 | 統計用語の試験入力 | 専門語の読みと期待表記 |
| `test/fixtures/reported-conversion-errors.jsonl` | 1 | 1 | 報告された変換例 | 正解「意地」と観測結果「維持」を区別 |
| `test/history-bench.test.mjs` | 136 | 1–136 | 履歴計測の結合試験 | 版の識別、測定条件、CSV の異常を個別に検査 |
| `test/history-bench/results_test.cc` | 172 | 1–172 | 履歴計測の C++ 試験 | 未実行状態の矛盾、失敗理由、集計・出力を検査 |
| `test/model.test.mjs` | 164 | 1–164 | モデル試験 | 両モード、量子化、破損モデル、入力中の前後文節 |
| `test/package-release.test.ps1` | 178 | 1–178 | 旧版パッケージ試験 | 署名ツール起動失敗、再実行、置換拒否時の復元 |
| `test/product.test.mjs` | 154 | 1–154 | 製品設定の評価試験 | 32 KiB と結合記号の境界、加点、未学習モード |
| `test/ranking.test.mjs` | 257 | 1–257 | 候補順位試験 | 属性保護、複数文節、同点、非有限値と表示対象 |
| `test/sign-update.test.ps1` | 110 | 1–110 | 更新署名試験 | 一時鍵と MSI 複製で差し替え失敗、サイズ、誤った製品を検査 |
| `test/stage-context-ime.test.ps1` | 135 | 1–135 | Mozc への適用試験 | 辞書のみ、全適用、再適用、ローカル変更保護、旧版の再現 |
| `test/updater.test.ps1` | 26 | 1–26 | 更新クライアント試験の起動 | テスト用コンパイルと配布済みメタデータの照合 |
| `test/updater/UpdaterTests.cs` | 75 | 1–75 | 更新手順のオフライン試験 | 改変、版比較、公開鍵、MSI のハッシュ検査 |
| `test/upgrade-files.test.ps1` | 98 | 1–98 | 展開ファイルの試験 | 一時パッケージセッションで欠損・旧版ファイルを検出 |
| `test/verify-context-ime.test.ps1` | 229 | 1–229 | Windows 検証手順の試験 | 外部ツールを代替し、実 MSI 複製で更新規則の重複や誤設定を検査 |

## 計測・評価ツール（16ファイル、1,740行）

| パス | 行数 | 既読範囲 | 役割 | 所見・確認点 |
|---|---:|---:|---|---|
| `tools/benchmarks/correction/evaluate.mjs` | 222 | 1–222 | 訂正学習の評価 | 操作数の計算と訂正によって悪化した例の分母 |
| `tools/benchmarks/correction/native.mjs` | 98 | 1–98 | 訂正評価のビルド | 隔離した作業用ディレクトリと C++・Rust のリンク |
| `tools/benchmarks/correction/probe.cc` | 163 | 1–163 | 訂正学習のプローブ | 合成プロファイルごとのプロセス分離と学習の再生 |
| `tools/benchmarks/correction/standalone/absl/functional/function_ref.h` | 8 | 1–8 | 単独試験の関数型 | 未使用の採点関数の型だけを代替 |
| `tools/benchmarks/correction/standalone/converter/attribute.h` | 16 | 1–16 | 単独試験の候補属性 | 評価用フラグの範囲と実製品との分離 |
| `tools/benchmarks/correction/standalone/converter/candidate.h` | 15 | 1–15 | 単独試験の候補型 | 候補の読み、表記、コストの受け渡し |
| `tools/benchmarks/correction/standalone/converter/segments.h` | 45 | 1–45 | 単独試験の文節型 | 候補参照と順序変更、文節の保持 |
| `tools/benchmarks/history/benchmark.bazel.txt` | 26 | 1–26 | 履歴計測の Bazel 定義 | 試験専用の依存先と実行対象 |
| `tools/benchmarks/history/build.mjs` | 268 | 1–268 | 履歴計測ビルド | 6ファイルの識別、実際の版、コピー後の再検査 |
| `tools/benchmarks/history/check-results.mjs` | 118 | 1–118 | 履歴計測の再計算 | 測定条件と件数を検査し、時間・理由別件数・割合を再計算 |
| `tools/benchmarks/history/native/engine/catj_bench_trace.h` | 28 | 1–28 | 履歴計測の記録型 | 呼び出し回数、採点経路、所要量の初期値 |
| `tools/benchmarks/history/native/session/catj_bench_html.h` | 69 | 1–69 | 履歴計測の HTML | 指標と環境情報のエスケープ |
| `tools/benchmarks/history/native/session/catj_bench_results.h` | 165 | 1–165 | 履歴計測の分類・集計 | 未採点の状態、0 KiB、重複標本、パーセンタイル |
| `tools/benchmarks/history/native/session/catj_history_bench.cc` | 338 | 1–338 | 履歴計測の実行 | 一時プロファイル、履歴量、予備実行、計測と保存 |
| `tools/evaluate-corrections.mjs` | 64 | 1–64 | 訂正評価 CLI | 操作上限、入力と出力、実行失敗の扱い |
| `tools/evaluate.mjs` | 97 | 1–97 | 候補評価 CLI | モデル入力を共通化し、辞書照合と閾値指定を維持 |

## Mozc の採取処理とパッチ（27ファイル、10,117行）

| パス | 行数 | 既読範囲 | 役割 | 所見・確認点 |
|---|---:|---:|---|---|
| `tools/mozc/.gitattributes` | 1 | 1 | パッチの Git 属性 | 差分の改行を LF に固定 |
| `tools/mozc/capture.mjs` | 260 | 1–260 | Mozc からの候補採取 | 固定版の確認、命令の分離、失敗時の行対応と出力 |
| `tools/mozc/capture.test.mjs` | 170 | 1–170 | 候補採取試験 | 日本語パス、空応答、途中で切れた出力と入力の非表示 |
| `tools/mozc/catj-brand.patch` | 677 | 1–677 | 製品名変更パッチ | 実行名、プロファイル、製品識別子の一貫性 |
| `tools/mozc/catj-context-licenses.patch` | 105 | 1–105 | 同梱ライセンス表示パッチ | utf8proc の表示がクレジットに含まれること |
| `tools/mozc/catj-engine.patch` | 1110 | 1–1110 | エンジン改修パッチ | 採点を許可する条件、期限、候補の適用とプレビュー |
| `tools/mozc/catj-english-dictionary.patch` | 38 | 1–38 | 辞書登録パッチ | 追加 TSV の登録と読みの扱い |
| `tools/mozc/catj-installer.patch` | 266 | 1–266 | インストーラーパッチ | 版付き DLL と更新ツール、更新時のファイル検査と起動順 |
| `tools/mozc/catj-protocol.patch` | 345 | 1–345 | 通信仕様パッチ | 文脈と確定通知、非公開入力時の再送記録の抑止 |
| `tools/mozc/catj-session.patch` | 1212 | 1–1212 | セッション改修パッチ | 履歴への反映、消去、失効とフォーカスの整合性 |
| `tools/mozc/catj-settings.patch` | 194 | 1–194 | 設定画面パッチ | 文脈設定、プレビューの既定値、消去失敗時の扱い |
| `tools/mozc/catj-tsf.patch` | 2809 | 1–2809 | TSF 改修パッチ | 入力スコープ、範囲と選択、機密欄の除外、再入時の失効 |
| `tools/mozc/catj-upgrade-6381.patch` | 409 | 1–409 | 6381 系の更新 | 確定通知の順序管理、終了時の残件、版の更新 |
| `tools/mozc/catj-upgrade-6382-context.patch` | 134 | 1–134 | 6382 系の文脈更新 | 試験時の時間制限の切り替えを呼び出し元から伝播 |
| `tools/mozc/catj-upgrade-6382-review.patch` | 1115 | 1–1115 | 6382 系の見直し | クライアント、セッション、TSF 間の状態と機密区分の同期 |
| `tools/mozc/catj-upgrade-6382.patch` | 135 | 1–135 | 6382 系の更新 | 通常の採点期限と試験専用の時刻を区別 |
| `tools/mozc/catj-upgrade-6383-prediction.patch` | 260 | 1–260 | 6383 系の予測更新 | 履歴の共有と単一候補時の処理省略 |
| `tools/mozc/catj-upgrade-6383-rust.patch` | 99 | 1–99 | 6383 系の Rust 接続 | 確定結果の受け渡しと TIP ライブラリの追加 |
| `tools/mozc/catj-upgrade-6383-scoring.patch` | 136 | 1–136 | 6383 系の採点更新 | 履歴の使用条件、期限、未使用理由を接続 |
| `tools/mozc/catj-upgrade-6383-segments.patch` | 47 | 1–47 | 6383 系の文節更新 | 読みと表記を連結せず残り範囲と照合 |
| `tools/mozc/catj-upgrade-6383-tracker.patch` | 80 | 1–80 | 6383 系の確定追跡更新 | 単一文節の判定と不完全な確定の除外 |
| `tools/mozc/catj-upgrade-6383.patch` | 25 | 1–25 | 6383 系の更新 | 版の切り替えと Windows 側の依存変更 |
| `tools/mozc/catj-upgrade-6384.patch` | 438 | 1–438 | 6384 系の更新 | 履歴一致の表示、非公開欄の検査、版の切り替え |
| `tools/mozc/catj-upgrade-6385.patch` | 13 | 1–13 | 6385 への更新 | 直前の BUILD_OSS 値を前提に版を更新 |
| `tools/mozc/catj-upgrade-6386.patch` | 13 | 1–13 | 6386 への更新 | 差分適用後の版が新規適用時と一致 |
| `tools/mozc/catj-upgrades.txt` | 13 | 1–13 | 旧版パッチ一覧 | 13件の順番、実ファイルとの過不足、逆順からの再適用 |
| `tools/mozc/catj-version.patch` | 13 | 1–13 | 新規適用時の版 | 固定 Mozc から 6386 に変更 |

## モデル変換、適用・配布、学習（7ファイル、789行）

| パス | 行数 | 既読範囲 | 役割 | 所見・確認点 |
|---|---:|---:|---|---|
| `tools/mozc/export-model.mjs` | 42 | 1–42 | モデル変換 CLI | 検査済みの INT8 重みを順番に出力し、再デコードを解消 |
| `tools/mozc/export-model.test.mjs` | 75 | 1–75 | モデル変換試験 | 全7配列と尺度、項目順、2 MiB 境界、ネイティブ採点の一致 |
| `tools/mozc/sign-update.ps1` | 121 | 1–121 | 更新情報の署名 | MSI のサイズ検査と署名済みファイルの差し替え |
| `tools/mozc/stage-context-ime.ps1` | 239 | 1–239 | Mozc ソースへの適用 | 事前検査とローカル変更の保護、反映途中の障害は別途記載 |
| `tools/mozc/verify-context-ime.ps1` | 246 | 1–246 | ビルド・配布検証 | MSI の規則の一意性、版の範囲、新版検出時の停止条件 |
| `tools/samples.mjs` | 17 | 1–17 | 入力例の共通読み込み | 厳密な UTF-8、空行の扱い、失敗した行番号 |
| `tools/train.mjs` | 49 | 1–49 | モデル学習 CLI | 辞書の一致、学習元ハッシュ、既存出力の上書き防止 |
