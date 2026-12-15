# CatJapaneseInput の Rust 移行と互換性の検証

## 移行結果

移行後に訂正照合・確定追跡・文脈変換を最適化した。[3版の性能比較](../docs/benchmarks/optimized-rust-6383.md)に再測定の結果を記載した。最適化後の未署名検証用 MSI（3.35.6383.100、x64）の SHA-256 は `d18c85605e2115b9e881caeefc64d9f0b48505d288cc4b3d8d89cbfdf88fd9b0`。既存の IME に対する更新インストールは行っていない。

### 最適化前の移行記録

2026年12月15日、Windows x64 向けの変換サーバーに Rust の静的ライブラリ `catj_core.lib` を組み込んだ。製品ビルドのリンク引数から、`catj_server.exe` がこのライブラリを使い、32・64ビットの入力 DLL には入らないことを確認した。

| Rust に移した処理 | C++ に残した処理 |
| --- | --- |
| [モデルの読込、入力履歴の準備、変換・予測の推論](../native/mozc/rust/src/model.rs#L44) | 辞書の SHA-256 計算、モデルの埋め込み、utf8proc による正規化、候補順の変更 |
| [訂正の登録判定、照合、打ち直しの検出、CATJC1 の読み書き](../native/mozc/rust/src/correction.rs) | 既存の `entries()` から参照する文字列の保持、非同期のファイル保存、XPRESS、DPAPI |
| [確定通知の照合、順序制御、世代・改訂の切替](../native/mozc/rust/src/tracker.rs) | Mozc セッションと TSF の連携、既存の公開 API |

Rust 1.100.1 と Cargo を使用。追加の外部クレートはない。[ビルド手順](../README.md#変換サーバーの-rust-コード)のとおり、モデル付きのステージングで Cargo を実行し、Bazel が生成物をリンクする。

### 移行前後の比較

旧版 `af9aef2` と Rust 版の両方を、同じ MSVC x64 の比較用プログラムから呼び出した。入力は合成データ。モデルは [6383 のビルド記録](build-2026-12-15.md)にある v2 モデルを使用した。

- 変換と予測、候補8種、文脈0～7行、最大32 KiB の履歴を組み合わせた4,608件のスコアは倍精度のビット列まで一致した。
- 310回の保存時点の `CATJC1` データは計2,575,785バイトすべて一致した。両版で復元・再保存後の一致も確認した。
- 訂正の照合、確定通知の順序の入れ替わり、絵文字直後の打ち直し、追跡状態をコピーした後の独立性でも結果が一致した。
- Rust 単体7件、Bazel の13ターゲット（8件を実行、5件はキャッシュ）、Node.js 96件（スキップなし）、Mozc セッションの TSV 7本が成功した。新規適用、再適用、旧版からの更新、検証スクリプト、履歴ベンチのステージ済みソース検査も成功した。

同じ辞書とモデルで[変換・入力の応答時間を比較した](../docs/benchmarks/rust-6383.md)。32 KiB の履歴を使う Space 変換は中央値で 8.7% 短縮し、直前の文章を使う Space 変換は同じ履歴量で 7.1% 延びた。

未署名の検証用 MSI は 3.35.6383.100 のまま作成した。SHA-256 は `310439f73ee2b194d38f720302238d21ba20c1dcc67b378a4394f071aed48daf`。既存配布物とインストール済みの IME は変更していない。実際のアプリでの入力と同一バージョンからの更新インストールは未検証。

---

## 移行前の分析

2026年12月15日。対象は CatJapaneseInput `af9aef2`（3.35.6383.100）と固定版 Mozc `a4541df29db443b49f81cf54665873b68fde9efa`。配布中の 6382 と区別した。

**変換サーバーで使う文脈モデルから段階的に移すことを勧める。** 最初の課題は、同じ辞書とモデルを渡したとき、Rust 版が「回答／解凍」などの候補を現行版と同じ点数・順位で返せるかを確認すること。モデルの再学習、履歴形式の変更、入力 DLL の作り直しはこの検証に必要ない。

主な利点は、モデルや履歴を読み解く処理で、バッファーの範囲と参照の寿命を Rust 側で管理できること。反面、言語間で渡すポインターの有効性の確認や、2種類のビルド環境の保守が増える。目的が高速化だけなら、まず同一条件で測定し、改善がなければ現行版を維持する。

## 移せる範囲

| 対象 | 現行の規模 | 判断と理由 |
| --- | ---: | --- |
| [モデルの読込・推論](../native/mozc/catj_context_model.cc#L208) | 577行 | 最初の候補。バイナリ、文字列、数値で入出力が完結し、JS 版と直接比較できる。 |
| [文脈抽出・整形](../native/mozc/catj_context.cc#L83) | 496行 | 移しやすい。UTF-16 の不正列、取得範囲の両端、正規化前後の文字数制限を再現する。 |
| [訂正履歴](../native/mozc/catj_correction_history.cc#L48)・[確定の追跡](../native/mozc/catj_commit_tracker.cc#L42) | 496行 | 移せる。保存済みの訂正と、確定通知が遅れて届く場合の学習結果を保つ。 |
| [モデル埋め込み・辞書の照合](../native/mozc/catj_packaged_model.cc#L49) | 74行 | 当初は C++ に残す。Mozc が埋め込んだバイト列と BCrypt で計算した辞書 SHA-256 を渡せる。 |
| [候補の選別・並べ替え](../native/mozc/engine/catj_reranker.cc#L192) | 344行 | 採点を分離できる。Mozc の候補属性の判定と `Segments` の変更は C++ に残す。 |
| [履歴の管理](../native/mozc/win32/input_history.cc#L98)・[ファイル保存](../native/mozc/win32/history_storage.cc#L23) | 599行 | 段階的に移せる。非同期復元、圧縮、暗号化、消去にまたがるため独立して検証する。 |
| [Windows の文脈取得](../native/mozc/win32/caret_context.cc#L89)・[表示テキスト](../native/mozc/win32/visible_text.cc#L69)・入力欄の状態・小窓 | 1,394行 | 後回し。サーバー側の UI Automation と、アプリ内で動く TSF の入力 DLL で試験条件が異なる。 |

独自 C++ は `native/mozc` の製品用 `.cc`・`.h` 24ファイル、計3,980行。空行・コメントを含む。上の最初の3行は計1,569行（約39%）で、移植を検討する単位の大きさを表す。互換用の C++ が一部残るため、削減量や工数とは一致しない。テスト7ファイル・1,673行は別集計。

さらに [新規適用用の9パッチ](../tools/mozc/stage-context-ime.ps1#L55) が Mozc の製品用 C++ 36ファイルに2,787行を追加し、194行を削除する。うち [TSF パッチ](../tools/mozc/catj-tsf.patch) だけで1,704行を追加する。`git apply --numstat` で集計し、旧版更新用の重複差分と `*_test.cc` を除外した。**製品から C++ を完全に外す**なら、これらに加え、Mozc が提供する候補生成、辞書検索、文節操作、セッション、Windows 入力サービスにも代替実装が要る。[現行の設計](../local-japanese-ime-design.md#L13)を変更する別規模の開発になる。

## 最小の移植と組み込み

1. **モデル単体で比較する。** `ContextModel::Load` の検証と推論を Rust に移す。初期は既存の文字正規化と文脈抽出を再利用し、[C++ の比較用プログラム](../native/mozc/catj_context_model_test.cc#L114)から呼ぶ。モデルは最初に一度読み込み、候補ごとの重みのコピーを避ける。読み込みに失敗した場合も既存の履歴一致による加点が使える経路を保つ。
2. **変換サーバーに組み込む。** 前回の製品ビルドで、リンク引数ファイル `*.params` の `context_model.lib`、`correction_history.lib`、`commit_tracker.lib` は x64 の `catj_server.exe` にあり、`mozc_tip32.dll` と `mozc_tip64.dll` にはなかった。最初の対象はサーバーと関連テストに限定できる。入力 DLL を移す場合は [x64 MSI に入る両方の DLL](https://github.com/google/mozc/blob/a4541df29db443b49f81cf54665873b68fde9efa/src/win32/installer/BUILD.bazel#L83-L91) と32・64ビットアプリでの実入力が対象になる。
3. **候補の決定は C++ で行う。** [既存の採点コールバック](../tools/mozc/catj-engine.patch#L477)の内側から Rust を呼ぶ。初期は候補単位で差分を追い、呼び出しやコピーの負荷が目立つ場合は文節単位にまとめる。期限を過ぎた結果を適用しない。モデルの切替はビルド時に行い、入力のたびに両実装を動かすのは避ける。
4. **一致を確認してから範囲を広げる。** 文脈抽出、訂正と確定の追跡の順に移す。Windows 側は既存コードを利用できる限り維持する。[入力欄の状態管理](../native/mozc/win32/field_context.h#L37)は単体では移しやすいが、入力 DLL に組み込まれている。

### 言語間の受け渡しとビルド

- Rust の [`staticlib`](https://doc.rust-lang.org/reference/linkage.html#mixed-rust-and-foreign-codebases) を1つ作り、[Windows MSVC ターゲット](https://doc.rust-lang.org/rustc/platform-support/windows-msvc.html)の `x86_64-pc-windows-msvc` で生成した `.lib` を [Bazel の `cc_import`](https://bazel.build/reference/be/c-cpp#cc_import) で取り込む案が小さく試せる。Rust ライブラリの静的リンクと C ランタイムの設定は別に確認する。固定版の [サーバー](https://github.com/google/mozc/blob/a4541df29db443b49f81cf54665873b68fde9efa/src/server/BUILD.bazel#L64-L69) は動的 CRT、[入力 DLL](https://github.com/google/mozc/blob/a4541df29db443b49f81cf54665873b68fde9efa/src/win32/tip/BUILD.bazel#L80-L107) は静的 CRT を指定している。
- C ABI の外側は既存の C++ API を保つ。文字列はポインターとバイト数で渡し、埋め込み NUL を保持する。`std::string_view`、`std::optional`、Rust の `Vec` の内部表現を共有しない。モデルは Rust で生成・解放し、C++ ではハンドルだけを持つ。履歴への参照はリクエスト終了後に残さない。失敗は戻り値で伝え、[panic や C++ 例外が境界を越えない](https://doc.rust-lang.org/nomicon/ffi.html#ffi-and-unwinding)設計にする。
- [ステージング](../tools/mozc/stage-context-ime.ps1#L117)は指定ディレクトリ直下の `.cc`、`.h`、`BUILD.bazel` と個別指定ファイルだけをコピーする。Rust のビルド手順、成果物のコピーとハッシュ管理、[Bazel の依存](../native/mozc/BUILD.bazel#L37)、[再適用試験](../test/stage-context-ime.test.ps1#L79)を更新する。辞書だけを作る経路は Rust に依存させない。
- [訂正ベンチ](../tools/benchmarks/correction/native.mjs#L10) は C・C++ を直接コンパイルする。[履歴ベンチ](../tools/benchmarks/history/build.mjs#L47) は C++ ソースのハッシュを照合して計測コードを挿入する。移植対象に合わせて両方を更新する必要がある。

## C の utf8proc を外す条件

同梱の C は [utf8proc 2.11.3](../native/mozc/BUILD.bazel#L28) で、ヘッダー込みの18,779行中17,141行は Unicode データの `utf8proc_data.c`。初期はこのライブラリを使い続ける。モデルは [Unicode 17.0.0 を照合](../native/mozc/catj_context_model.cc#L208)するため、文字処理を変えると、同じ重みを使っても特徴量が変わり得る。

後から C 依存を外す候補は、[unicode-normalization の Unicode 17 対応](https://github.com/unicode-rs/unicode-normalization/pull/113) と [unicode-segmentation 1.13 系の対応版](https://docs.rs/crate/unicode-segmentation/1.13.3)。別途、履歴で連続する結合記号を制限するために一般カテゴリ Mn・Mc・Me の判定が要る。[unicode-general-category 1.1.0](https://docs.rs/crate/unicode-general-category/1.1.0) は Unicode 16.0 を使うので、そのままでは版が合わない。

各依存の Unicode 版を固定し、[書記素境界766例・正規化20,034行の既存データ](2026-11-17-native-work/unicode-results.json)を新旧両方で比較する。さらに、半角カナだけを互換変換して全角英字を残す規則、切れた絵文字、NFC 前後の128コードポイント上限、未取得と空行の区別を確認する。置換後は [同梱ライセンスのパッチ](../tools/mozc/catj-context-licenses.patch)も実際の依存に合わせる。

## 採用の判定基準

| 項目 | 確認内容 |
| --- | --- |
| モデル | `CATJINT8` v1・v2、辞書 SHA-256、重みとスケールの破損拒否を維持する。文字の並びを数値化する際の32ビット乗算の桁あふれと、倍精度の積算順に注意する。[既存の比較試験](../tools/mozc/export-model.test.mjs#L42)で変換・予測、本文・履歴の全スコアの絶対誤差を `1e-10` 以下にする。 |
| 候補順 | 通常採点は最大4文節・各8枠。首位と次点、首位と元候補の点差がともに 0.15 を超える場合だけ昇格する。保護対象、同点、非有限値、期限切れを含め、最終順位も比較する。[訂正の照合](../native/mozc/engine/catj_reranker.cc#L122)は別に[最大32文節](../native/mozc/engine/catj_reranker.h#L17)を対象とする。 |
| 応答性能 | [採点時間](../tools/mozc/catj-engine.patch#L416)は文脈・履歴で合計2～8 ms、[訂正は別枠で2 ms](../tools/mozc/catj-engine.patch#L336)。[セッション試験](../README.md#L182)は期限を解除する。同じ PC、辞書、モデルで履歴 0・8・16・32 KiB の予測と変換を測り、p95・p99、期限切れ率、候補順を比較する。[6382 の測定値](../docs/benchmarks/history-6382.md)は参考に留め、6383 の C++ 版を比較対象にする。 |
| 学習・保存 | `CATJC1` と履歴の旧・現行形式、XPRESS、DPAPI を維持する。新旧双方で読めること、消去後の遅延通知で復活しないこと、読込が一時的に失敗した場合や未知の形式を勝手に上書きしないことを合成履歴で確認する。 |
| Windows 統合 | パスワード欄・プライベート入力の除外、フォーカス移動後の古い取得結果の破棄、変換中に UI Automation を待たない動作を維持する。[統合試験](../tools/mozc/verify-context-ime.ps1#L139)と実機試験を行う。[前回の実機記録](build-2026-12-15.md)では32ビットアプリでの入力は未検証。 |

## 移行前の比較基準

手元のビルド済み C++ テスト6本（文脈、確定追跡、訂正履歴、入力欄、候補順位、入力履歴）はすべて成功した。Node.js 24.22.3 では `CATJ_NATIVE_MODEL_TEST` に既存の C++ 比較用プログラムを指定した5ファイルの47件と、MSVC で比較用プログラムをビルドする訂正試験11件が成功し、スキップはなかった。
