# ファイル別の確認範囲

[レビュー結果と再現条件](review-2026-12-19.md) に戻る。基準は `53147bfb37b519ccd69857501b1c4590b7624841`。数値はすべて修正前の物理行で、空行・コメントと末尾に改行のない最終行を含む。確認事項には、その後の対応も記載した。

自作コード、試験、設定、配布や計測に使うファイルなど **188ファイル、34,794行** を確認した。各パスに先頭行から最終行までの記録が1件あることと、基準コミットの内容が作業開始時の SHA-256 と一致することをチェックアウト時の改行差を考慮して照合した。

別途、計測手順 [docs/benchmarks/history-evaluation.md](../docs/benchmarks/history-evaluation.md) の変更前の全125行も読み、79行の試行順と計測器の実装を照合した。上記の件数には含めていない。

基準の追跡ファイル321件のうち、残る132件は配布済みのバイナリ・同梱物や旧版の記録など67件、設計・過去の測定資料15件、第三者の utf8proc 4件、過去のレビュー資料・外部データ・ビルド出力46件。これらを自作コードの行数に数えていない。

## 基本設定・配布物の検査・比較データ（9件、1,519行）

| ファイル | 行数 | 確認範囲 | 役割 | 確認した条件・所見 |
|---|---:|---|---|---|
| [`.gitignore`](../.gitignore) | 14 | 1–14 | 除外設定 | 一時出力とDPAPI鍵の除外、未追跡ソースの有無を確認。 |
| [`README.md`](../README.md) | 382 | 1–382 | 利用・ビルド・配布手順 | 単語履歴の上限と復元条件を照合。246–256行で確認対象が6387に固定されていたため、更新情報から版を取得する例に変更。 |
| [`dist/.gitattributes`](../dist/.gitattributes) | 1 | 1–1 | 配布先の改行制御 | 署名対象のLF固定とクライアントの解釈を確認。 |
| [`dist/CatJapaneseInput-0.1.0/QA/CatJapaneseInput-0.1.0-Clean-Test.wsb`](../dist/CatJapaneseInput-0.1.0/QA/CatJapaneseInput-0.1.0-Clean-Test.wsb) | 18 | 1–18 | 旧版のSandbox構成 | 読み取り専用の入力、書き出す結果と固定パスを確認。 |
| [`dist/CatJapaneseInput-0.1.0/QA/Input/CleanInstallTest.cs`](../dist/CatJapaneseInput-0.1.0/QA/Input/CleanInstallTest.cs) | 306 | 1–306 | 旧版の導入試験 | MSI検査、既存製品の検出、手入力と削除処理。旧製品コード専用で実行せず。 |
| [`dist/CatJapaneseInput-0.1.0/QA/Input/query_profile.cc`](../dist/CatJapaneseInput-0.1.0/QA/Input/query_profile.cc) | 49 | 1–49 | 旧版のプロファイル照会 | 引数による切替と読取の区別、COM解放と終了コードを確認。 |
| [`dist/CatJapaneseInput-0.1.0/package-release.ps1`](../dist/CatJapaneseInput-0.1.0/package-release.ps1) | 127 | 1–127 | 旧版のZIP再梱包 | 署名後の再集計と検証、排他、既存ZIPを置換できない場合の復元を確認。 |
| [`dist/latest-x64.txt`](../dist/latest-x64.txt) | 4 | 1–4 | 更新情報 | 4行の構成、署名、版、MSIのSHA-256をオフライン照合。 |
| [`docs/benchmarks/word-memory.json`](../docs/benchmarks/word-memory.json) | 618 | 1–618 | 単語履歴の比較結果 | 本測定と予備測定を区別。100語と50語の合計、辞書・モデルの識別値を照合。 |

## JavaScript ライブラリ（9件、1,296行）

| ファイル | 行数 | 確認範囲 | 役割 | 確認した条件・所見 |
|---|---:|---|---|---|
| [`lib/candidate.mjs`](../lib/candidate.mjs) | 36 | 1–36 | 候補属性・消費範囲の判定 | 保護属性を優先し、消費文節数0を1として扱う。かな統一の前後で128文字を上限とする。 |
| [`lib/context.mjs`](../lib/context.mjs) | 158 | 1–158 | 前後・可視文脈の抽出と読みの統一 | 切断された文脈の扱いと書記素境界をRust側と照合。完全な文字列用のUTF-16検査を分離。 |
| [`lib/edit-protocol.mjs`](../lib/edit-protocol.mjs) | 231 | 1–231 | 編集要求と確認応答の状態遷移 | 世代変更、期限、再送の照合を確認。部分反映・確定例外後は復旧を要求する。 |
| [`lib/evaluate.mjs`](../lib/evaluate.mjs) | 193 | 1–193 | 候補列ごとの到達率と操作数の評価 | 複数文節の消費と固定位置を確認。孤立サロゲート2個を別文節に置くと連結で正解になる例を再現。 |
| [`lib/labels.mjs`](../lib/labels.mjs) | 33 | 1–33 | 全文と文節別の正解ラベルの検証 | 空文字と文節数不一致の既存検査に加え、JSONのエスケープで指定された孤立サロゲートを拒否するよう修正。 |
| [`lib/model-features.mjs`](../lib/model-features.mjs) | 145 | 1–145 | モデルの文脈と文字特徴量の生成 | 左右8文節の合成、長い履歴で古い行を共有する範囲、改行をまたがない文字列集計を確認。 |
| [`lib/model.mjs`](../lib/model.mjs) | 276 | 1–276 | 学習・INT8量子化・モデル読込 | 同じ重みに対する群内勾配計算、学習済みモード、辞書ハッシュ、パラメータ長と並びを確認。 |
| [`lib/product.mjs`](../lib/product.mjs) | 57 | 1–57 | 製品条件による採点と文脈の選択 | 履歴はNFC前のUTF-8末尾32KiB。変換は欄内と他文節優先、予測は履歴だけを使う。 |
| [`lib/ranking.mjs`](../lib/ranking.mjs) | 167 | 1–167 | 候補データ検証と昇格処理 | 4文節・8通常枠と保護位置を確認。候補表記と各読みを結合前に検査するよう修正。 |

## ネイティブ処理と Rust（40件、9,371行）

