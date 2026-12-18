# TSF の追加検証と修正

2026年12月19日。[全行レビュー](review-2026-12-19.md)で保留した2点を、Windows 11 x64（ビルド 26300.10253）で確認した。比較元は CatJapaneseInput `53147bf` の 3.35.6388.100、Mozc の固定コミットは `a4541df29db443b49f81cf54665873b68fde9efa`。

## 同じ入力欄でのカーソル移動と外部編集

Windows の TSF で2つの文書を作成し、片方を選択したまま、IME 用と外部編集用の異なるクライアント ID で同期編集した。`OnEndEdit` の処理後に読んだ値は次のとおり。

| 操作 | フォーカスの改訂番号 | 文書の改訂番号 |
| --- | ---: | ---: |
| IME が「ねこ」を挿入し、末尾を選択 | 0 | 0 |
| 外部クライアントがカーソルを先頭へ移動 | 0 | 1 |
| 外部クライアントが先頭に文字を挿入 | 0 | 2 |

この実測値を別プロセスの `session_handler_main.exe` に渡した。各試行は新しい一時プロファイルを使い、「ねこ」に続けて「せんたく」を1回、「せんもん」を単独で2回学習させた。[再現用の入力列](../test/fixtures/mozc-word-document.tsv)で「せん」と入力したときの先頭候補を比較した。

| 状態 | 修正前 | 修正後 |
| --- | --- | --- |
| 直前語なし | せんもん | せんもん |
| 「ねこ」の直後 | せんたく | せんたく |
| カーソル移動後 | せんたく | せんもん |
| 外部の文字挿入後 | せんたく | せんもん |

修正前は、履歴の世代とフォーカスが同じなら移動前の語を直前語として扱っていた。[確定処理](../native/mozc/catj_commit_tracker.cc)に、確定 ID を発行した時点の文書の改訂番号を保存し、予測と語の組み合わせの学習の両方で照合するようにした。確定通知の到着順が入れ替わっても、編集中の位置をまたいで語を関連付けない。キー入力と候補確定コマンドの双方で番号を渡す。新しい位置で「ねこ」を再び確定した後は「せんたく」が先頭に戻る。

打ち直しで明示的に指定された訂正対象は別に保持する。[確定順序のテスト](../native/mozc/catj_commit_tracker_test.cc)で通知の順序を逆転し、誤った組み合わせを学習せず「紙」から「神」への訂正を記録できることを確認した。

## 編集通知の処理中に入力先が切り替わる場合

[Windows 用の回帰テスト](../native/mozc/win32/tip/catj_tsf_edit_test.cc)では、専用の STA スレッドで [ITfThreadMgrEx::ActivateEx](https://learn.microsoft.com/en-us/windows/win32/api/msctf/nf-msctf-itfthreadmgrex-activateex) を実行した。フラグは `TF_TMAE_NOACTIVATETIP` と `TF_TMAE_NOACTIVATEKEYBOARDLAYOUT`。Windows の文書、選択範囲、編集セッションと [ITfTextEditSink::OnEndEdit](https://learn.microsoft.com/en-us/windows/win32/api/msctf/nf-msctf-itftexteditsink-onendedit) の通知を使った。

テスト用の入力サービスと編集記録のラッパーで、選択状態や入力欄の属性を照会する最中に次の5条件を作った。

- 別の TSF 文書にフォーカスを移す。
- 別の文書を経由して元の文書に戻す。復帰時のフォーカス変更通知に相当する処理も呼び出す。
- サービス終了を模擬してスレッド状態を切り離す。終了済みの状態は書き込みを観測できるよう保持する。
- 同じメモリアドレスに新しいスレッド状態を構築する。
- 入力欄の属性を問い合わせた時点で別の文書に移す。

修正前は5条件すべてで古い通知により文書の改訂番号が 0 から 1 に変化した。クラッシュは観測していない。[TSF の修正](../tools/mozc/catj-tsf.patch)ではサービスの起動とフォーカス変更のたびに識別子を更新し、COM 呼び出しの後にサービスから現在の状態を取得して照合する。入力欄の判定、キャレット位置、編集中の文書、プレビューと UI の更新には、有効な処理結果だけを使う。

修正後は5条件すべてで 0 のままだった。通常の編集を加えた6件を、文書の更新処理と、表示処理をテスト用に置き換えた `TipEditSessionImpl::OnEndEdit` 経由の両方で確認した。

## 最終検証

- リポジトリに追加したテストは `NoteCatjDocumentEdit` を実際の編集通知から呼ぶ。既存8件を合わせた14件を x64 で50回実行し、すべて成功した。
- 別途、一時テストプログラムを32ビット版と64ビット版で作成した。それぞれの DLL のビルドで生成した製品用ライブラリにリンクし、`TipEditSessionImpl::OnEndEdit` から6条件を各50回実行した。両方とも300件中300件成功した。
- 通常の検証手順の Bazel 14ターゲットと Mozc 入力シナリオ9件が成功した。`session_handler_test` の初回実行は、辞書ファイルの場所がディレクトリへのリンクになり23件の初期化に失敗した。生成済みの2つの辞書を一時フォルダーに複製し、SHA-256 を照合した上で `--test_env=TEST_SRCDIR=一時フォルダー` を指定して再実行し、23件すべて成功した。辞書は一時フォルダーの `_main/data_manager/oss/mozc.data` と `_main/data_manager/testing/mock_mozc.data` に置いた。
- 固定版 Mozc への新規適用、再適用と17通りの更新を確認した。6388 の適用済みツリーを更新した後、変更対象の8ファイルと確定処理・テストの4ファイルを検証用ソースとバイト単位で照合した。Rust 56件と JavaScript 114件も成功した。

## 再実行

モデルを適用した Mozc の `src` で、通常の Windows 開発環境から実行する。入力列のテストはリポジトリの `tools/mozc/verify-context-ime.ps1` が `test/fixtures/mozc-*.tsv` を列挙して実行する。

```powershell
bazelisk --nowindows_enable_symlinks test --config=release_build --platforms=//:windows-x86_64 --test_output=errors //win32/tip:tip_surrounding_text_test //catj:commit_tracker_test
bazelisk --nowindows_enable_symlinks build --config=release_build --platforms=//:windows-x86_64 //win32/tip:mozc_tip64 //win32/tip:mozc_tip32 //session:session_handler_main
```

ここまでの試験は、インストール済み IME を変更せずに実行した。上記のコマンドで実行できるのはリポジトリに収録したテストと DLL 等のビルドで、表示処理を置き換えた一時プログラムは含まれない。

## 3.35.6389.100 の MSI による追試

Windows 11 x64 で 3.35.6388.100 から上書き更新した。Windows Installer の終了コードは 0 で、再起動せずに変換サーバーと候補表示プロセスが新版に切り替わった。製品8ファイルのバージョンと SHA-256 が MSI から展開したファイルと一致し、32 ビット版と 64 ビット版の TSF 登録先も更新された。インストール先の両 DLL を個別に読み込み、サービスが非アクティブな状態で編集通知を処理できることを確認した。

起動した新版サーバーの専用セッションで、学習を無効にした状態で「にほんご」を入力し、Space で「日本語」に変換して Enter で確定した。確認範囲はサーバーと TSF の各処理で、アプリの画面上での入力操作は試していない。この版のビルドでは、Mozc パッチの更新試験18通りも成功した。
