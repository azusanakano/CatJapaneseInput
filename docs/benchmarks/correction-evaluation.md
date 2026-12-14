# 訂正学習の前後比較

Windows 版 3.35.6382.100 の訂正履歴だけを変え、同じ合成候補を再評価する。変換が対象。製品のインストール、個人の入力履歴、モデル、辞書、ネットワークは不要。

## 実行方法

リポジトリのルートで実行する。[評価コード](../../tools/benchmarks/correction/) は同じチェックアウトの `native/mozc` と `lib` を使用する。[3.35.6382.100 の評価結果](correction-6382.md) に比較対象のソースと測定条件を記載した。

- Node.js 24（Unicode 17.0）。外部 npm パッケージは使わない。
- Windows は Visual Studio 2022 の C++ ビルドツールと SDK を用意し、x64 Native Tools Command Prompt で実行する。コンパイラは `cl.exe`。
- Linux は C11 の `cc` と C++20 の `c++` が必要。実行可能な一時ディレクトリを使う。

```powershell
node tools/evaluate-corrections.mjs --output corrections.json
node --test test/corrections.test.mjs
node --test
```

`--output` は新しいファイル名を指定する。画面に要約を表示し、全例と集計を UTF-8 JSON で書き出す。省略時は標準出力に JSON だけを出す。ファイルの上書きは行わない。別の合成データや打切り回数も指定できる。

```powershell
node tools/evaluate-corrections.mjs test/fixtures/corrections.jsonl --operation-limit 40
```

コンパイラがなければ CLI は失敗し、`node --test` ではコンパイルを伴う新規テストがスキップされる。既存の `--product` の引数・出力・動作は変わらない。

## 比較の仕組み

1. [合成 JSONL](../../test/fixtures/corrections.jsonl) の各行に一意の一時ディレクトリと専用プロセスを割り当てる。ファイル名に ID は使わない。1 行ごとに新しい `CommitTracker` と `CorrectionHistory` を作る。
2. [productScoring](../../lib/product.mjs) と [rankCase](../../lib/ranking.mjs) でモデルなしの `--product` の候補順を作る。通常の入力履歴は各例で指定した値に固定し、学習時の確定文は足さない。標準の合成例では空。訂正用の正解ラベルは採点器に渡さない。
3. 選び直しでは `CatjInitialChoice` と `IsCatjCorrectionCandidate` を使って確定候補を組み立てる。打ち直しでは全文置換を模擬し、直前の確定 ID と UTF-16 オフセット 0 を付ける。両方とも [CommitTracker](../../native/mozc/catj_commit_tracker.cc) の Prepare、Confirm、TakeReady を通す。未確認の結果は記録しない。
4. 確認済みの変更を [CorrectionHistory](../../native/mozc/catj_correction_history.cc) に記録し、テスト用の一時ファイルに CATJC1 形式で保存して読み直す。全例について、空の履歴と学習済みの履歴に同じ候補列のコピーを渡す。評価中は学習しない。テスト用ファイルは平文のため合成データ専用。正常終了時・例外時ともに一時ディレクトリを削除する。
5. [TryRerankCatjCorrection](../../native/mozc/engine/catj_reranker.cc) を実行する。訂正では対象の先頭候補と相手を交換する。通常モデルの 8 枠の制限とは独立しており、保護・部分消費・複数文節消費などの候補は訂正による交換から除外する。候補を入れるコンテナと属性の受け渡しは [テスト用の型](../../tools/benchmarks/correction/standalone/) を使う。保護属性は同じ除外条件を通すため NO_MODIFICATION にまとめる。履歴の照合、打ち直しの判定、候補交換にはリポジトリの C++ をそのままコンパイルして使う。
6. 前後の順序を [evaluateCases](../../lib/evaluate.mjs) の baseline に個別に渡す。対象文節だけが選択肢を持ち、隣接文節には正しい表記を一つずつ与える。判定は全文で行う。表記の比較では NFC で同一になる文字列を同じとみなす。たとえば「ば」と「は」＋結合濁点は一致する。C++ に渡す候補と JSON に記録する先頭表記は元の文字列を保つ。

## 指標と分母