| ファイル | 行数 | 確認範囲 | 役割 | 確認した条件・所見 |
|---|---:|---|---|---|
| [`native/mozc/BUILD.bazel`](../native/mozc/BUILD.bazel) | 110 | 1–110 | MozcのBazelビルド定義 | Rust静的ライブラリ、テスト別依存、Windows専用埋め込みモデルの公開範囲を照合。 |
| [`native/mozc/catj_commit_tracker.cc`](../native/mozc/catj_commit_tracker.cc) | 193 | 1–193 | セッションごとの確定通知の保管と取り出し | 世代変更時の初期化、欠落枠の解放、コピーしたセッションでの前文節保持を照合。 |
| [`native/mozc/catj_commit_tracker.h`](../native/mozc/catj_commit_tracker.h) | 130 | 1–130 | 確定結果と確定待ちキューのAPI | トークン参照の生存期間と確定文字列・訂正配列・文節配列の所有権移動を確認。 |
| [`native/mozc/catj_commit_tracker_test.cc`](../native/mozc/catj_commit_tracker_test.cc) | 260 | 1–260 | 確定待ちキューのC++テスト | 通知逆転、重複、8枠の周回、途中欠落、埋め込みNUL、複製後の打ち直しを検証する条件を確認。 |
| [`native/mozc/catj_context.cc`](../native/mozc/catj_context.cc) | 184 | 1–184 | 文脈抽出・履歴採点・プレビューのC++実装 | 読み取り結果の所有化、前文不在時の補完、NFC表記の照合と一致加点の経路を確認。 |
| [`native/mozc/catj_context.h`](../native/mozc/catj_context.h) | 102 | 1–102 | 文脈の取得条件と表示API | 履歴の利用判定に文字列を渡さず、抽出結果の一時オブジェクトから参照を返さないことを確認。 |
| [`native/mozc/catj_context_model.cc`](../native/mozc/catj_context_model.cc) | 203 | 1–203 | モデルと準備済み履歴のC++管理 | Rustハンドルの解放、履歴正規化の一回実行、モデル交換時の再準備と特徴量の順序を照合。 |
| [`native/mozc/catj_context_model.h`](../native/mozc/catj_context_model.h) | 147 | 1–147 | モデル・特徴量・履歴スナップショットの宣言 | 3行・7行のモデルサイズ、正規化の制限、共有所有権と遅延初期化の同期を照合。 |
| [`native/mozc/catj_context_model_test.cc`](../native/mozc/catj_context_model_test.cc) | 311 | 1–311 | モデル検証と他実装比較用の実行ファイル | 辞書ハッシュ不一致、壊れた重み、NUL・改行を含む一致判定、長い履歴の比較条件を確認。 |
| [`native/mozc/catj_context_test.cc`](../native/mozc/catj_context_test.cc) | 216 | 1–216 | 文脈抽出とプレビューのC++テスト | 不正UTF-16、書記素の切断、連結時の再正規化、実際の取得文と確定履歴の優先順を確認。 |
| [`native/mozc/catj_correction_history.cc`](../native/mozc/catj_correction_history.cc) | 132 | 1–132 | 訂正履歴のC++アダプター | コールバック中の複製後に配列を更新し、復号失敗時に部分結果を返さないことを確認。 |
| [`native/mozc/catj_correction_history.h`](../native/mozc/catj_correction_history.h) | 88 | 1–88 | 訂正記録・文脈一致・保存形式の宣言 | 打ち直し位置のUTF-16単位、256件・96バイト・72バイトの各上限をRust実装と照合。 |
| [`native/mozc/catj_correction_history_test.cc`](../native/mozc/catj_correction_history_test.cc) | 239 | 1–239 | 訂正履歴のC++テスト | 前後仮名の共有数、訂正の連鎖と取消し、UTF-16境界、破損・重複データの拒否条件を確認。 |
| [`native/mozc/catj_packaged_model.cc`](../native/mozc/catj_packaged_model.cc) | 57 | 1–57 | 組み込みモデルと辞書の照合 | 辞書長のULONG範囲、SHA-256計算失敗時の終了、暗号プロバイダーの解放を確認。 |
| [`native/mozc/catj_packaged_model.h`](../native/mozc/catj_packaged_model.h) | 17 | 1–17 | 組み込みモデル読み込みAPI | 辞書とモデルが不一致の場合の空ポインターと共有所有権を確認。 |
| [`native/mozc/catj_rust.cc`](../native/mozc/catj_rust.cc) | 23 | 1–23 | RustとC++間の訂正・文節変換 | 訂正6項目と文節2項目の並び、および借用データから所有文字列への変換を照合。 |
| [`native/mozc/catj_rust.h`](../native/mozc/catj_rust.h) | 53 | 1–53 | Rustとの共通バイト列・構造体定義 | NULを含む長さ指定のビュー、空データ、標準レイアウトと構造体サイズの検査を確認。 |
| [`native/mozc/engine/catj_reranker.cc`](../native/mozc/engine/catj_reranker.cc) | 258 | 1–258 | 予測補完と文脈・訂正による候補並べ替え | 固定候補を避けた移動、既存候補の属性保持、時間切れ時にRust側の結果を適用しない条件を確認。 |
| [`native/mozc/engine/catj_reranker.h`](../native/mozc/engine/catj_reranker.h) | 61 | 1–61 | 並べ替え・文脈組み立ての公開API | 対象文節数、期限、置換元の位置と比較した文節の戻し方を実装と照合。 |
| [`native/mozc/engine/catj_reranker_test.cc`](../native/mozc/engine/catj_reranker_test.cc) | 385 | 1–385 | 候補並べ替えのC++テスト | 保護された位置、部分入力、比較数上限、時間切れ、完全一致優先と訂正の取消しを確認。 |
| [`native/mozc/rust/Cargo.lock`](../native/mozc/rust/Cargo.lock) | 7 | 1–7 | サーバー用Cargoロックファイル | Cargo生成の書式4でcatj_core 0.1.0のみを固定していることを確認。 |
| [`native/mozc/rust/Cargo.toml`](../native/mozc/rust/Cargo.toml) | 12 | 1–12 | サーバー用Rustクレート設定 | staticlib出力とrelease時のunwind設定がFFIの失敗処理に合うことを確認。 |
| [`native/mozc/rust/build.rs`](../native/mozc/rust/build.rs) | 37 | 1–37 | Unicode処理ライブラリのビルド | MSVCとその他の環境の分岐、変更検出、ツールの終了状態検査、静的リンク先を照合。 |
| [`native/mozc/rust/src/context.rs`](../native/mozc/rust/src/context.rs) | 572 | 1–572 | UTF-16LE文脈の抽出・連結・表示 | 前後の切り出し方向、書記素を保つ128文字上限、正規化後の再制限、プレビュー中のNUL表現を確認。 |
| [`native/mozc/rust/src/correction.rs`](../native/mozc/rust/src/correction.rs) | 622 | 1–622 | 訂正の正規化・文脈照合・保存と復元 | UTF-16の打ち直し位置、読みの一致、1文節だけの変更、正規化後の重複キー拒否を確認。 |
| [`native/mozc/rust/src/history.rs`](../native/mozc/rust/src/history.rs) | 759 | 1–759 | 入力・訂正・単語履歴の非同期保存と復元 | 235–241、292–305、551–568行の復元中の削除を再現。削除した組を統合前に古い履歴から除き、再学習と区別するよう修正。 |
| [`native/mozc/rust/src/lib.rs`](../native/mozc/rust/src/lib.rs) | 103 | 1–103 | RustコアのモジュールとFFI共通型 | 長さゼロのヌルポインター、panicの境界、参照型と所有型の項目順をC++宣言と照合。 |
| [`native/mozc/rust/src/model.rs`](../native/mozc/rust/src/model.rs) | 779 | 1–779 | INT8モデルの読込・特徴量抽出・推論 | ヘッダー、辞書ハッシュ、尺度、整数和の上限、過去行の集約と改行をまたぐ一致の判定を確認。 |
| [`native/mozc/rust/src/rerank.rs`](../native/mozc/rust/src/rerank.rs) | 476 | 1–476 | 候補の適格性・訂正一致・昇格判定 | 保護・部分入力候補の除外、比較8枠・4文節、非有限値と時間切れでの中止を照合。 |
| [`native/mozc/rust/src/scoring.rs`](../native/mozc/rust/src/scoring.rs) | 104 | 1–104 | 履歴の利用条件・採点時間・再出現の加点 | 取得済み文書と学習設定による利用条件、元のバイト数に応じた2〜8ミリ秒の制限を確認。 |
| [`native/mozc/rust/src/segments.rs`](../native/mozc/rust/src/segments.rs) | 148 | 1–148 | 確定トークンからの文節抽出 | 品詞境界を追い、32文節上限と原文全体の一致を満たすまで結果を渡さないことを確認。 |
| [`native/mozc/rust/src/tracker.rs`](../native/mozc/rust/src/tracker.rs) | 291 | 1–291 | 非同期確定通知の順序と世代の管理 | 8枠のビットマスク、世代切替、欠落時の区切り、直前の確定済みIDだけを訂正対象にする条件を確認。 |
| [`native/mozc/rust/src/unicode.rs`](../native/mozc/rust/src/unicode.rs) | 329 | 1–329 | Unicode正規化と読みの仮名変換 | 半角仮名の折り畳み、NFC変換対象の範囲、分解前後の結合文字数と文字列長の上限を確認。 |
| [`native/mozc/rust/src/visible.rs`](../native/mozc/rust/src/visible.rs) | 1011 | 1–1011 | UI Automationの取得要求・再利用・近傍の走査 | セッション・許可・イベント世代、1秒の有効期限、取得中の失効、負座標と表示行2件の上限を確認。 |
| [`native/mozc/rust/src/words.rs`](../native/mozc/rust/src/words.rs) | 490 | 1–490 | 単語履歴の読み別検索・更新・永続化 | 115–142行で子の置換結果が失われ、9件目で保存件数が過大になる。分割結果を伝え、245–255行の全体上限処理も純増時だけに修正。 |
| [`native/mozc/rust/tip/Cargo.lock`](../native/mozc/rust/tip/Cargo.lock) | 7 | 1–7 | TSF用Cargoロックファイル | Cargo生成の書式4でcatj_tip 0.1.0のみを固定していることを確認。 |
| [`native/mozc/rust/tip/Cargo.toml`](../native/mozc/rust/tip/Cargo.toml) | 16 | 1–16 | TSF用Rustクレート設定 | lib.rsを入口に静的ライブラリを作り、開発・配布の双方でpanic時に停止する設定を確認。 |
| [`native/mozc/rust/tip/lib.rs`](../native/mozc/rust/tip/lib.rs) | 409 | 1–409 | TSFの取得量調整・打ち直し判定・プレビュー描画 | 文書と欄の同一性、UTF-8末尾境界、削除と再変換時の位置、画面内への配置と乗算済み色を確認。 |
| [`native/mozc/rust/unicode_tables.c`](../native/mozc/rust/unicode_tables.c) | 18 | 1–18 | utf8procのプロパティ照会用C実装 | 固定バージョンの検査と文字カテゴリ・結合・分解に使う4ビットの対応をRust側と照合。 |
| [`native/mozc/rust/unicode_tables.cmd`](../native/mozc/rust/unicode_tables.cmd) | 12 | 1–12 | MSVC向けUnicode静的ライブラリ作成 | x64環境の選択、OUT_DIRの引用、コンパイルおよびライブラリ化の終了コードの伝達を確認。 |

