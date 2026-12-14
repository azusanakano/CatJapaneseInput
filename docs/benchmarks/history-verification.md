# 履歴ベンチマークの検証記録

## Windows x64 での統合確認（2026年12月15日）

Visual Studio 2022 Build Tools の x64 開発環境、Node.js 24.22.3、固定版 Mozc を使用した。[実測結果と環境](history-6382.md)には、直接リンクした EXE と Bazelisk で一括ビルドした EXE の結果を分けて記載した。

| 対象 | 確認結果 |
| --- | --- |
| 対応するソース | 6380（`e5228fb`）、6382（`00c6792` と `5e01700`）の各版をステージし、計測用コピーを作成。両方の 6382 で異なる `engine_converter.cc` の SHA-256 を個別に照合した |
| 元ソースの保護 | 各版でコピー元が変わらず、計測コードが一度だけ挿入されることを確認。主要6ファイルを1つずつ変更した場合、片モードだけのモデル、短すぎるモデルを拒否した |
| C++ と CSV | 合成データによる34項目を検査。生データの欠落、判定理由や集計の改変、数値の空欄、履歴なしで比較や期限切れが記録された矛盾を検出した |
| 初回ビルド | `5e01700` の計測用コピーを MSVC で再コンパイルし、既存の Mozc 依存ライブラリと直接リンクした。埋め込まれたモデルと辞書を元データとバイト単位で照合した |
| リポジトリの自動テスト | `test/` と `tools/mozc/` の Node.js テスト88件がすべて成功。日本語パスでの候補採取と、ネイティブ実装と JS の INT8 採点の一致も確認した |
| 実測 | Windows の実際の `SessionHandler` で短縮32件、標準1,024件を3回実行。各セットの全8条件で CSV を独立に再集計して照合し、HTML の表とファイルへのリンクを検査。実行後に一時プロファイルが残っていないことを確認した |

### Bazelisk による一括ビルド（6382、`5e01700`）

Windows x64 版 Bazelisk 1.31.0 の SHA-256 を公式リリースの値と照合し、Mozc が指定する Bazel 9.0.2 のローカルコピーを `USE_BAZEL_VERSION` で指定した。リポジトリのルートから次のコマンドを実行した。以下の `$mozcCheckout` はモデル付きでステージ済みの Mozc ルートを指す。

```powershell
node tools/benchmarks/history/build.mjs $mozcCheckout --jobs=12
```

この PC では、検証用の Mozc コピーの `src/.bazelrc` に次の2行を追加し、ホスト用と計測用のコンパイラに MSVC v143 を使用した。Bazel の出力先とディスクキャッシュは新規に作成し、依存ソースのキャッシュと WiX のローカルコピーを再利用した。個人の Bazel 設定は変更していない。

```text
build:windows_env --host_platform=//:windows-x86_64
build:windows_env --extra_toolchains=@local_config_cc//:cc-toolchain-x64_windows,@local_config_cc//:cc-toolchain-x64_x86_windows
```

