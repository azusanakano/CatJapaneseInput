---
name: catj-release
description: CatJapaneseInput（azusanakano/CatJapaneseInput）の Windows x64 版を自動更新で配布するときに使う。新版の準備、実機検証済み MSI の再利用、更新情報の署名、GitHub main への公開、配布済みの版の検証と再開に対応する。「今回の修正と MSI をプッシュして自動更新で配布」「リリース準備だけ」「公開後の確認だけ」などが対象。
---

# CatJapaneseInput の自動更新リリース

依頼された工程まで進める。ビルドのみなら `-BuildMsi`、配布準備ならローカルの `dist` 作成まで。実機の変更と GitHub への公開は、今回の依頼でそれぞれ許可された範囲で行う。すでに許可された操作の再確認は不要。検証だけの依頼では署名・インストール・push を行わない。

配布元は `https://raw.githubusercontent.com/azusanakano/CatJapaneseInput/main/dist/`。このプロジェクトのクライアントは `latest-x64.txt` を読む。GitHub Releases の作成やタグ操作は不要。

## 配布の起点を確定する

- 信頼できるプロジェクトのルートで PowerShell 7 を使う。`README.md` の「自動更新の配布手順」、`tools/mozc/verify-context-ime.ps1`、`native/mozc/update/Updater.cs` と現状を照合する。別リポジトリの同名ファイルを実行しない。
- `git status --short --branch`、差分、既存のステージ内容、`git remote get-url --push origin` を確認。公開時は取得先と送信先がともに `azusanakano/CatJapaneseInput` であることを確認する。履歴は通常の早送りで扱い、利用者の未完了作業を保持する。
- 公開の準備では `git fetch origin main` 後、公開前の `origin/main` の完全なコミット ID を `$before` に保存する。`git show "$($before):dist/latest-x64.txt"` の2行目が現在の配布版。ネットワークを使わない依頼では確認可能なローカルの基準を記録する。
- `$version` は依頼の4項目の版。指定がなければ今回の版変更と照合する。版上げを任されたときは通常 `BUILD_OSS` を1増やす。先頭3項目を数値で比較し、増加が必要。4項目目だけの変更では旧版が更新を検出できない。
- **同じ版が公開済みなら**、新たに配布物を作らず公開確認へ進む。`git log -n 2 --format=%H origin/main -- dist/latest-x64.txt` で今回と直前の公開を特定し、`$before` には直前の版が載ったコミットを使う。同版で内容が違う場合や公開先の方が新しい場合は上書きしない。

## MSI を用意する

[Windows での準備と実機確認](references/windows.md)から該当する経路を選ぶ。

1. **新規ビルド**では版のパッチとテストをそろえ、モデル付きの `verify-context-ime.ps1 -PrepareUpdate` で検証・署名する。先に実機試験する場合は `-BuildMsi` で止め、次の経路を使う。
2. **実機で確認した MSI がある**場合はソース、版、試験時の SHA-256 を突き合わせ、[Prepare-TestedMsi.ps1](scripts/Prepare-TestedMsi.ps1) で同じバイト列を利用する。
3. **配布ファイルの準備済み・中断後**は3ファイルと元の版を点検して検証から再開する。一部だけ残った場合は原因と既存内容を確認する。手書きの署名、既存フォルダーの削除、再署名による上書きは避ける。

本番の署名には同じ Windows アカウントの既存 DPAPI 鍵を使う。既定は `%LOCALAPPDATA%\CatJapaneseInput\ReleaseSigning\update-key.dpapi`。鍵がない、復号できない、公開鍵が異なる場合は署名と公開を停止する。本番鍵の再生成、`-Initialize` による置換、秘密情報の表示やコミットを行わない。署名対象は更新情報で、MSI は現行仕様では Authenticode 未署名。

## 配布物の照合

`$skill` はこの SKILL.md があるディレクトリの絶対パス。リポジトリのルートで変数を設定する。`$testedHash` は試験時の記録から取得し、未実施ならその引数だけ省く。各コマンドの終了コードを確認し、失敗時は後続の公開を止める。