## Windows 連携・辞書・学習入力（26件、4,145行）

| ファイル | 行数 | 確認範囲 | 役割 | 確認した条件・所見 |
|---|---:|---|---|---|
| [`native/mozc/english-dictionary.tsv`](../native/mozc/english-dictionary.tsv) | 263 | 1–263 | 英字辞書 | 読み・品詞・コストと表記、長音の別読み、英字大小を確認。 |
| [`native/mozc/incident-dictionary.tsv`](../native/mozc/incident-dictionary.tsv) | 161 | 1–161 | 事件関連語辞書 | 同じ読みに複数候補、数字を含む読みと全半角の展開先を確認。 |
| [`native/mozc/installer/SelectInputMethod.cs`](../native/mozc/installer/SelectInputMethod.cs) | 72 | 1–72 | インストール後の入力方式選択 | 既定値の保存、セッション有効化、再試行と非対話時の除外を照合。 |
| [`native/mozc/katakana-english-terms-dictionary.tsv`](../native/mozc/katakana-english-terms-dictionary.tsv) | 208 | 1–208 | カタカナ英語辞書 | 英字辞書と同じ読みでも大文字で始まる別候補として登録。 |
| [`native/mozc/listed-companies-dictionary.tsv`](../native/mozc/listed-companies-dictionary.tsv) | 336 | 1–336 | 社名辞書 | 固有名詞の品詞、略称・異読と空白・記号を含む表記を確認。 |
| [`native/mozc/manga-dictionary.tsv`](../native/mozc/manga-dictionary.tsv) | 18 | 1–18 | 技名辞書 | 読みと候補、テストの指定値、霊剣のコスト差を確認。 |
| [`native/mozc/smoke-training-input.jsonl`](../native/mozc/smoke-training-input.jsonl) | 56 | 1–56 | 合成学習入力 | 前後・欄外・欠測、変換の文節ラベルと予測の許容表記を確認。 |
| [`native/mozc/statistics-dictionary.tsv`](../native/mozc/statistics-dictionary.tsv) | 55 | 1–55 | 統計用語辞書 | 品詞と複数候補のコスト差、仮名読みと変換例を照合。 |
| [`native/mozc/update/Updater.cs`](../native/mozc/update/Updater.cs) | 230 | 1–230 | Windows更新クライアント | 署名・SHA-256と上限、3項目の版比較、更新オフとキャンセル、終了処理を確認。 |
| [`native/mozc/update/public-key.xml`](../native/mozc/update/public-key.xml) | 1 | 1–1 | 検証用公開鍵 | クライアントのリソース名と既存の署名を確認。 |
| [`native/mozc/win32/BUILD.bazel`](../native/mozc/win32/BUILD.bazel) | 83 | 1–83 | Windows用Bazel定義 | x86/x64のTIPライブラリ選択と履歴・表示試験のリンク対象を照合。 |
| [`native/mozc/win32/capture_lease.h`](../native/mozc/win32/capture_lease.h) | 13 | 1–13 | 取得許可の識別子 | ウィンドウ属性に世代だけを渡す境界を確認。 |
| [`native/mozc/win32/caret_context.cc`](../native/mozc/win32/caret_context.cc) | 153 | 1–153 | 非同期UI Automation呼び出し | 対象の世代と前景、保護属性、COMスレッド、取り込み直前の許可を照合。 |
| [`native/mozc/win32/caret_context.h`](../native/mozc/win32/caret_context.h) | 20 | 1–20 | 取得要求API | セッション単位の要求・破棄・統合と引数の所有者を確認。 |
| [`native/mozc/win32/field_context.h`](../native/mozc/win32/field_context.h) | 121 | 1–121 | TSFとRustの状態共有 | 構造体幅、UTF-16位置とバイト数、文書・欄の同一性を確認。 |
| [`native/mozc/win32/field_context_test.cc`](../native/mozc/win32/field_context_test.cc) | 135 | 1–135 | 入力欄の試験 | 遅延境界、UTF-8の切れ目、選択・削除・移動後の打ち直し判定を照合。 |
| [`native/mozc/win32/history_storage.cc`](../native/mozc/win32/history_storage.cc) | 238 | 1–238 | Windows履歴ストレージ | 圧縮・暗号化、読み取り再試行、削除マーカーと次世代ファイルの順序を追跡。 |
| [`native/mozc/win32/history_storage.h`](../native/mozc/win32/history_storage.h) | 54 | 1–54 | 履歴ストレージの宣言 | Rust側の状態コードとコールバック配置、終了待ちまでのパス保持を確認。 |
| [`native/mozc/win32/input_history.cc`](../native/mozc/win32/input_history.cc) | 197 | 1–197 | 履歴のC++アダプター | 2種類の消去世代と共有スナップショット、単語削除・学習経路を追跡。 |
| [`native/mozc/win32/input_history.h`](../native/mozc/win32/input_history.h) | 58 | 1–58 | 入力履歴の公開API | 所有者ごとのワーカーと世代付き確定、削除時の戻り値を照合。 |
| [`native/mozc/win32/input_history_test.cc`](../native/mozc/win32/input_history_test.cc) | 701 | 1–701 | Windows履歴試験 | 復旧・終了・破損・暗号化・世代切替を確認。初回読み込み中に個別削除して再起動する回帰試験を追加。 |
| [`native/mozc/win32/tip/catj_context_preview_window.cc`](../native/mozc/win32/tip/catj_context_preview_window.cc) | 179 | 1–179 | 文脈小窓の描画 | DPI・高コントラスト対応、非アクティブ表示とGDI資源の解放を確認。 |
| [`native/mozc/win32/tip/catj_context_preview_window.h`](../native/mozc/win32/tip/catj_context_preview_window.h) | 36 | 1–36 | 文脈小窓の宣言 | コピー禁止とデストラクターによる非表示を確認。 |
| [`native/mozc/win32/visible_text.cc`](../native/mozc/win32/visible_text.cc) | 586 | 1–586 | UI Automationの本文取得 | フォーカス、対象PID、パスワード・非表示・重なり除外と購読失敗時の解除を確認。 |
| [`native/mozc/win32/visible_text.h`](../native/mozc/win32/visible_text.h) | 62 | 1–62 | 本文取得の境界 | 世代照合とフォーカス確認の再入、COMポインターの寿命を確認。 |
| [`native/mozc/win32/visible_text_test.cc`](../native/mozc/win32/visible_text_test.cc) | 109 | 1–109 | 表示文取得試験 | 取得許可の失効、不正なSAFEARRAY、座標の端数処理を照合。 |

