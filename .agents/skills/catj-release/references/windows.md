# Windows x64 版の準備と実機確認

`$version`、`$before`、`$skill` は [SKILL.md](../SKILL.md) で決めた値を使う。ここにある版番号や過去のログを次回の合格証明として流用しない。

## 新しくビルドする場合

1. `tools/mozc/catj-version.patch` で原本からの `BUILD_OSS` を変更。既存のチェックアウト向けに直前との差分 `catj-upgrade-<新ビルド>.patch` を作り、`tools/mozc/catj-upgrades.txt` の末尾に対応する `upgrade-<新ビルド>` を追加する。関連する本体パッチと移行用差分をそろえ、過去の移行経路を保持する。`test/stage-context-ime.test.ps1` の期待値と README の更新範囲・変更点を更新する。歴史的な試験データの版は一括置換しない。
2. 署名 PC では前回使ったパッケージ用 Mozc、学習済みモデル、必要なら原本のチェックアウトを確認する。README の既定は `..\mozc-catj` とその `src\catj\catj-model.bin`。この PC では `$HOME\cj15\cat`、`$HOME\cj15\catj-model.bin`、`$HOME\cj15\base` も確認する。`git -C $mozc rev-parse HEAD` とステージスクリプトの固定版、必要な Rust ターゲット、Bazel、WiX、.NET、Node.js、Visual Studio の環境を照合する。
3. この PC のローカル補助スクリプトがあれば内容と参照先を確認し、リポジトリ直下の同一 PowerShell セッションで次を使える。`bazelisk` はセッション内の関数なのでビルドを別の `pwsh` で起動しない。

```powershell
. .\cjb-win-1215\local-build.ps1
. .\cjb-win-1215\use-local-rust.ps1
& 'C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\Common7\Tools\Launch-VsDevShell.ps1' -SkipAutomaticLocation -Arch amd64 -HostArch amd64
Set-Location -LiteralPath $repo
$mozc = $cat
$build = @{ MozcCheckout = $mozc; ModelPath = $model; BaselineCheckout = $base }
```

標準のツールが使える場合は `$mozc` と `$build` に検出した値を設定する。原本を使わない場合は `BaselineCheckout` を省く。テストとビルドを順に行い、失敗時は先に原因を解消する。

```powershell
& .\test\stage-context-ime.test.ps1 -MozcCheckout $mozc
& .\tools\mozc\verify-context-ime.ps1 @build -PrepareUpdate
```

ビルドだけなら末尾の `-PrepareUpdate` を `-BuildMsi` に置き換える。後者ではログに出る `win32\installer\CatJapaneseInput64.msi` を版別に退避し SHA-256、ソースの差分、ビルド結果を残す。`cjb-build-<ビルド>` 配下のローカル記録はコミットしない。`-PrepareUpdate` は一時領域で旧版と新版の検証後、`dist` を更新する。インストールや push は含まない。

## すでに動作確認した MSI を使う場合

試験時の SHA-256 を検証記録から `$testedHash` に、対象 MSI のパスを `$testedMsi` に入れる。試験時点のソースが今回の変更に対応し、`$mozc\src\version.bzl` が対象版であることを確認する。手元のファイルだけから試験履歴を推定しない。証跡がないときは該当する試験を行い、確認できない範囲を明示する。

```powershell
$prepare = Join-Path $skill 'scripts/Prepare-TestedMsi.ps1'
$inputs = @{
    Version = $version
    MsiPath = $testedMsi
    TestedSha256 = $testedHash
    MozcCheckout = $mozc
    PreviousCommit = $before
}
& $prepare @inputs
```

これだけでは照合のみ。更新情報の作成まで依頼され、同版の配布物がまだなければ `& $prepare @inputs -PrepareUpdate` を実行する。リポジトリ内の `Test-CatjMsi` と `New-CatjUpdate` など4つの関数を使い、検証済みと同じ MSI だけを署名処理に渡す。関数の名前、引数や前提が変更されていたら現行の実装に合わせて見直す。再ビルドしてハッシュが変わった場合は新しい MSI を試験対象として扱う。

## 実機確認を依頼された場合

- README の新規・上書き・自動更新相当の試験を、使える隔離環境と許可された実機の範囲で行う。実機を初期化したり、確認だけのために旧版へ戻したりしない。すでに同じ MSI で確認済みなら結果を再利用する。
- 旧版の製品登録、更新ツール、サーバーの版・PID、既定と使用中の日本語入力を記録する。MSI の SHA-256 と ProductVersion を確認してから、許可された上書きでは `msiexec.exe /i "<MSI絶対パス>" /passive /norestart /L*v "<ログ絶対パス>"` を用い、終了を待つ。UAC が必要な場合は Windows の管理者確認に従う。1602 は中止、3010 は再起動要求として記録し、無断再起動や繰り返しの昇格要求はしない。
- 更新後の製品登録、8ファイルの版と SHA-256、サーバー・候補表示・キャッシュサービス、32/64 ビット TSF の登録と動作、更新ツールの `--auto` 起動登録を確認。`test/installed-input-method.test.ps1` はインストールを開始した対話ユーザーのデスクトップで実行する。WiX で展開した信頼できる MSI には `test/upgrade-files.test.ps1`、新規と更新の2環境には `test/compare-installed-ime.ps1` が使える。
- このプロジェクトではメモ帳は既定の試験から外す。入力確認にはテスト専用セッションを使い、対象サーバーの版・PID を照合して各キーに `catj_private_input=true` を設定する。`nihonngo` → 「にほんご」→ Space で「日本語」→ Enter で確定し、未確定文字列が空になることを確認する。ローカルに `cjb-build-6389/verify-installed-server.cc` と `verify-tip-payload.cc` がある場合は参考にし、版・対象パス・ビルド条件を今回に合わせる。サーバー試験とアプリ経由の TSF 入力試験を区別して報告する。
