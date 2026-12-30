# CatJapaneseInput for Linux

Debian 13（amd64）で IBus を使うデスクトップ向けです。標準の Mozc と別の入力ソースとして登録され、辞書や設定も分かれます。Fcitx 5 用のアドオンは含みません。

## インストール

1. [Debian パッケージ](../dist/linux/ibus-catj_3.35.6393.102-1_amd64.deb)と[照合用ファイル](../dist/linux/ibus-catj_3.35.6393.102-1_amd64.deb.sha256)を同じフォルダーに保存します。
2. そのフォルダーで次のコマンドを実行します。`sha256sum` の結果が `OK` のときだけインストールしてください。パッケージは未署名です。

```sh
sha256sum -c ibus-catj_3.35.6393.102-1_amd64.deb.sha256 &&
sudo apt install ./ibus-catj_3.35.6393.102-1_amd64.deb
```

3. 作業を保存してログアウトし、再ログインします。GNOME では［設定］→［キーボード］→［入力ソース］で［日本語］の［CatJapaneseInput］を追加します。ほかの IBus 環境では `ibus-setup` の［インプットメソッド］から追加します。
4. テキストエディターで CatJapaneseInput を選びます。`nihongo` → 「にほんご」 → Space → 「日本語」 → Enter で確定します。もう一度 Space を押すと候補を選べます。`yu-chu-bu` で「YouTube」も試せます。

一覧に見つからないときは `ibus list-engine | grep catj-jp` を確認します。IBus のキャッシュが古い場合は、編集中の文字を確定してから `ibus write-cache` を実行し、再ログインします。

## 設定とプライバシー

アプリ一覧の［CatJapaneseInput の設定］または `/usr/lib/catj/mozc_tool --mode=config_dialog` で設定を開きます。ユーザー辞書ツールは `/usr/lib/catj/mozc_tool --mode=dictionary_tool` からも開けます。

- 変換と学習は端末内で行います。Windows 版と同じ追加辞書と Rust の文脈処理を使います。文脈モデルは同梱の動作確認用データで学習したものです。
- IBus が通常のテキスト欄または名前欄として通知し、前後の文章を返す場合に、カーソル前の最大 3 行と後ろの最大 2 行を利用します。アプリが入力内容を返さない場合も通常の変換は使えます。画面上のほかの場所は読みません。
- パスワード欄と PIN 欄ではキーをアプリに渡します。プライベート指定や端末などの欄では文脈と履歴の参照・学習を止めます。入力欄の種類はアプリから IBus への通知に依存します。
- CatJapaneseInput 独自の入力・訂正・単語履歴には、アプリが挿入結果を通知し、確定前後の文字が一致したものだけを追加します。保存先は `$XDG_CONFIG_HOME/catj/`（通常は `~/.config/catj/`）です。`catj-input-history.bin` と `.words` ファイルは libsodium で暗号化し、鍵はデスクトップの Secret Service に預けます。キーリングを利用できない間はディスクに書き込まず、未保存の学習はサーバーの終了で失われる場合があります。Mozc 自体の学習データとユーザー辞書は別管理です。
- ［プライバシー］で文脈の使用を停止したり、入力・変換履歴を消去したりできます。［変換に使った文脈を表示する］をオンにすると、IBus の補助テキストに対応した環境で文脈を確認できます。変換効率の記録は初期設定でオフです。有効にすると日付と数値を `catj-input-history.bin.efficiency` に記録します。

## 更新と削除

更新は新しい `.deb` を同じ方法でインストールして再ログインします。旧パッケージ `3.35.6391.100-1` と `3.35.6391.100-2` では、画面の版は `3.35.6391.102` でした。今回から画面・IBus・パッケージの版番号をそろえました。旧版から 3.35.6393.102 に更新した場合も、同じユーザーの履歴ファイル、キーリング、変換効率の記録をそのまま使えます。Windows 用の自動更新機能は動作しません。

3.35.6393.102 では、長い文章の一部だけを保持しているときに、同じ本文の再通知や後続テキストの長さの変化を確定と取り違えないようにしました。履歴の一括消去では、保存中に中断して残った一時ファイルも、ファイル名と暗号化形式の識別情報を照合して消去します。

削除する場合は別の入力ソースに切り替え、入力ソースの一覧から CatJapaneseInput を外して `sudo apt remove ibus-catj` を実行します。ユーザーごとの設定や辞書は残ります。学習履歴も消す場合は削除前に設定画面で消去してください。

## Rust の実装範囲

[共通コア](../native/mozc/rust/src/)は文脈の処理、候補の採点、訂正と単語の学習、確定までのキー数や候補順位の計測を担当します。`linux-ibus` 機能を有効にすると、[Linux 用の Rust モジュール](../native/mozc/rust/src/linux/)が IBus の周辺テキストの処理、確定と打ち直しの判定、libsodium を使った履歴の保存と復元、日別の変換効率の集計を担当します。

Mozc の変換エンジン、Qt の画面、IBus と Secret Service のネイティブ API との接続には C++ を使います。ビルドとインストール後の試験は Python で実行します。

## ソースからビルド

Debian 13 の x86-64 環境で、一般ユーザーとして実行します。Bazelisk または固定版 Mozc の `src/.bazeliskrc` にある Bazel 9.0.2、Rust と Cargo（検証版 1.99.1）、Unicode 17.0 対応の Node.js（検証版 24.22.3）を PATH に用意します。標準の Debian 13 にある Rust と Node.js は古いため、使用するバージョンを確認してください。

```sh
sudo apt install build-essential git ca-certificates python3 pkg-config unzip \
  libibus-1.0-dev libsecret-1-dev libsodium-dev qt6-base-dev
node -p process.versions.unicode
python3 tools/linux/build.py
```

Bazel を直接使う場合は `BAZEL=bazel python3 tools/linux/build.py` とします。メモリが足りないときは `--jobs 2` を指定できます。初回のビルドにはネットワーク接続と、実行可能な一時ディレクトリが必要です。

Rust 部分だけを試験する場合は、リポジトリのルートから次のコマンドを実行します。テストでは一時ファイルと試験用の鍵を使います。

```sh
cargo test --manifest-path native/mozc/rust/Cargo.toml --locked --offline --features linux-ibus
```

[固定版 Mozc](https://github.com/google/mozc/tree/a4541df29db443b49f81cf54665873b68fde9efa) を取得し、一時ディレクトリのコピーにパッチを適用します。`--mozc /path/to/mozc` で同じコミットの未変更チェックアウトも指定できます。[追加辞書の一覧](../native/mozc/dictionaries.txt)の順に辞書を組み込んで候補を採取し、文脈モデルを学習します。辞書の SHA-256、Rust と C++ のテスト、`test/fixtures/mozc-*.tsv` の変換結果を確認して `dist/linux/` にパッケージと SHA-256 を出力します。ビルドで入力ソースを登録することはありません。

## インストール後の自動試験

次の試験は仮のホームディレクトリ、D-Bus セッション、仮想画面を作り、[IBus の周辺テキスト通知](https://ibus.github.io/docs/ibus-1.5/IBusEngine.html#IBusEngine-set-surrounding-text)を使って変換・確定と保護欄の動作を確認します。2 本目は使い捨てのキーリングで履歴を保存し、変換効率の集計が実際の打鍵数と一致すること、プライベート欄での入力が加算されないことも確認します。

```sh
sudo apt install dbus-daemon xvfb xauth python3-gi gir1.2-ibus-1.0 gnome-keyring
/usr/bin/python3 test/linux/ibus_smoke.py
/usr/bin/python3 test/linux/ibus_smoke.py --keyring
```