## 過去の調査用コード（10件、870行）

| ファイル | 行数 | 確認範囲 | 役割 | 確認した条件・所見 |
|---|---:|---|---|---|
| [`reviews/2026-11-17-model-checks.mjs`](../reviews/2026-11-17-model-checks.mjs) | 230 | 1–230 | 旧版のモデル再現試験 | 過去の矛盾ラベルや部分消費の不具合を期待するため現行の合否に用いず。 |
| [`reviews/2026-11-17-native-work/build.ps1`](../reviews/2026-11-17-native-work/build.ps1) | 26 | 1–26 | 旧版の調査ビルド | 固定パス、旧C++構成と既存出力の上書き経路を確認。 |
| [`reviews/2026-11-17-native-work/download-reference.py`](../reviews/2026-11-17-native-work/download-reference.py) | 25 | 1–25 | 外部参照データ取得 | 取得元、SHA-256と出力先を確認。実行せず。 |
| [`reviews/2026-11-17-native-work/model-probe.cc`](../reviews/2026-11-17-native-work/model-probe.cc) | 95 | 1–95 | 旧モデル調査用プローブ | 入力フィールド、モデルの改変と再読込、旧API依存を確認。 |
| [`reviews/2026-11-17-native-work/probe.cc`](../reviews/2026-11-17-native-work/probe.cc) | 74 | 1–74 | 旧文脈調査用プローブ | 16進入力と文字境界・正規化の比較結果を確認。 |
| [`reviews/2026-11-17-native-work/unicode-check.mjs`](../reviews/2026-11-17-native-work/unicode-check.mjs) | 115 | 1–115 | Unicode適合性調査 | 分解・再合成と境界、乱数固定と旧プローブ依存を確認。 |
| [`reviews/2026-12-17/model-bench.mjs`](../reviews/2026-12-17/model-bench.mjs) | 57 | 1–57 | 学習と評価の時間測定 | 実行順を反転し、測定前後の結果ハッシュを照合する手順を確認。 |
| [`reviews/2026-12-17/score-bench.cc`](../reviews/2026-12-17/score-bench.cc) | 132 | 1–132 | 候補採点時間測定 | 空・短文・32 KiBの比較、ウォームアップ除外と検査値を確認。 |
| [`reviews/reproduce-native-path.mjs`](../reviews/reproduce-native-path.mjs) | 44 | 1–44 | 日本語パスの旧再現試験 | プロファイル分離、標準出力のUTF-8判定と後始末を確認。 |
| [`reviews/reproduce-review-findings.mjs`](../reviews/reproduce-review-findings.mjs) | 72 | 1–72 | 編集・採点の旧再現試験 | 修正前の期限切れ・保護候補の期待値を確認。現行の合否に用いず。 |