| JSON の項目 | 定義 |
| --- | --- |
| `before`、`after`、`delta` | 学習前、学習後、学習後から学習前を引いた差。率の単位は 0～1。分母 0 は null |
| `accuracy` | 全文の先頭候補が正しい件数 ÷ 全件。正解が候補にない例も含む |
| `meanRank` | 対象文節の選択できる正解候補の表示順位を 1 始まりで平均。候補がない例は null とし、`ranked` と `missing` に件数を表示 |
| `operations` | 既存の下移動、右移動、確定の最少回数の合計。正解でも確定 1 回。打切り超過・到達不能は既定 40 回として加算。`unfinished` が未達件数。練習時の操作は含まない |
| `controls.mislearningRate` | 別文脈で別表記が正解になる対照例のうち、訂正が実際に記録され、かつ学習前に正解だった件数が分母（`eligible`）。その中で学習後に初めて誤りになった件数が分子（`harmedIds` の件数） |
| `controls.before/after.wrongChoiceRate` | 同じ対照群全件のうち、学習用に選んだ表記が誤って先頭にある割合。学習前からあった誤りも判別できる |

JSON 第2版（`schema: 2`）では、各例の `learned` が訂正記録の有無を示す。未確認や学習対象外の例も全件の正解率・順位・操作数に残す。対照群で学習が成立しなかった件数は `controls.unlearned` で確認できる。該当する対照例がゼロのとき誤学習率は null になる。

`repeat` は左右の文節の読み・表記と指定した入力履歴が学習時と同じ例、`transfer` は文脈が変わっても正解表記は同じ例、`controls` は文脈が変わり正解表記も別の例。対照群の内訳は次の3種類。

- `sameReadings` は左右の読みが同じで、隣の文節の表記や `inputHistory` だけが変わった例。
- `overlap` は左右の読みの組が異なり、前の文節末尾か後ろの文節先頭に連続するひらがな3文字以上を共有する例。
- `distinct` は残りの対照例。

上の分類は評価用。製品の訂正処理は隣の表記や入力履歴を照合キーに使わない。指定された入力履歴は通常の候補採点に使い、評価用の文脈の比較では指定文全体を NFC で比較する。入力履歴本文は結果 JSON に出力しない。

## 合成データを追加する

UTF-8 の JSONL で 1 行 1 プロファイル。下は 1 行の例。

```json
{"id":"sample","reading":"よむ","candidates":["読む","詠む"],"train":{"method":"select","left":["うたを","歌を"],"choice":"詠む"},"probes":[{"left":["うたを","歌を"],"target":"詠む"},{"left":["ほんを","本を"],"target":"読む"}]}
```

- `id` は一意。対象文節の読みは `reading`、候補は `candidates` の表示順。1～4096 件、表記重複なし。候補は文字列、または `value` と任意の `reading`、`kind`、`attributes`、`consumption`、`convertedSegmentCount` を持つオブジェクト。
- `train.method` は `select`（候補を選び直して確定）か `retype`（同じ読み・文節区切りで 1 文節だけ表記を変えて再確定）。`choice` は訂正後の表記。`confirmed:false` なら訂正の確認通知を省略できる。`training[].entries` が実際に記録された件数。
- `retype` の初回確定は、通常採点後の先頭候補を使う。正規化後の読みが異なる候補、コマンド、部分消費、複数文節にまたがる候補では、この形式で有効な確定ペアを構成できないため入力エラーとする。
- `probes` には 1 件以上の評価文を指定する。`target` は対象文節の正解表記。候補外の表記も指定できる。同じ文脈では学習と同じ表記を正解とする。候補の重複判定も NFC で行う。
- 学習文と各評価文には任意で `left`、`right` を [読み, 表記] の組で指定する。欠ける側は項目を省略。正規化した隣接の読みは各 72 バイト以内。各文で `candidates`、`inputHistory`、`fixed` も指定できる。履歴以外の表記・読みは制御文字を含まない文字列にする。

## 検証範囲

実測対象は固定候補に対する訂正の記録・照合・交換と、その結果から求めた指標。各プロファイルの学習は 1 回で、履歴が多数ある状態での競合や追い出しはこの評価の対象外。通常のモデル採点を固定し、訂正の 2 ms 制限を外して順位の再現性を優先した。合成例の選び方で誤学習率は変わる。自然な入力での発生頻度は推定できない。

Windows 上の実変換、TSF の編集位置や自動確定通知、DPAPI・XPRESS 保存、辞書・モデル併用時の精度や遅延は別途検証が必要。既存の [Windows 一括検証](../../tools/mozc/verify-context-ime.ps1) は [打ち直し用 TSV](../../test/fixtures/mozc-retyped-correction.tsv) を含む各 TSV に個別の一時プロファイルを使う。実行する場合は [README](../../README.md) の手順で専用の Mozc 作業ツリーと対応するモデルを用意する。