- `//session:catj_history_bench` と `//data_manager/oss:mozc.data` の2ターゲットが成功。Bazel は2,264アクションを実行し、コピーと辞書照合を含むスクリプト全体は15分53秒で終了した。終了コードは 0。
- 取り出した EXE は Bazel 出力と SHA-256 が一致。モデル（1,082,224 バイト）と辞書（19,024,818 バイト）が元データと同一の内容で EXE に埋め込まれていることも確認した。
- EXE だけを別フォルダーにコピーし、`--help`、短縮32件、標準1,024件を3回実行。全4セットで CSV の再集計、HTML の表とリンク、一時プロファイルの削除を確認した。標準測定で1件の採点期限切れを記録した。詳細は[一括ビルド版の結果](history-6382.md#bazelisk-による一括ビルド版)を参照。

旧2版での実測、別の PC や電池駆動時の比較は未実施。製品 MSI の生成・インストールはこの検証に含めていない。

## ZIP 同梱の検証記録（2026年12月14日）

以下は CatjHistoryBench 1.0 の元資料に記載された Linux での確認内容。ここでの main は `00c6792` を指す。

### ソースの照合

| 対象 | 確認した内容 |
|---|---|
| [指定コミット e5228fb](https://github.com/azusanakano/CatJapaneseInput/commit/e5228fbdb87de80b92a301414d6429410a9e342d) | 3.35.6380.100。保存上限を 8,193 文字から UTF-8 の 32,768 バイトへ変更。予測の文脈を確定履歴に限定。履歴サイズ連動の採点予算を導入 |
| [確認時の main 00c6792](https://github.com/azusanakano/CatJapaneseInput/commit/00c67920d65aca22704b12bb023362983bd16bca) | 3.35.6382.100。指定コミットから [3 コミット先](https://github.com/azusanakano/CatJapaneseInput/compare/e5228fbdb87de80b92a301414d6429410a9e342d...00c67920d65aca22704b12bb023362983bd16bca)。製品予算は維持。テスト専用期限を設定できるが計測では未使用 |
| [固定版 Mozc](https://github.com/google/mozc/tree/a4541df29db443b49f81cf54665873b68fde9efa) | 両版のベース。予測・変換を処理するセッションとエンジンを確認 |

ソースで確認した重要な点は次のとおりです。

- [既存の評価コマンド](https://github.com/azusanakano/CatJapaneseInput/blob/00c67920d65aca22704b12bb023362983bd16bca/README.md#L188-L200) は固定候補を再採点し、製品の時間制限を再現しません。
- [セッション処理](https://github.com/azusanakano/CatJapaneseInput/blob/00c67920d65aca22704b12bb023362983bd16bca/tools/mozc/catj-session.patch#L439-L552) では検証済みの通常欄で履歴が渡ります。[履歴の保存先](https://github.com/azusanakano/CatJapaneseInput/blob/00c67920d65aca22704b12bb023362983bd16bca/tools/mozc/catj-session.patch#L680-L700) はプロセスの Mozc プロファイルに従います。
- [採点処理](https://github.com/azusanakano/CatJapaneseInput/blob/00c67920d65aca22704b12bb023362983bd16bca/tools/mozc/catj-engine.patch#L374-L519) で、変換中の他文節や周辺文が採点経路を変え得ます。プレビューの文字列だけではロック競合、期限切れ、表記照合のみを十分区別できません。
- [再順位付け処理](https://github.com/azusanakano/CatJapaneseInput/blob/00c67920d65aca22704b12bb023362983bd16bca/native/mozc/engine/catj_reranker.cc#L176-L272) の戻り値は昇格成否です。比較が完了して首位を維持する場合もあります。`compared_segment` を記録した後にも期限判定があります。

### Linux での試験

環境は Linux x86-64、GCC/G++ 14.2.0、Node.js 24.24.0 です。

| 試験 | 結果 | 適用範囲 |
|---|---|---|
| 指定版と main のソース準備 | 両方成功 | 固定版 Mozc の関係ファイルに、6380 の分割パッチまたは 6382 の機能別パッチの engine/session 部分を適用。専用コピーを生成し、差分と入力ファイルの不変性を検査 |
| 追加した C++ の単体試験 | 34 チェック通過 | UTF-8 バイト長、末尾一致、予算、順位維持、昇格、比較後期限切れ、ロック、モデル・文節・文脈・バイト長不一致、標本欠損・重複、分位点、CSV、HTML エスケープ |
| 入力検査と集計検査 | 通過 | 想定外ソース、片モードのモデル、挿入箇所の重複・欠落を拒否。生データから独立再計算。理由の改変・試行の切り捨て・集計の改変を拒否 |
| 既存の Node.js 試験 | 75 件中 74 件通過、失敗 0 件、スキップ 1 件 | main の既存テスト群。Linux でコンパイルしたネイティブモデル検査器を `CATJ_NATIVE_MODEL_TEST` に指定。JS と INT8 採点の一致を含む |
| 既存の C++ 試験 | 3 本通過 | main の `catj_context_test`、`catj_correction_history_test`、`catj_commit_tracker_test`。同梱 utf8proc のソースを使用 |
| 実際の INT8 モデルコードと再順位付け処理の部分結合 | 両版 × 2 モード × 4 容量で判定と予算を確認 | JS で試験用モデルを学習・出力。各版の計測用コピーから採点関数を抽出し、実際のモデルコード、再順位付けコード、固定した 2 候補で実行。Mozc の候補コンテナや周辺 API は代替実装。0 KiB の未採点、各容量の予算、昇格・順位維持・強制期限切れを検査 |
| CLI とファイル出力の模擬試験 | 短縮 32 件・標準 1,024 件とも通過 | セッション API をテスト用に置き換えた Linux ビルド。ウォームアップ除外、無効引数の拒否、8 条件の生データと集計の一致、HTML の表・列・リンクを検査 |

試験用の学習重み、代替 API、模擬結果を製品測定用のビルドに混ぜていません。単体試験および CSV 照合は同梱スクリプトで再実行できます。部分結合用の一時的な代替実装は配布対象外です。

元資料の時点では、Windows の実機測定、日本語パスでの候補採取、ブラウザーでの HTML 表示、Windows 固有の TSF・DPAPI・XPRESS・MSI 試験、Bazel の全テストが未実施だった。今回の Windows での確認範囲は冒頭の表に示す。

## 手元での再検証

リポジトリのルートで Node.js 24 と C++20 コンパイラを使用します。Windows では `cl.exe` を使える x64 Native Tools Command Prompt、Linux では `c++` を使用します。コンパイラが見つからない場合、通常のテストでは C++ を使う試験をスキップします。ステージ先を指定した検証ではコンパイラが必須です。

```powershell
node --test test/history-bench.test.mjs
```

モデル付きの専用ツリーがある場合は、フォルダーを追加で指定できます。入力ツリーを変更せずに挿入と拒否のテストを行います。1 版だけでも実行できます。

```powershell
node test/history-bench.test.mjs C:\src\mozc-6380 C:\src\mozc-6382
```

その後、[ビルドと測定手順](history-evaluation.md) に従いビルド、`--quick`、通常測定の順で実行してください。通常測定の期待条件は `summary.csv` がヘッダーを除いて 8 行、`samples.csv` が 1,024 行、各条件 128 件です。0 KiB で履歴モデルの適用は 0 件です。非ゼロの履歴で全件が不適用の場合は、期限切れと比較不能などの内訳を参照してください。AI 適用率やレイテンシーの合否しきい値は設けていません。