## 試験・入力データ（33件、3,785行）

| ファイル | 行数 | 確認範囲 | 役割 | 確認した条件・所見 |
|---|---:|---|---|---|
| [`test/compare-installed-ime.ps1`](../test/compare-installed-ime.ps1) | 40 | 1–40 | 導入ファイルの比較 | 新規・更新の対象を分離し、版に応じた名前とハッシュを照合。 |
| [`test/context.test.mjs`](../test/context.test.mjs) | 140 | 1–140 | 文脈抽出と読みの単体試験 | CRLF・ZWJ・国旗・結合文字、右端と可視範囲上限、NFCで伸びる文字の期待値を確認。 |
| [`test/corrections.test.mjs`](../test/corrections.test.mjs) | 220 | 1–220 | 訂正学習の固定候補試験 | 確認の有無、表記の正規化、対照群の分母、選び直しと再入力、プロファイルの分離を確認。 |
| [`test/edit-protocol.test.mjs`](../test/edit-protocol.test.mjs) | 263 | 1–263 | 編集要求の障害注入試験 | 遅着・再送と多重確定防止、世代変更、Apply完了時刻119・120・121msの境界を確認。 |
| [`test/evaluate.test.mjs`](../test/evaluate.test.mjs) | 265 | 1–265 | 候補評価と正解到達性の試験 | 全経路列挙による操作数照合、空の後続候補、文節またぎ、固定・部分消費を確認。 |
| [`test/fixtures/.gitattributes`](../test/fixtures/.gitattributes) | 2 | 1–2 | 試験入力の改行制御 | 訂正評価で使う原本のバイト列をLFで固定。 |
| [`test/fixtures/candidates.jsonl`](../test/fixtures/candidates.jsonl) | 3 | 1–3 | 手製の順位評価入力 | 回答と解凍の文脈差、橋と箸の文節ラベルを確認。 |
| [`test/fixtures/caret-context-browser.html`](../test/fixtures/caret-context-browser.html) | 66 | 1–66 | ブラウザー入力例 | 通常・パスワード・編集可能領域の区別、欄外とキャレットの位置を確認。 |
| [`test/fixtures/caret-context-evaluation.jsonl`](../test/fixtures/caret-context-evaluation.jsonl) | 10 | 1–10 | 文脈の評価入力 | 左右・表示文の競合、未取得と空の区別、比較対照を確認。 |
| [`test/fixtures/corrections.jsonl`](../test/fixtures/corrections.jsonl) | 10 | 1–10 | 訂正評価入力 | 選び直しと打ち直し、近接・別文脈・候補欠落の期待値を確認。 |
| [`test/fixtures/mozc-context-smoke.tsv`](../test/fixtures/mozc-context-smoke.tsv) | 107 | 1–107 | 文脈の変換試験 | クリップ・空欄・未取得と保護モード、Spaceと変換キーを照合。 |
| [`test/fixtures/mozc-english-conversion.tsv`](../test/fixtures/mozc-english-conversion.tsv) | 184 | 1–184 | 英字の変換試験 | ひらがな・全角・半角、英字社名と同音語の候補選択を確認。 |
| [`test/fixtures/mozc-incident-conversion.tsv`](../test/fixtures/mozc-incident-conversion.tsv) | 105 | 1–105 | 事件関連語の変換試験 | 略称、同音語、数字を含む語と全半角入力を確認。 |
| [`test/fixtures/mozc-input-history-smoke.tsv`](../test/fixtures/mozc-input-history-smoke.tsv) | 61 | 1–61 | 履歴による順位試験 | 空履歴、削除、古い行の影響と入力欄優先条件を照合。 |
| [`test/fixtures/mozc-manga-conversion.tsv`](../test/fixtures/mozc-manga-conversion.tsv) | 78 | 1–78 | 技名の変換試験 | 3種の入力モードと助詞を含む確定結果を確認。 |
| [`test/fixtures/mozc-retyped-correction.tsv`](../test/fixtures/mozc-retyped-correction.tsv) | 22 | 1–22 | 打ち直しの試験 | 2回の確定番号と置換位置、かなの再入力後の先頭候補を確認。 |
| [`test/fixtures/mozc-statistics-conversion.tsv`](../test/fixtures/mozc-statistics-conversion.tsv) | 63 | 1–63 | 統計用語の変換試験 | 全半角、長い複合語、候補の選択・確定を確認。 |
| [`test/fixtures/mozc-word-memory.tsv`](../test/fixtures/mozc-word-memory.tsv) | 27 | 1–27 | 単語予測試験 | 設定オフ、読取専用、予測履歴消去後の候補を照合。 |
| [`test/fixtures/reported-conversion-errors.jsonl`](../test/fixtures/reported-conversion-errors.jsonl) | 1 | 1–1 | 誤変換の再現入力 | 報告時の観測表記と正解ラベルを区別。 |
| [`test/history-bench.test.mjs`](../test/history-bench.test.mjs) | 194 | 1–194 | 履歴計測ツールとCSVの試験 | 測定計画・集計値の破損を検出。作業ツリーを指定すると改変前後のコピーを検査する。 |
| [`test/history-bench/results_test.cc`](../test/history-bench/results_test.cc) | 191 | 1–191 | 履歴計測の分岐・集計の合成試験 | 期限切れ、競合、未進入、分位数、重複を確認。標準設定と奇数サイクルで読みごとの先行回数を検査。 |
| [`test/installed-input-method.test.ps1`](../test/installed-input-method.test.ps1) | 68 | 1–68 | 実機の入力状態照会 | Windows上書き・既定・使用中の照合。実機の変更を伴う前提があるため読解のみ。 |
| [`test/model.test.mjs`](../test/model.test.mjs) | 164 | 1–164 | 学習・推論の整合性試験 | 特徴量の順序と辞書の整合、正解配列の型・空要素を確認。学習・評価とも不正なUTF-16を拒否する試験を追加。 |
| [`test/package-release.test.ps1`](../test/package-release.test.ps1) | 178 | 1–178 | 旧版の梱包試験 | ダミー署名、署名失敗・再梱包・ZIPロック時の復旧を確認。 |
| [`test/product.test.mjs`](../test/product.test.mjs) | 154 | 1–154 | 製品相当モードの試験 | 通常採点と履歴加点、UTF-8境界、連続結合記号、CLIでの学習と評価の一致を確認。 |
| [`test/ranking.test.mjs`](../test/ranking.test.mjs) | 257 | 1–257 | 候補スロットと判定閾値の試験 | 保護属性、非有限値、重複IDを確認。2文節に分断した文字の拒否と、完全な「𠮷野」の正解判定を追加。 |
| [`test/select-input-method.test.ps1`](../test/select-input-method.test.ps1) | 38 | 1–38 | 入力方式選択の試験 | 実際の入力方式を変更せず、保存拒否と有効化結果を照合。 |
| [`test/sign-update.test.ps1`](../test/sign-update.test.ps1) | 130 | 1–130 | 署名の試験 | 一時鍵とコピー、バイト上限と置換失敗時に既存ファイルを保つ条件を確認。 |
| [`test/stage-context-ime.test.ps1`](../test/stage-context-ime.test.ps1) | 145 | 1–145 | Mozcへの適用試験 | 一時チェックアウト、旧版各段階からの復帰、再適用と部分反映を確認。 |
| [`test/updater.test.ps1`](../test/updater.test.ps1) | 30 | 1–30 | 更新試験の実行 | オフライン試験用のエントリーポイントと一時出力の削除を確認。 |
| [`test/updater/UpdaterTests.cs`](../test/updater/UpdaterTests.cs) | 82 | 1–82 | 更新クライアントの試験 | 署名済み不正入力、旧版との比較、MSI内容変更時の拒否を確認。 |
| [`test/upgrade-files.test.ps1`](../test/upgrade-files.test.ps1) | 98 | 1–98 | 展開済みファイルの試験 | 隔離したMSIセッションで対象8ファイルの欠落・版違いを照合。 |
| [`test/verify-context-ime.test.ps1`](../test/verify-context-ime.test.ps1) | 389 | 1–389 | Windows検証手順の試験 | MSI内の条件変更と失敗伝播を確認。別の配布処理との競合と更新情報の読み取りロックを模擬し、同じ版で再試行。 |