```powershell
$name = "CatJapaneseInput-$version"
$msi = "dist/$name/$name-Windows-x64-unsigned.msi"
$files = @($msi, "$msi.sha256", 'dist/latest-x64.txt')
$check = Join-Path $skill 'scripts/Test-CatjRelease.ps1'
$checkArgs = @('-Version', $version, '-PreviousCommit', $before)
if ($testedHash) { $checkArgs += @('-TestedSha256', $testedHash) }
```

オフラインの照合は次の1行で完了する。検証のみのときは公開鍵しか使わず、鍵の生成や署名を行わない。

```powershell
pwsh -NoProfile -File $check @checkArgs
```

[Test-CatjRelease.ps1](scripts/Test-CatjRelease.ps1) は PowerShell 7.4 以上、WiX 5、.NET Framework x64 の csc.exe を使う。旧版の署名と MSI を検証し、そこから展開した更新ツールの公開鍵・取得処理・更新判定・ハッシュ照合を利用する。旧版の MSI は `dist` 内に必要。現行の更新コードと直前の更新ツールで、版の増加、署名、MSI の一致を確認する。過去の版を引数にした判定と各版での実測を区別する。サイズ上限は 100 MiB。`.sha256`、ASCII・LF の更新情報、同版を再配布しない判定も確認する。

新版のリリース準備時には次の回帰テストも実行する。これらは使い捨てのテスト鍵で試験データに署名する。配布済みのファイルを照合するだけなら省く。

```powershell
pwsh -NoProfile -File .\test\updater.test.ps1 -ManifestPath .\dist\latest-x64.txt
pwsh -NoProfile -File .\test\sign-update.test.ps1 -MsiPath $msi
pwsh -NoProfile -File .\test\verify-context-ime.test.ps1
```

## 公開と配布確認

- 公開の許可がある場合のみ進む。ソース変更、テスト、説明は対象を確認して先にコミットする。`git log "$before..HEAD"` で公開する履歴を確認し、無関係な変更、ビルドログ、`cjb-*`、鍵を含めない。実機での確認結果と未実施項目を区別する。
- 配布用のコミットには上記3ファイルを一緒に入れる。`git add -- @files` の後、`git diff --cached --name-status`、`git diff --cached --check` と `pwsh -NoProfile -File $check @checkArgs -Compare Index` で対象と改行を含むバイト列を確認。余分なステージ内容を巻き込まない。コミット済みなら `-Compare HEAD` を使う。
- 送信直前に `git ls-remote origin refs/heads/main` が `$before` と一致し、`git merge-base --is-ancestor $before HEAD` が成功することを確認する。通常の `git push origin HEAD:refs/heads/main` で公開。競合・通信断時はリモートの結果を先に確認し、強制 push や同じ版の作り直しをしない。
- `git ls-remote` の先端と公開コミット、`git status --short --branch` を確認。公開済みの検証だけなら、対象の配布3ファイルが公開コミットと一致する作業ツリーで `$checkArgs` を組み立て、次だけを実行する。

```powershell
pwsh -NoProfile -File $check @checkArgs -Published
```

`-Published` は HEAD と照合し、実際のクライアントの固定 URL から更新情報、MSI、SHA-256 ファイルを取得する。再インストールは行わない。旧版が返るなどキャッシュの遅延が疑われる場合はリモートのコミットを照合し、間隔を空けて読み取りのみ最大2回再試行する。署名やハッシュが違えば中止する。実 URL で合格するまでは「push 済み・配布確認未完了」と報告する。

最終報告には対象版、修正と配布のコミット、公開 MSI と更新情報へのリンク、試験済みファイルとの一致、旧版と同版の判定、実機試験の範囲、残った問題を含める。更新情報の署名と MSI 本体の署名を区別する。必要に応じ、3.35.6386.100 以降の自動更新有効端末では次回のサインイン時に確認でき、［CatJapaneseInput の更新］から手動確認もできると案内する。