## ビルド・配布・学習・計測ツール（32件、3,757行）

| ファイル | 行数 | 確認範囲 | 役割 | 確認した条件・所見 |
|---|---:|---|---|---|
| [`tools/benchmarks/correction/evaluate.mjs`](../tools/benchmarks/correction/evaluate.mjs) | 222 | 1–222 | 訂正評価データの検証と集計 | NFC重複と誤学習率の分母を確認。正答は全文、順位は文節単体で測る。 |
| [`tools/benchmarks/correction/native.mjs`](../tools/benchmarks/correction/native.mjs) | 98 | 1–98 | 訂正再現用バイナリのビルドと呼出し | 一時領域に専用入力を渡し、候補の順列と元順を検査後、例外時にも一時領域を削除。 |
| [`tools/benchmarks/correction/probe.cc`](../tools/benchmarks/correction/probe.cc) | 163 | 1–163 | 訂正履歴のネイティブ再現 | 確定確認・記録・再読込を経て学習前後のコピーを比較。実プロファイルを参照しない。 |
| [`tools/benchmarks/correction/standalone/absl/functional/function_ref.h`](../tools/benchmarks/correction/standalone/absl/functional/function_ref.h) | 8 | 1–8 | 単体ビルド用の関数型定義 | 未使用のモデル採点関数の型に限定し、標準ライブラリに置き換える。 |
| [`tools/benchmarks/correction/standalone/converter/attribute.h`](../tools/benchmarks/correction/standalone/converter/attribute.h) | 19 | 1–19 | 単体ビルド用の候補属性 | 製品の属性番号を転送せず、保護・部分消費などを名前で区別する。 |
| [`tools/benchmarks/correction/standalone/converter/candidate.h`](../tools/benchmarks/correction/standalone/converter/candidate.h) | 16 | 1–16 | 単体ビルド用の候補データ型 | 候補のキーと値、元位置を持つコスト、未設定時の実効消費文節数1を確認。 |
| [`tools/benchmarks/correction/standalone/converter/segments.h`](../tools/benchmarks/correction/standalone/converter/segments.h) | 46 | 1–46 | 単体ビルド用の文節コンテナ | 文節参照を維持するdeque、添字検査付き候補参照と交換を確認。 |
| [`tools/benchmarks/history/benchmark.bazel.txt`](../tools/benchmarks/history/benchmark.bazel.txt) | 26 | 1–26 | 履歴計測のBazelターゲット | Windows限定・テスト専用の実行ファイルとサーバー、辞書、計測ヘッダーの依存を確認。 |
| [`tools/benchmarks/history/build.mjs`](../tools/benchmarks/history/build.mjs) | 293 | 1–293 | 履歴計測用ステージの識別とビルド | 6ファイルの版照合、独立コピーへの一意の計測挿入、Rustライブラリと生成辞書のハッシュを確認。 |
| [`tools/benchmarks/history/check-results.mjs`](../tools/benchmarks/history/check-results.mjs) | 162 | 1–162 | 履歴計測結果の独立再計算 | 測定計画と件数、重複、各理由のフラグ、分位数と割合を再検査。語ごとの先行順は未照合。 |
| [`tools/benchmarks/history/native/engine/catj_bench_trace.h`](../tools/benchmarks/history/native/engine/catj_bench_trace.h) | 28 | 1–28 | 履歴計測のイベント状態 | スレッド単位の件数・時刻予算・結果だけを保持し、候補や履歴の本文を保持しない。 |
| [`tools/benchmarks/history/native/session/catj_bench_html.h`](../tools/benchmarks/history/native/session/catj_bench_html.h) | 69 | 1–69 | 履歴計測のHTML報告 | p95の共通尺度、理由別の失敗件数、少標本の注意、条件文字列のHTMLエスケープを確認。 |
| [`tools/benchmarks/history/native/session/catj_bench_results.h`](../tools/benchmarks/history/native/session/catj_bench_results.h) | 169 | 1–169 | 履歴負荷の生成・分類・CSV集計 | 8 KiB刻みの末尾一致、期限切れ優先、重複検査、分位数を確認。読み順と先行モードを決める関数を追加。 |
| [`tools/benchmarks/history/native/session/catj_history_bench.cc`](../tools/benchmarks/history/native/session/catj_history_bench.cc) | 338 | 1–338 | Windows上の履歴容量別キー応答計測 | 254–256行で読みごとの先行回数が32対0または0対32になる。測定順を共通関数に移し、実測で各16回を確認。 |
| [`tools/benchmarks/words/compare.mjs`](../tools/benchmarks/words/compare.mjs) | 125 | 1–125 | 単語履歴の導入前後比較 | 交互に起動する順序、語と確定成功集合の一致、集計の分母、末尾の対語成績を確認。 |
| [`tools/benchmarks/words/holdout.tsv`](../tools/benchmarks/words/holdout.tsv) | 50 | 1–50 | 単語履歴の追加評価50語 | 全行のローマ字・短縮形・かな・正解表記を確認。短縮形が各ローマ字の接頭辞である。 |
| [`tools/benchmarks/words/lookup.rs`](../tools/benchmarks/words/lookup.rs) | 49 | 1–49 | 単語トライ木の検索時間計測 | 固定5文字の合成かな、2・4・5文字の読み、10万回の計時と分位点の添字を確認。 |
| [`tools/benchmarks/words/target.bazel.txt`](../tools/benchmarks/words/target.bazel.txt) | 19 | 1–19 | 単語履歴計測のBazelターゲット | Windows限定・テスト専用でセッションとOSS辞書の依存を確認。 |
| [`tools/benchmarks/words/words.tsv`](../tools/benchmarks/words/words.tsv) | 100 | 1–100 | 単語履歴の調整用100語 | 全行のローマ字・短縮形・かな・正解表記を確認。小書き文字も1文字とする区切りを確認。 |
| [`tools/benchmarks/words/words_bench.cc`](../tools/benchmarks/words/words_bench.cc) | 230 | 1–230 | 単語履歴の実セッション測定 | 確定IDによる確認、語の読みと途中入力のチェック、各段階のウォームアップ除外を確認。 |
| [`tools/evaluate-corrections.mjs`](../tools/evaluate-corrections.mjs) | 64 | 1–64 | 訂正学習評価のCLI | 操作上限をビルド前に検査し、出力先を排他的に新規作成。入力ハッシュと実行環境を記録。 |
| [`tools/evaluate.mjs`](../tools/evaluate.mjs) | 74 | 1–74 | 固定候補評価のCLI | モデル指定と閾値の検査、行番号を含むエラー処理、製品評価と診断用設定の分離を確認。 |
| [`tools/model-file.mjs`](../tools/model-file.mjs) | 28 | 1–28 | モデルJSONの上限付き読込 | 2MiB丁度と1バイト超過の区別、不正UTF-8の拒否、例外時のファイル解放を確認。 |
| [`tools/mozc/capture.mjs`](../tools/mozc/capture.mjs) | 260 | 1–260 | 固定版Mozcの候補採取 | 読みの制御文字拒否、候補件数・メタ候補の分離、採取失敗の維持、一時プロファイル削除を確認。 |
| [`tools/mozc/capture.test.mjs`](../tools/mozc/capture.test.mjs) | 170 | 1–170 | 候補採取の構文・経路試験 | 出力の途中欠損、全消費と不明の判定、日本語を含むWindowsパスの条件付き試験を確認。 |
| [`tools/mozc/export-model.mjs`](../tools/mozc/export-model.mjs) | 39 | 1–39 | ネイティブ用モデル変換 | 固定ヘッダー、辞書SHA-256、学習モード、リトルエンディアンのスケールと重み順を確認。 |
| [`tools/mozc/export-model.test.mjs`](../tools/mozc/export-model.test.mjs) | 125 | 1–125 | モデル変換と推論一致の試験 | 符号付きINT8のバイト順、読込上限、失敗時の本文非表示と条件付きネイティブ得点照合を確認。 |
| [`tools/mozc/sign-update.ps1`](../tools/mozc/sign-update.ps1) | 137 | 1–137 | 更新情報の署名 | 鍵ペア、配布上限、MSIの版と製品、署名検証後の差し替えを追跡。 |
| [`tools/mozc/stage-context-ime.ps1`](../tools/mozc/stage-context-ime.ps1) | 245 | 1–245 | Mozc用のソース準備 | パッチの順序と全検査後の反映、出所の識別とコピー失敗時の挙動を確認。 |
| [`tools/mozc/verify-context-ime.ps1`](../tools/mozc/verify-context-ime.ps1) | 319 | 1–319 | 結合試験と配布準備 | 154–155行の更新情報差し替え失敗で新版フォルダーが残存。公開直前に排他制御し、失敗時に今回分だけを戻すよう修正。 |
| [`tools/samples.mjs`](../tools/samples.mjs) | 17 | 1–17 | 学習・評価用JSONL読込 | 不正UTF-8を拒否し空行を除外。JSONのエスケープでできた不正UTF-16は後段の検査に依存する。 |
| [`tools/train.mjs`](../tools/train.mjs) | 49 | 1–49 | 固定候補学習のCLI | 行ごとの辞書ハッシュ検査、元データのSHA-256保存、モデルファイルの上書き防止を確認。 |

## Mozc へのパッチと適用順（29件、10,051行）

| ファイル | 行数 | 確認範囲 | 役割 | 確認した条件・所見 |
|---|---:|---|---|---|
| [`tools/mozc/.gitattributes`](../tools/mozc/.gitattributes) | 1 | 1–1 | パッチの改行指定 | *.patch のみ LF 固定。適用用差分の改行変換を防ぐ。 |
| [`tools/mozc/catj-brand.patch`](../tools/mozc/catj-brand.patch) | 677 | 1–677 | Windows 製品識別と MSI 名の切替 | CLSID・プロファイル GUID・IPC・サービス名・実行名の対応を照合。TIP のファイル名は後続の installer 差分で版付きになる。 |
| [`tools/mozc/catj-context-licenses.patch`](../tools/mozc/catj-context-licenses.patch) | 105 | 1–105 | utf8proc と Unicode のクレジット | 両ライセンスを追加。19行の二重エスケープにより著作権記号が「&amp;copy;」という文字列で表示される。 |
| [`tools/mozc/catj-engine.patch`](../tools/mozc/catj-engine.patch) | 1130 | 1–1130 | 文脈・入力履歴・訂正による変換と予測の順位調整 | 採点期限、履歴の優先順、明示選択と部分確定を確認。531–542 行と 555–566 行で予測語の許可条件が重複。文書改訂時のリセットと前語の扱いに差がある。 |
| [`tools/mozc/catj-english-dictionary.patch`](../tools/mozc/catj-english-dictionary.patch) | 38 | 1–38 | 追加英語辞書の取り込み | 6 列目の CATJ_LITERAL_READING に限定して半角濁点付き読みを保持し、値の正規化は維持。 |
| [`tools/mozc/catj-input-method.patch`](../tools/mozc/catj-input-method.patch) | 85 | 1–85 | MSI からインストール時の入力方式を選択 | 新規インストールとメジャー更新の新側のみ EnableTipProfile と SelectCatjInputMethod を実行。修復・削除は対象外。 |
| [`tools/mozc/catj-installer.patch`](../tools/mozc/catj-installer.patch) | 266 | 1–266 | 更新ツール組み込みと Windows 更新処理 | 版付き TIP・更新ツール、再起動抑止前のファイル版照合、InstallFinalize 後のサーバー再起動条件を確認。 |
| [`tools/mozc/catj-protocol.patch`](../tools/mozc/catj-protocol.patch) | 345 | 1–345 | 文脈・確定通知用 IPC と再送制御 | 私用入力の履歴破棄、確定通知の再送禁止、単発データの除去、履歴削除応答の成功判定を確認。 |
| [`tools/mozc/catj-session.patch`](../tools/mozc/catj-session.patch) | 1272 | 1–1272 | 入力欄の確認・確定通知・履歴と予測の連携 | 私用入力への移行と履歴消去を確認。135–137 行は文書改訂を参照せず、同じ入力欄の外部編集後も以前の前語で予測し得る。 |
| [`tools/mozc/catj-settings.patch`](../tools/mozc/catj-settings.patch) | 194 | 1–194 | 文脈設定・履歴消去 UI と設定ショートカット | 設定の列挙値と選択順、削除失敗側のみ再試行を確認。Windows 以外ではチェック欄だけが非表示で文脈コンボが残る。 |
| [`tools/mozc/catj-tsf.patch`](../tools/mozc/catj-tsf.patch) | 2809 | 1–2809 | TSF 入力欄・文脈取得・確定と再入力の追跡 | 保護入力の拒否、再入力の UTF-16 位置、改訂・プレビュー破棄を確認。353–355 行と 1790–1803 行は再入し得る呼び出し後に古いスレッド状態を使うおそれ。 |
| [`tools/mozc/catj-upgrade-6381.patch`](../tools/mozc/catj-upgrade-6381.patch) | 409 | 1–409 | 6381 から 6382 への確定通知の順序管理 | 確定 ID を出力組立後に一度だけ発行。逆順通知、無 ID の送信抑止、上限超過時の破棄を確認。 |
| [`tools/mozc/catj-upgrade-6382-context.patch`](../tools/mozc/catj-upgrade-6382-context.patch) | 134 | 1–134 | 訂正と統合試験の採点期限設定 | is_test の場合のみ初回セッション作成前に期限を解除。期限切れ時の訂正抑止を確認。 |
| [`tools/mozc/catj-upgrade-6382-review.patch`](../tools/mozc/catj-upgrade-6382-review.patch) | 1115 | 1–1115 | 保護入力・履歴消去の応答と文書改訂の分離 | IPC 再送除外、私用入力終了時の要求復元、PIN 優先、外部編集の改訂番号を確認。6384 で範囲の拒否を追加。 |
| [`tools/mozc/catj-upgrade-6382.patch`](../tools/mozc/catj-upgrade-6382.patch) | 135 | 1–135 | 変換器単位の採点期限を試験用に制御 | 時計の最小・最大値で期限切れと通常の順位を分けて検証。通常経路の予算式は後続の scoring 差分で置換。 |
| [`tools/mozc/catj-upgrade-6383-prediction.patch`](../tools/mozc/catj-upgrade-6383-prediction.patch) | 260 | 1–260 | 入力履歴の共有と予測時の採点の効率化 | 同期借用から共有スナップショットへ移行。代替候補なしでの省略・予算の判定は後続の scoring 差分へ移る。 |
| [`tools/mozc/catj-upgrade-6383-rust.patch`](../tools/mozc/catj-upgrade-6383-rust.patch) | 99 | 1–99 | 確定文節の処理を共通の catj 関数へ移管 | 直前の tracker と segments 差分のローカル判定を削除。単文節と複数文節で渡す確定 ID・世代を照合。 |
| [`tools/mozc/catj-upgrade-6383-scoring.patch`](../tools/mozc/catj-upgrade-6383-scoring.patch) | 136 | 1–136 | 履歴の利用条件・時間予算・一致加点の共通化 | HistoryRequest の項目と採点期限を照合。ScoreRecurrence の直接呼び出しは 6384 で共通関数に置換。 |
| [`tools/mozc/catj-upgrade-6383-segments.patch`](../tools/mozc/catj-upgrade-6383-segments.patch) | 47 | 1–47 | 複数文節と確定本文の照合方法を変更 | 開始部分の一致を確認してから削り、未処理部分と未完文節を拒否。後続の rust 差分で移管。 |
| [`tools/mozc/catj-upgrade-6383-tracker.patch`](../tools/mozc/catj-upgrade-6383-tracker.patch) | 80 | 1–80 | 単文節の確定判定を分離 | 不完全な品詞境界を拒否し、未変換かなの例外を確認。後続の rust 差分で共通処理に置換。 |
| [`tools/mozc/catj-upgrade-6383.patch`](../tools/mozc/catj-upgrade-6383.patch) | 25 | 1–25 | 6383 への版更新と TIP 試験依存 | 6382→6383 と tip_private_context のテスト依存追加を確認。 |
| [`tools/mozc/catj-upgrade-6384.patch`](../tools/mozc/catj-upgrade-6384.patch) | 438 | 1–438 | 6384 への版更新と範囲ごとの保護入力の拒否 | 拒否時に同一フォーカスの利用権・履歴・プレビューを無効化。古い NORMAL 値が私用入力に優先しない試験を確認。 |
| [`tools/mozc/catj-upgrade-6385.patch`](../tools/mozc/catj-upgrade-6385.patch) | 13 | 1–13 | 6385 への版更新 | BUILD_OSS のみ 6384→6385。前後の版差分と接続。 |
| [`tools/mozc/catj-upgrade-6386.patch`](../tools/mozc/catj-upgrade-6386.patch) | 13 | 1–13 | 6386 への版更新 | BUILD_OSS のみ 6385→6386。前後の版差分と接続。 |
| [`tools/mozc/catj-upgrade-6387-words.patch`](../tools/mozc/catj-upgrade-6387-words.patch) | 170 | 1–170 | 予測単語の学習・参照・削除を追加 | 履歴予測オフで単語の取得と学習は停止。68 行の前語参照は履歴世代とフォーカス改訂を使用し、同一欄内の文書改訂が反映されない。 |
| [`tools/mozc/catj-upgrade-6387.patch`](../tools/mozc/catj-upgrade-6387.patch) | 13 | 1–13 | 6387 への版更新 | BUILD_OSS のみ 6386→6387。単語履歴の追加は次の words 差分。 |
| [`tools/mozc/catj-upgrade-6388.patch`](../tools/mozc/catj-upgrade-6388.patch) | 13 | 1–13 | 6388 への版更新 | BUILD_OSS のみ 6387→6388。一括パッチと最終の版・オブジェクト ID が一致。 |
| [`tools/mozc/catj-upgrades.txt`](../tools/mozc/catj-upgrades.txt) | 16 | 1–16 | 旧版向け差分の適用順 | 全 16 件の順序を照合。更新対象 34 パスの index 行の最終 ID は一括差分と一致。 |
| [`tools/mozc/catj-version.patch`](../tools/mozc/catj-version.patch) | 13 | 1–13 | 一括適用時の版設定 | 3.35 を維持し BUILD_OSS を 6354→6388 に更新。段階更新の最終値と一致。 |
