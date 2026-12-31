# CatJapaneseInput

CatJapaneseInput は、Windows 11 と Linux 向けの日本語入力ソフトです。前後の文章を手がかりに変換し、選び直した表記を覚えて、似た文脈で優先します。

## Linux 版（Debian 13・amd64・IBus）

**[Linux 版 3.35.6393.102-1 をダウンロード](https://raw.githubusercontent.com/azusanakano/CatJapaneseInput/main/dist/linux/ibus-catj_3.35.6393.102-1_amd64.deb)** ・ [SHA-256](dist/linux/ibus-catj_3.35.6393.102-1_amd64.deb.sha256) ・ [インストール、履歴の保存条件、ビルド手順](docs/linux.md)

ダウンロードしたフォルダーで `sudo apt install ./ibus-catj_3.35.6393.102-1_amd64.deb` を実行し、再ログイン後に入力ソースから［日本語］→［CatJapaneseInput］を選びます。既定の入力方式は変更しません。

## Windows 版のダウンロード

> 3.35.6383.100 では、入力欄がプライベートに切り替わった直後に、以前の通常欄の判定で入力履歴を参照する可能性があります。3.35.6386.100 には [6384 の修正](reviews/response-2026-12-16.md)と[候補採点の最適化](reviews/2026-12-17/performance.md)が含まれます。

**[Windows 11（x64）版 3.35.6395.100 をダウンロード](https://raw.githubusercontent.com/azusanakano/CatJapaneseInput/main/dist/CatJapaneseInput-3.35.6395.100/CatJapaneseInput-3.35.6395.100-Windows-x64-unsigned.msi)** ・ [SHA-256](dist/CatJapaneseInput-3.35.6395.100/CatJapaneseInput-3.35.6395.100-Windows-x64-unsigned.msi.sha256) ・ [署名付き更新情報](dist/latest-x64.txt)

Windows 版 3.35.6395.100 では、「のーべるへいわしょう」の先頭候補を「ノーベル平和賞」に修正しました。「もとにもどしてください。」は「元に戻して下さい。」に変換でき、次の候補で「元に戻してください。」も選べます。「元に戻したい」「設定を元に戻します」などの変換も改善しました。

Windows 版 3.35.6394.100 では、「えをかくようのかみ」の先頭候補を「絵を書く用の上」から「絵を描く用の紙」に修正しました。「手紙を書く用の紙」では引き続き「書く」を使います。

3.35.6383.100～3.35.6385.100 をお使いの場合は、今回だけ手動で上書き更新してください。[過去の配布ファイル](dist/)も参照できます。

お使いの PC が対象か確認するには、スタートメニューから［設定］→［システム］→［バージョン情報］を開きます。［Windows の仕様］に「Windows 11」、［システムの種類］に「x64 ベース プロセッサ」と表示されていれば対象です。 [Microsoft の確認手順](https://support.microsoft.com/ja-jp/windows/experience/find-information-about-your-windows-device)

## インストール・上書き更新する

1. 変換中の文字を確定し、作業中の文書を保存します。CatJapaneseInput の設定や辞書ツールを開いている場合は閉じます。旧版を先にアンインストールする必要はありません。
2. ダウンロードした MSI をダブルクリックし、画面の案内に沿って進めます。
3. 3.35.6387.100 以降では、新規インストールまたは上書き更新が完了すると、実行したユーザーの**既定の入力方式**と**現在使用中の入力方式**が CatJapaneseInput に切り替わります。ほかの IME も引き続き使えます。入力モードが `A` の場合は、下の手順でひらがなに切り替えてください。

切り替えはインストール完了時に一度だけ行います。通常のサインインや修復のたびに既定を変更することはありません。上書き更新では変換サーバーと候補表示が自動で起動します。更新前から開いていたアプリには、開き直したときに新しい入力モジュールが反映されます。

インストールには管理者権限が必要です。このファイルは未署名のため、Windows に「発行元を確認できません」などと表示される場合があります。

通常の更新では Windows の再起動は不要です。使用中のファイルを置き換えられず、再起動が案内された場合は作業を保存してから Windows を再起動してください。

## 変換効率を記録する

3.35.6390.100 以降では、設定の **［プライバシー］→［変換効率の記録と表示…］** で **［変換効率を記録する］** をオンにします。初期設定はオフです。変更はすぐに反映され、オンにした後に Windows から確定を確認できた入力を集計します。過去の履歴は集計に使いません。

3.35.6391.100 では、空白・変換キーで候補を選び直したときのキー数と初回変換の集計、修飾キーなどを挟んだときの予測候補の集計を修正しました。更新前の集計値はそのまま残ります。

記録した直近30日分の日別と合計を表示します。合計の割合は全期間の該当件数から求めます。対象がない欄は「—」です。各率にマウスを合わせると分子と分母が分かります。

| 表示 | 集計方法 |
| --- | --- |
| 確定数・文字数 | 確定通知を確認した回数と文字数（Unicode コードポイント）。1回の確定に複数の文節が含まれる場合があります。 |
| キー/文字 | 確定までに IME が処理したキー操作数を確定文字数で割ります。変換・選択・確定のキーを含み、マウス操作は数えません。次の文字を打って前の語を確定したときは、そのキーを次の入力に含めます。 |
| 初回変換 | 空白・変換キーで変換した確定のうち、最初の変換結果と確定文全体が一致した割合です。変換を取り消して読みの編集に戻った場合、取り消した候補は比較に使いません。 |
| 予測1位・予測上位3件 | 変換・確定の直前に予測が表示された確定のうち、確定文が1位または上位3件にあった割合です。選択せずに同じ語を確定した場合も含みます。 |
| 学習語・うち語の関係 | 予測上位3件とトライ木の先頭候補の両方に一致した件数と、そのうち直前の語との学習記録もあった件数です。学習が順位を上げたかどうかは区別しません。 |

記録には文脈の利用と履歴の学習が必要です。シークレットモードや保護された入力欄は対象外です。統計は同じ Windows ユーザーの `%USERPROFILE%\AppData\LocalLow\CatJapaneseInput\catj-input-history.bin.efficiency` に保存します。記録の設定と日付、集計値のみで、入力文、候補、個々のキーは保存しません。記録を止めても集計は残ります。［集計を消去…］で学習内容を残して集計だけを消去できます。入力・変換履歴を削除すると集計も消えます。

## 自動更新

3.35.6386.100 から、Windows へのサインイン時に自動更新します。初期設定はオンです。新しい版がある場合だけ MSI をダウンロードし、検証後にインストールを開始します。Windows が管理者の許可を求めた場合は、変換中の文字を確定してから許可してください。許可を取り消した場合やオフラインの場合は、次回のサインイン時に再確認します。

スタートメニューの **［CatJapaneseInput の更新］** で、自動更新のオン・オフをユーザーごとに切り替えられます。［今すぐ更新を確認］は、自動更新をオフにしていても使えます。

3.35.6386.100～3.35.6394.100 をお使いの場合は、3.35.6395.100 に自動更新できます。更新が完了すると、既定と使用中の日本語入力が CatJapaneseInput に切り替わります。

更新ツールは GitHub の `raw.githubusercontent.com` から[署名付き更新情報](dist/latest-x64.txt)と対象の MSI を取得します。通信時に IP アドレスなどが GitHub に伝わります。入力内容、辞書、学習履歴は送信しません。更新情報の署名と MSI の SHA-256 が一致しない場合はインストールを中止します。

## メモ帳で試す

1. スタートメニューから［メモ帳］を開き、文字を入力する場所をクリックします。
2. 別の入力方式が選ばれている場合は、Windows ロゴキーを押しながらスペースキーを押し、一覧から［CatJapaneseInput］を選びます。
3. タスクバー右下の入力モードが `A` の場合は、右クリックして［ひらがな］を選びます。
4. キーボードで `nihongo` と打つと「にほんご」と表示されます。スペースキーで「日本語」に変換し、Enter キーで確定します。別の候補を選ぶには、変換中にもう一度スペースキーを押して候補を表示します。

一時的にほかの入力方式に戻すには、Windows ロゴキーとスペースキーで選べます。既定を変更するには、［設定］→［時刻と言語］→［入力］→［キーボードの詳細設定］で［既定の入力方式の上書き］を変更します。 [Microsoft の入力切り替え手順](https://support.microsoft.com/ja-jp/windows/hardware/input-devices/manage-the-language-and-keyboard-input-layout-settings-in-windows)

## 開発者向け情報

Windows 版 3.35.6393.100 では、履歴の圧縮・暗号化とファイル操作、変換効率の集計・保存、入力欄ごとの文脈利用・学習の判定を Rust に移しました。消去対象の履歴ファイルがロックされたまま終了しても、消去後の学習履歴をロック解除後に復元できます。[Windows の実装とテスト方法](#windows-rust)と[Linux の実装とビルド手順](docs/linux.md)を参照してください。

### Codex で catj-release を使う

Codex でこのリポジトリのルートを開き、チャットで `$catj-release` に続けて、どこまで進めるかを指定します。[スキル本体](.agents/skills/catj-release/SKILL.md)はリポジトリに同梱されているので、個人用フォルダーへのコピーは不要です。

| 目的 | Codex への依頼例 |
| --- | --- |
| 配布の準備だけ | `$catj-release で今回の修正を次の版に反映し、MSI と署名済みの更新情報を dist に用意して。インストールと公開はしないで。` |
| 実機確認から公開まで | `$catj-release で次の版をビルドし、この PC に上書きインストールして動作確認して。合格したら修正と配布ファイルを GitHub の main にプッシュし、公開 URL から自動更新できるか確認して。` |
| 手元の配布物を検証 | `$catj-release で直前の配布版から手元の最新版に更新できるか、オフラインで確認して。` |
| 公開後の再確認 | `$catj-release で公開 URL から更新情報と MSI を取得し、旧版の更新ツールで署名、SHA-256、更新判定だけを確認して。` |

実機で確認済みの MSI を使う場合は、対象の版、MSI のパス、試験時に記録した SHA-256 を添えてください。[Windows での準備と実機確認](.agents/skills/catj-release/references/windows.md)に沿って、再ビルドせずに同じファイルを配布できます。

更新情報の署名には、既存の署名鍵を使える Windows アカウントが必要です。[配布物の検証](.agents/skills/catj-release/scripts/Test-CatjRelease.ps1)には PowerShell 7.4 以上、WiX 5、.NET Framework の x64 版コンパイラーを使います。検証だけなら秘密鍵は不要で、インストールや公開も行いません。

<details>
<summary>ビルド・開発・変換テスト・自動更新の配布手順を表示する</summary>

[設計書 v0.4](local-japanese-ime-design.md)に沿った Windows 11 x64 向けローカル日本語入力の試作です。現在は Mozc の候補採取、固定候補での文脈比較、小型モデルの学習と推論、編集プロトコルの故障注入を実行できます。

## すぐに試す

Unicode 17.0 データを含む Node.js が必要です。Node.js 24.22.1（ICU 78.3）で検証しています。

```powershell
node --test
node tools/evaluate.mjs test/fixtures/candidates.jsonl
```

同梱の3件は手製の候補です。「回答／解凍」は二行前だけが異なり、3行の再出現スコアで基準の1/2件から2/2件になります。「橋／箸」は候補を1位に移した場合に下キー1回が減ることを確認します。

## 固定版 Mozc から候補を採る

Mozc を別のディレクトリに取得し、設計書指定の `a4541df29db443b49f81cf54665873b68fde9efa` をチェックアウトします。Windows の依存関係を準備して、Mozc の `src` から下記を実行します。[固定版 Mozc の Windows ビルド手順](https://github.com/google/mozc/blob/a4541df29db443b49f81cf54665873b68fde9efa/docs/build_mozc_in_windows.md)

```powershell
bazelisk build --config release_build --platforms=//:windows-x86_64 //converter:converter_main //data_manager/oss:mozc.data
```

評価用の読みと許容表記を、UTF-8 の `samples.jsonl` に1行1件で書きます。`context` は確定済みの左側テキストです。省略すると未取得として扱います。取得範囲の左端が途中で切れている場合は `leftClipped: true` を指定します。

```jsonl
{"id":"chopsticks","mode":"conversion","reading":"はし","context":"箸を用意します。","acceptedTexts":["箸"]}
{"id":"thaw","mode":"prediction","reading":"かいと","context":"肉を解凍します。\n作業は明日進めます。\n","acceptedTexts":["解凍"]}
```

このリポジトリから実行します。例では Mozc を隣の `mozc` に置いています。出力パスには新しいファイル名を指定します。

```powershell
$mozcCheckout = '..\mozc'
node tools/mozc/capture.mjs $mozcCheckout "$mozcCheckout\src\bazel-bin\converter\converter_main.exe" "$mozcCheckout\src\bazel-bin\data_manager\oss\mozc.data" samples.jsonl --output capture.jsonl
node tools/evaluate.mjs capture.jsonl
```

採取では変換に `CONVERSION`、予測に `SUGGESTION` を使い、1件ずつ入力状態を初期化します。一時プロファイルと一時ログディレクトリを作り、履歴学習を無効にします。出力には候補ID、文節、順位、属性、辞書とバイナリの SHA-256 が入ります。読みには ASCII の空白と制御文字を使えません。失敗した変換要求は `candidateStatus: "no-result"` として残します。[固定版 Mozc の converter_main](https://github.com/google/mozc/blob/a4541df29db443b49f81cf54665873b68fde9efa/src/converter/converter_main.cc)

Windows では UTF-8 のフラグファイルを使い、日本語を含むパスを固定版 Mozc に渡します。ビルド済みのチェックアウトを指定すると、通常のテストに加えて、実際の変換器を使う日本語パスの回帰テストも実行します。

```powershell
$env:CATJ_MOZC_CHECKOUT = (Resolve-Path $mozcCheckout).Path
node --test
```

## Windows x64 用の TSF 試作パッケージ

[英字表記](native/mozc/english-dictionary.tsv)、[カタカナ英語用語](native/mozc/katakana-english-terms-dictionary.tsv)、[漫画の技名](native/mozc/manga-dictionary.tsv)、[過去の事件の通称・関連語](native/mozc/incident-dictionary.tsv)、[統計用語](native/mozc/statistics-dictionary.tsv)の各一覧を変換辞書に組み込みます。`ゆーちゅーぶ`、`ユーチューブ`、`ﾕｰﾁｭｰﾌﾞ` などの読みを入力して Space を押すと、`YouTube` を選べます。`ぐろっく` → `Grok`、`ぷれみあむ` → `Premium`、`くうひけん` → `空飛拳`、`らせんがん` → `螺旋丸` も同じ手順です。一覧の列は、ひらがなの読み、左品詞ID、右品詞ID、変換コスト、変換後の表記の順です。全角と半角のカタカナの読みはビルドの準備時に生成されます。

社名の英字表記も選べます。`えねおす`、`エネオス`、`ｴﾈｵｽ` → `ENEOS` のほか、`あいしん` → `AISIN`、`いんぺっくす` → `INPEX`、`じゃぺっくす` → `JAPEX`、`でんそー` → `DENSO`、`ろーむ` → `ROHM` を登録しています。[ENEOS](https://www.eneos.co.jp/company/outline.html)・[AISIN](https://www.aisin.com/jp/profile/outline/)・[INPEX](https://www.inpex.com/company/profile.html)・[JAPEX](https://www.japex.co.jp/company/overview/profile/)・[DENSO](https://www.denso.com/global/en/corporate-info/)・[ROHM](https://www.rohm.co.jp/company/about/profile)

提供された `listed_companies_jp_us_cn_dictionary.txt` の日本・米国・中国の351件の読みと表記を変換対象にしています。たとえば `らいんやふー` → `LINEヤフー`、`くらうどすとらいく` → `CrowdStrike`、`しゃおみ` → `Xiaomi` を選べます。[上場企業の変換辞書](native/mozc/listed-companies-dictionary.tsv)

技名は『忍空』『ドラゴンボール』『NARUTO』『幽☆遊☆白書』『北斗の拳』から18語を登録しています。表記の確認先は、[忍空の紹介](https://animestore.docomo.ne.jp/animestore/CP/CP00000558)、[忍空の技名一覧](https://mangapedia.com/NINKU%E2%88%92%E5%BF%8D%E7%A9%BA%E2%88%92-rev9i7qts)、[ドラゴンボール公式](https://dragon-ball-official.com/news/01_3039.html)、[NARUTO公式](https://naruto-official.com/news/01_1429)、[幽☆遊☆白書の公式コラボ資料](https://am.bandainamco-am.co.jp/documents/news/2018/05/20180529_14-P-015.pdf)、[北斗の拳公式・ケンシロウ](https://hokuto-no-ken.jp/hokuto_archives/kenshiro)と[ラオウ](https://hokuto-no-ken.jp/hokuto_archives/raoh)です。

過去の事件の通称や関連語を161件登録しています。`えんてん` → `円天`、`えんてんじけん` → `円天事件`、`あぐらぼくじょう` → `安愚楽牧場`、`ぐりこもりながじけん` → `グリコ・森永事件` などを選べます。表記の確認に用いた主な資料は、[国民生活センター50周年記念誌](https://www.kokusen.go.jp/pdf_dl/commemorative/50th_main.pdf)、[内閣府消費者委員会の建議](https://www.cao.go.jp/consumer/iinkaikouhyou/2019/0830_kengi.html)、[警察白書](https://www.npa.go.jp/hakusyo/h12/h120101.html)です。

提供された `past_incidents_proper_nouns_dictionary.txt` から、`きんみらいつうしん` → `近未来通信事件`、`まうんとごっくす` → `Mt.Gox`、`あるけごす` → `Archegosショック` などの読みと表記を収録しています。[事件関連語の変換辞書](native/mozc/incident-dictionary.tsv)

犯罪統計、標本調査、推定・検定などの統計用語を55件登録しています。`あんすう` → `暗数`、`けっそくち` → `欠測値`、`きむかせつ` → `帰無仮説`、`たいすうゆうど` → `対数尤度` などを選べます。主な表記は公的資料で確認しました。[法務省の犯罪被害実態（暗数）調査](https://www.moj.go.jp/housouken/houso_houso27.html)、[総務省統計局の統計的推定と統計的仮説検定](https://www.stat.go.jp/naruhodo/11_tokusei/kentei.html)、[内閣府の欠測値補完に関する調査研究](https://www.esri.cao.go.jp/jp/stat/report/report_all_detail.pdf)

Windows 版と Linux 版のビルドでは、[追加辞書の一覧](native/mozc/dictionaries.txt)の順に各ファイルを読み込みます。[語の組み合わせを登録した辞書](native/mozc/phrase-dictionary.tsv)の[予測・変換テスト](test/fixtures/mozc-phrase-conversion.tsv)では「手紙を書く用の紙」との使い分けや、「絵をかく」「人形用の髪」への選び直しも確認します。

固定版の原本から候補を採取した後、別の TSF プロファイルを持つ CatJapaneseInput としてビルドできます。パッチで TSF のクラスとプロファイル、MSI のアップグレード識別子、IPC、サービス、設定と学習データの保存場所を分けます。

MSVC v143、x86/x64 の ATL、Windows 11 SDK、CMake、Python 3.12 以上、.NET SDK、Bazelisk を用意します。モデルを組み込む場合は Rust と Cargo（検証版 1.100.1）も PATH に追加し、`rustup target add x86_64-pc-windows-msvc i686-pc-windows-msvc` で両方のターゲットを用意します。辞書だけの準備には Rust は不要です。次の例は、このリポジトリの隣に未改修の Mozc がある場合です。

```powershell
$mozcCheckout = (Resolve-Path '..\mozc').Path
$identityPatch = (Resolve-Path 'tools/mozc/catj-brand.patch').Path
if ((git -C $mozcCheckout rev-parse HEAD) -ne 'a4541df29db443b49f81cf54665873b68fde9efa') {
    throw 'Mozc のコミットが設計書と一致しません'
}
.\tools\mozc\stage-context-ime.ps1 -MozcCheckout $mozcCheckout
git -C $mozcCheckout apply --check --index --whitespace=error $identityPatch
if ($LASTEXITCODE -ne 0) { throw 'CatJapaneseInput のパッチ適用前チェックに失敗しました' }
git -C $mozcCheckout apply $identityPatch
if ($LASTEXITCODE -ne 0) { throw 'CatJapaneseInput のパッチ適用に失敗しました' }

Push-Location (Join-Path $mozcCheckout 'src')
try {
    python build_tools/update_deps.py
    if ($LASTEXITCODE -ne 0) { throw '依存関係の準備に失敗しました' }
    python build_tools/build_qt.py --release --confirm_license --target_arch=x64
    if ($LASTEXITCODE -ne 0) { throw 'Qt のビルドに失敗しました' }
    bazelisk build package --config release_build --platforms=//:windows-x86_64
    if ($LASTEXITCODE -ne 0) { throw 'Windows パッケージのビルドに失敗しました' }
} finally {
    Pop-Location
}
```

成果物は Mozc の `src/bazel-bin/win32/installer/CatJapaneseInput64.msi` です。TSF 登録には管理者権限を使います。メモ帳で CatJapaneseInput とひらがなモードを選び、`n i h o n n g o` を個別に押し、`にほんご` が未確定入力として出ることを確認します。Space で `日本語` に変換し、Enter で確定します。

Bazel がシンボリックリンク作成権限で停止する場合は、起動オプションの `--nowindows_enable_symlinks` を `build` の前に付けます。Bazel 9.0.2 はこの設定で対象ファイルのコピーを使います。

## 入力カーソル周辺の文脈を使う INT8 試作

> 3.35.6383.100 の再ビルド版では、モデル推論・訂正履歴・確定追跡に加え、文脈の抽出、候補順位の決定、履歴の保存と復元を Rust に移行しました。32 ビット・64 ビットの入力モジュールでも再入力の判定と小窓の表示位置の計算に Rust を使います。

Windows 11 で、未確定の文字を Space または専用の「変換」キーで変換するときに周辺の文章を使います。読み取りに対応する入力欄では、未確定範囲の前から3論理行、後ろから2論理行までを取得します。文脈の設定で欄外を有効にすると、同じウィンドウの表示中の本文から、入力カーソルに近い最大2行も候補の採点に使います。アプリが公開する文字データを端末内で扱い、書記素境界と NFC の処理には同梱の utf8proc を使います。モデルは変換サーバー内で辞書データの SHA-256 と照合します。[文脈の設計書](docs/superpowers/specs/2026-11-28-caret-context-design.md)・[utf8proc v2.11.3](https://github.com/JuliaStrings/utf8proc/releases/tag/v2.11.3)

左側の文脈には、入力欄から読めた本文を優先します。Windows の同期読み取りが遅いときは取得上限を UTF-16 で256単位から64、20へと縮め、速くなると段階的に戻します。本文を取得できなかったときは、同じ入力欄で直前に確定した文字列の末尾（UTF-8 で最大768バイト）を使います。確定位置と未確定範囲の先頭が一致することを確認し、フォーカスの移動や外部からの編集で同じ欄の一時記録を破棄します。

入力中の AI 予測では、入力済みの読み全体に対応する候補を、確定済みの入力履歴を文脈として比較します。Space／変換キーによる手動変換では、変換対象の文節の前後にある未確定文も採点に加え、周辺の文脈が空の場合は入力履歴も候補の比較に使います。

3.35.6388.100 では、入力中の予測に長期の単語履歴も使います。変換せずに確定したひらがなも含め、確定を確認できた文節の読みと表記をトライ木に最大10万組、同じ読みにつき最大8件まで記録します。使用回数と最終使用順に加えて、直前に確定した表記を各組につき最大3種類とその回数だけ記録します。入力欄が変わると前の欄とのつながりを切ります。

3.35.6389.100 では、同じ読みの9件目で保存件数がずれる不具合を修正しました。同じ読みの中で最も長く使っていない表記を入れ替えます。起動時の読み込み中に削除できた単語も、以前のファイルから復活しないようにしました。

同じ入力欄でカーソルを移動したり、ほかの操作で文章を編集したりすると、移動前の語を直前語として予測や学習に使わなくなりました。打ち直しによる誤変換の訂正は引き続き学習します。Windows の編集通知を処理中に入力先が切り替わったときも、古い通知が新しい入力先の状態を書き換えないようにしました。[修正内容と検証結果](reviews/review-2026-12-19-tsf.md)も公開しています。

読みの先頭が一致する候補を最大8件参照し、直前の語との組み合わせや読みの一致を考慮して、予測候補に最大1件反映します。例えば「シャツ」の後は「洗濯」、「項目」の後は「選択」を優先できます。ユーザー辞書などの固定候補は保護します。手動変換ではトライ木を検索しません。

入力履歴には、直近の確定入力を UTF-8 で最大 32 KiB（32,768 バイト）保持します。改行もバイト数に含め、上限を超えた分は古い側から文字単位で取り除きます。保持した履歴全体をモデルの採点と候補表記の照合に使います。履歴は XPRESS で圧縮し、Windows ユーザー単位の DPAPI で暗号化して `%USERPROFILE%\AppData\LocalLow\CatJapaneseInput\catj-input-history.bin` に保存します。保護された入力欄、シークレットモード、文脈無効時は履歴の追加と参照を停止します。既存の学習履歴を削除する操作で、この履歴も削除できます。

単語履歴は同じフォルダーの `catj-input-history.bin.words` に別途圧縮・暗号化し、バックグラウンドでまとめて保存します。読みはひらがなと長音符、表記は日本語の文字に限定します。履歴を使った予測をオフにすると単語履歴の学習と参照を停止します。読み取り専用時は学習しません。入力・変換履歴または予測履歴を削除すると単語履歴も消えます。

起動時に履歴を読み取れない場合は、既存ファイルへの保存を保留します。一時的な失敗は再試行し、復旧するとその間の確定入力と訂正を一度だけ合流させます。終了まで復旧しない場合や未対応形式の場合、その間に追加した内容は終了時に失われます。破損と判定した記録は次の保存で置き換えます。明示的な削除は復旧よりも優先します。設定画面での削除は入力・変換履歴と予測履歴を個別に実行し、成功を確認できなかった項目だけを再試行できます。

確定通知が前後した場合は、最大8件の確定結果を照合し、入力順に保存します。次の確定またはセッション終了までに先行通知が届かなかった場合は、未確認の文字列を飛ばし、確認できた文字列から履歴を区切ります。ファイルの保存に失敗すると、追加入力がなくても最長30秒の間隔で再試行します。終了時の最後の保存にも失敗した場合は、未保存分が失われます。

かな漢字変換で先頭から別の候補を選び直して確定すると、訂正の読み、選び直す前後の表記、同じ変換中の前後の読みを最大256件まで端末に記憶します。たとえば「品位を維持でも保つ」の「維持でも」を「意地でも」に選び直すと、次に同じ読みと周囲の条件で両方が候補にある場合に「意地でも」を優先します。訂正の履歴は確定入力の履歴と同じファイルに暗号化して保存します。履歴を使うだけの設定では保存済みの訂正を参照し、学習履歴の削除で訂正も消去します。[nagamochi-v1 の履歴検索と干渉対策](https://zenn.dev/azookey/articles/1f566c7167b6e4)

同じ読みと前後の読みで、以前の訂正によって「橋」から「箸」が先頭になり、そこで「端」を選んだ場合、次に「橋」が先頭で「端」も候補にあれば「端」を優先します。前後の読みの一部だけが一致した場合には、別の意味で使われた語への誤適用を減らすため、訂正を見送る場合があります。[合成40例での比較](docs/benchmarks/correction-evaluation.md)

3.35.6381.100 からは、確定後の打ち直しも訂正として覚えます。たとえば「維持」を確定した後、同じ入力欄でその文字を消し、同じ位置に「いじ」と打って「意地」を確定すると、「維持」から「意地」への訂正を記録します。直前に確定した文の末尾だけを消した場合や、範囲を選択して上書きした場合も照合します。入力欄から編集位置を確認でき、元と打ち直し後の読み・文節の区切りが対応し、1文節だけ表記が変わったときに学習します。[打ち直しによる訂正の再現テスト](test/fixtures/mozc-retyped-correction.tsv)

候補採取に使う固定版の未改修チェックアウトと、パッケージ用のチェックアウトを用意します。追加辞書を組み込んだ `mozc.data` を先に作り、その辞書で候補を採取してモデルを学習します。追加辞書を変更すると辞書の SHA-256 が変わるため、この手順でモデルを作り直します。入力ファイルは動作確認用の合成データです。

```powershell
$baselineCheckout = (Resolve-Path '..\mozc').Path
$mozcCheckout = (Resolve-Path '..\mozc-catj').Path
.\tools\mozc\stage-context-ime.ps1 -MozcCheckout $mozcCheckout
Push-Location (Join-Path $mozcCheckout 'src')
try {
    bazelisk --nowindows_enable_symlinks build --config=release_build --platforms=//:windows-x86_64 //data_manager/oss:mozc.data
    if ($LASTEXITCODE -ne 0) { throw '追加辞書のビルドに失敗しました' }
} finally {
    Pop-Location
}
$converter = Join-Path $baselineCheckout 'src/bazel-bin/converter/converter_main.exe'
$dictionary = Join-Path $mozcCheckout 'src/bazel-bin/data_manager/oss/mozc.data'
node tools/mozc/capture.mjs $baselineCheckout $converter $dictionary native/mozc/smoke-training-input.jsonl --output train-capture.jsonl
node tools/train.mjs train-capture.jsonl smoke-model.json --epochs 480 --seed 9
node tools/mozc/export-model.mjs smoke-model.json catj-model.bin
.\tools\mozc\stage-context-ime.ps1 -MozcCheckout $mozcCheckout -ModelPath catj-model.bin
```

モデルの評価とバイナリ変換には、2 MiB 以下の UTF-8 JSON を使用します。`export-model.mjs` は既存の出力ファイルを上書きしません。

ステージングはモデルのヘッダー、尺度、重みを検査し、一時フォルダーでパッチとコピー対象を準備してから反映します。Git 管理領域の `catj-staged-files.json` にコピーしたファイルの SHA-256 を記録します。手作業で変更したファイルや出所を確認できない旧版がある場合は、上書きを止めます。必要なファイルを別の場所に退避するか、新しいチェックアウトを使ってください。

上記の Windows ビルド手順で依存関係と Qt を準備し、このリポジトリのルートで次のコマンドを実行します。PowerShell 7 と Bazelisk を使います。

```powershell
pwsh -NoProfile -File .\tools\mozc\verify-context-ime.ps1 -MozcCheckout $mozcCheckout -ModelPath .\catj-model.bin -BaselineCheckout $baselineCheckout -BuildMsi
```

検証スクリプトは Rust の単体テストを行い、パッケージ用チェックアウトに変更を2回適用します。辞書とモデルの SHA-256 の対応、C++ と Rust の結合、Node.js のテスト、`test/fixtures/mozc-*.tsv` の変換結果を確認します。各 TSV には別々の一時プロファイルを使います。`-BaselineCheckout` は未改修の変換器を使う採取テスト用です。`-BuildMsi` を付けると最後に MSI を作成し、製品名、製品バージョン、x64 の指定、製品の8ファイルの名前とバージョン、旧版の検出、サーバーの停止・起動、再起動の条件、入力方式の切り替え順序と実行条件、自動更新の登録を確認して MSI の SHA-256 を表示します。インストールは行いません。

入力方式の切り替えには、MSI に埋め込んだ [SelectInputMethod.cs](native/mozc/installer/SelectInputMethod.cs) を使います。TSF 登録の完了後に、[既定の入力方式を設定](https://learn.microsoft.com/ja-jp/windows/win32/tsf/setdefaultlayoutortip)し、[現在のデスクトップで有効化](https://learn.microsoft.com/ja-jp/windows/win32/api/msctf/nf-msctf-itfinputprocessorprofilemgr-activateprofile)します。サービスアカウントや非対話環境は対象外です。Windows が切り替えを拒否した場合も、本体のインストールは維持します。

実機での確認には、別の IME を既定と使用中の入力方式にしてからインストールします。手動で切り替える前に、同じデスクトップで `pwsh -NoProfile -File .\test\installed-input-method.test.ps1` を実行してください。Windows の既定の上書き設定、日本語の既定プロファイル、使用中のキーボードを読み取り、設定を変更せずに照合します。

配布前には、隔離した Windows 環境で、新規インストールと 3.35.6383.100～3.35.6394.100 からの上書き更新をそれぞれ試します。3.35.6386.100～3.35.6394.100 からは自動更新と同じ `msiexec.exe /i "<新版の MSI>" /passive /norestart` でも試し、上記の入力方式のテストを実行します。再起動せずに、更新後の `catj_server.exe` のプロセス ID と版が変わったこと、新しく開いたメモ帳で変換できることを確認します。各環境の `catj_server.exe` と、版番号が先頭に付いた `mozc_tip32.dll`、`mozc_tip64.dll`、`catj_update.exe` を別々のフォルダーにコピーし、4ファイルの版番号と SHA-256 を照合します。

```powershell
pwsh -NoProfile -File .\test\compare-installed-ime.ps1 -FreshDirectory .\fresh -UpgradedDirectory .\upgraded -ExpectedVersion 3.35.6395.100
```

Windows の `session_handler_main --test` では、ビルド中の CPU 負荷に左右されず候補順位を検証できるよう、文脈・入力履歴・訂正履歴による採点の時間制限を外します。期限切れ時に元の候補順を保つ動作は C++ のテストで検証します。通常の実行と製品版では従来の時間制限が有効です。

Mozc 本体への変更は `tools/mozc` の機能別パッチに、独自の処理は `native/mozc` に置いています。固定コミットの原本と、従来の 6381～6394 用パッチを最後まで適用した環境から更新できます。それ以前の作業用ツリーを残す場合は、新しいチェックアウトを用意してください。適用処理だけを検証するには `pwsh -NoProfile -File .\test\stage-context-ime.test.ps1 -MozcCheckout $mozcCheckout` を実行します。指定したリポジトリの Git オブジェクトを参照し、一時ディレクトリで新規適用、再適用、旧版からの更新を試します。

### 自動更新の配布手順

自動更新でダウンロードできる MSI の上限は 100 MiB です。上限を超えた場合や更新情報の差し替えに失敗した場合、署名スクリプトは既存の `latest-x64.txt` を残して停止します。

モデル入りの Windows x64 パッケージで利用できます。更新ツールは Windows 11 付属の .NET Framework コンパイラーでビルドされます。配布時には [Windows Installer が比較する先頭3項目](https://learn.microsoft.com/ja-jp/windows/win32/msi/productversion)のいずれかを増やしてください。4項目目だけの変更は自動更新の対象外です。

#### 署名用 PC で更新ファイルを作成する

3.35.6386.100 を署名した PC に同じ Windows アカウントでサインインします。PowerShell 7 で CatJapaneseInput リポジトリのルートを開き、`main` ブランチで次を実行します。必要なソースと Mozc 用パッチは Git から取得し、スクリプトが自動で適用します。

```powershell
git pull --ff-only && pwsh -NoProfile -File .\tools\mozc\verify-context-ime.ps1 -PrepareUpdate
```

前回のビルド環境をそのまま使います。配置が異なる項目だけコマンドの末尾に引数を追加してください。

| 署名用 PC にあるもの | 既定の場所 | 変更する引数 |
| --- | --- | --- |
| パッケージ用 Mozc フォルダー | このリポジトリと同じ親フォルダーの `mozc-catj` | `-MozcCheckout` |
| 学習済みモデル | Mozc フォルダー内の `src\catj\catj-model.bin` | `-ModelPath` |
| 既存の自動更新用秘密鍵 | `%LOCALAPPDATA%\CatJapaneseInput\ReleaseSigning\update-key.dpapi` | `-KeyPath` |

本体と MSI のビルド・検証後、一時フォルダーで更新情報に署名します。更新ツールと同じコードで新旧の署名、バージョンの増加、MSI の SHA-256 を照合し、合格したときだけ `dist` に新版のフォルダーを追加して `latest-x64.txt` を差し替えます。同じ版のフォルダーがある場合は上書きを中止します。Git へのコミットや公開は行いません。

更新情報の差し替えに失敗した場合は、新しく追加した版のフォルダーを作業場所に戻して片付けます。完了時に次の3ファイルのパスが表示されます。`<版番号>` は `latest-x64.txt` の2行目に記載されます。署名の対象は更新情報です。MSI 自体は Authenticode 未署名です。

- `dist/CatJapaneseInput-<版番号>/CatJapaneseInput-<版番号>-Windows-x64-unsigned.msi`
- `dist/CatJapaneseInput-<版番号>/CatJapaneseInput-<版番号>-Windows-x64-unsigned.msi.sha256`
- `dist/latest-x64.txt`

#### 配布ファイルを確認して公開する

次のテストで配布ファイルを再確認できます。実機での動作を確認した後、上記の3ファイルを同じコミットで `main` に公開すると、3.35.6386.100 の更新ツールが新版を検出します。

```powershell
$version = (Get-Content -LiteralPath .\dist\latest-x64.txt)[1]
$msi = ".\dist\CatJapaneseInput-$version\CatJapaneseInput-$version-Windows-x64-unsigned.msi"
pwsh -NoProfile -File .\test\updater.test.ps1 -ManifestPath .\dist\latest-x64.txt
pwsh -NoProfile -File .\test\sign-update.test.ps1 -MsiPath $msi
pwsh -NoProfile -File .\test\verify-context-ime.test.ps1
```

自分でビルドした MSI は、WiX 5 で展開して、実際のファイルが欠けている場合や旧版が残っている場合の判定もテストできます。テストは展開したインストーラー用 DLL を読み込みます。信頼できるビルドだけに使用してください。インストールやサーバーの停止・起動は行いません。

```powershell
$work = Join-Path $env:TEMP ("catj-msi-" + [guid]::NewGuid())
wix msi decompile -x $work -o "$work.wxs" $msi
pwsh -NoProfile -File .\test\upgrade-files.test.ps1 -MsiPath $msi -HelperPath "$work\Binary\mozc_installer_helper.dll" -PayloadDirectory "$work\File"
```

更新情報は ASCII・LF で、配布先の識別子、バージョン、SHA-256 の3行を末尾の改行まで含めて RSA-3072／SHA-256 で署名します。更新ツールは[同梱の公開鍵](native/mozc/update/public-key.xml)で署名を確認し、固定の配布先から取得した MSI のハッシュを照合します。

秘密鍵は Windows の DPAPI で署名ユーザーに紐付けて保護し、リポジトリには含めません。署名環境と鍵を保全してください。別の鍵に切り替えると、既存の更新ツールは新しい署名を検証できません。独自配布では配布先 URL を変更し、`sign-update.ps1 -Initialize -KeyPath <秘密鍵の保存先> -PublicKeyPath <未使用の公開鍵の保存先>` で生成した公開鍵を組み込んでから初回の MSI を作成します。

<a id="windows-rust"></a>

### 変換サーバーと入力モジュールの Rust コード

[Rust に移した処理と変換結果の照合](docs/benchmarks/rust-native-6383.md)に、移行前後の候補、確定結果、履歴、32 ビット・64 ビットの入力欄の動作を比較した結果をまとめています。

変換サーバーでは[モデルの読込と推論](native/mozc/rust/src/model.rs)、[正規化](native/mozc/rust/src/unicode.rs)、[文脈の抽出・表示](native/mozc/rust/src/context.rs)、[採点条件](native/mozc/rust/src/scoring.rs)、[候補順位の決定](native/mozc/rust/src/rerank.rs)、[文節の抽出](native/mozc/rust/src/segments.rs)、[確定通知の追跡](native/mozc/rust/src/tracker.rs)、[訂正の記録・照合](native/mozc/rust/src/correction.rs)、[履歴の非同期保存と復元](native/mozc/rust/src/history.rs)、[画面上の文脈の選択](native/mozc/rust/src/visible.rs)を Rust で処理します。`CATJINT8` v1・v2、`CATJC1`、入力履歴の V1・V2 に対応します。

[Windows の履歴保存](native/mozc/rust/src/windows/storage.rs)では Rust から直接 XPRESS とユーザー単位の DPAPI を呼び出します。入力履歴・単語履歴の圧縮形式、暗号化方法、保存先は従来どおりです。書き込み中に中断した場合の復元と消去の再試行もここで処理します。

[確定単位の変換効率](native/mozc/rust/src/efficiency.rs)と[日別の集計・消去](native/mozc/rust/src/daily.rs)は Linux 版と共通です。[Windows のファイルマッピング](native/mozc/rust/src/windows/efficiency.rs)を通じて設定画面と変換サーバーが記録のオン・オフと集計値を共有します。既存の `CATJEFF1` 形式を引き続き使います。

入力先アプリに読み込まれる TSF DLL では、[入力欄の追跡とプレビュー描画の計算](native/mozc/rust/tip/lib.rs)と[入力欄の種類・取得結果に基づく文脈利用や履歴学習の判定](native/mozc/rust/tip/scope.rs)に、32 ビット・64 ビット共通の `no_std` Rust ライブラリを使います。変換サーバーのモデルや履歴ワーカーは DLL に含めません。

Mozc の候補操作・セッション・Protobuf、Windows の TSF・COM・UI Automation・GDI、Qt の画面とは C++ で接続します。同梱の utf8proc は Cargo がビルドします。両ライブラリとも外部 Rust クレートは使いません。

```powershell
cargo test --locked --offline --manifest-path native/mozc/rust/Cargo.toml
cargo test --locked --offline --manifest-path native/mozc/rust/tip/Cargo.toml
```

Rust コードを変更したら、`-ModelPath` を指定して `stage-context-ime.ps1` を再実行します。Bazel がサーバー用の `src/catj/catj_core.lib` と、各 DLL のアーキテクチャに合う `src/win32/catj/catj_tip_x86.lib` または `catj_tip_x64.lib` をリンクします。Mozc と結合したテストには、上記の `verify-context-ime.ps1` を使います。

訂正照合・確定追跡・文脈変換の変更内容と計測条件は、[C++ 版と最適化前後の Rust 版の比較](docs/benchmarks/optimized-rust-6383.md)にまとめています。
その後の訂正照合・確定追跡の改良については、[C++ 版・前回の Rust 版・今回の Rust 版の再測定](docs/benchmarks/rust-tracking-6383.md)に、読みが混在する履歴や複数文節での結果も記載しています。

入力予測では、比較できる候補がないときに履歴処理を省き、内容が変わるまでは履歴の正規化とモデルの準備結果を再利用します。[入力予測の高速化と変換結果の比較](docs/benchmarks/rust-prediction-6383.md)では、履歴の更新頻度を変えた測定と、候補一覧・確定結果の一致を検証しています。

履歴の更新直後は、正規化が必要な範囲を絞り、直近3行より前の文字をまとめて集計します。複数文節の確定時には、再入力の照合が必要になった時点で文節を読み出します。[複数文節の確定追跡と履歴更新の比較](docs/benchmarks/rust-history-commit-6383.md)に、文節数と訂正の有無による処理時間の違い、履歴を毎回変更した場合の採点時間、変換結果の照合結果を記載しています。

その後、文節の抽出時に読みと表記を全文連結する処理を省き、確定待ちのデータを格納したまま Rust で通知の順序を管理するようにしました。[文節抽出と確定追跡の再測定](docs/benchmarks/rust-multisegment-6383.md)では、文節を取り出す処理まで含めた時間と、前回と同じ条件での確定追跡の時間を分けて比較しています。

メモ帳で「川を渡るため、橋を探した。」または「夕食のため、箸を探した。」を1行目に置き、2行目で `h a s h i` → Space を押して先頭候補を比べます。ブラウザーでは、検証用ページを Edge または Chrome で開き、空の返信欄で同じ操作を試せます。URL の末尾に `?target=bridge` を付けると、欄の直上の発言が橋の話に切り替わります。同梱モデルは合成例で訓練した動作確認用です。[ブラウザーの検証用ページ](test/fixtures/caret-context-browser.html)

サーバーの変換と確定を単独で再現する場合は、同じ条件で `//session:session_handler_main` をビルドします。`src/bazel-bin/session/session_handler_main.exe` に `--dictionary=oss --test --profile=<未作成の一時ディレクトリの絶対パス> --input=<試験ファイルの絶対パス>` を渡します。[文脈変換](test/fixtures/mozc-context-smoke.tsv)、[入力履歴を使った変換と予測](test/fixtures/mozc-input-history-smoke.tsv)、[英字変換](test/fixtures/mozc-english-conversion.tsv)、[漫画の技名変換](test/fixtures/mozc-manga-conversion.tsv)、[事件関連語の変換](test/fixtures/mozc-incident-conversion.tsv)、[統計用語の変換](test/fixtures/mozc-statistics-conversion.tsv)を別々のプロファイルで試せます。

### 変換に使った文脈を表示する

文脈モデル入りの MSI をインストールしたら、スタートメニューで［CatJapaneseInput の設定］を開きます。［プライバシー］の［変換に使う文脈］は初期値が［入力欄の前後］です。チャットの発言なども使うには［入力欄の前後と近くの表示文］を選びます。使った文章を確認するには［変換に使った文脈を表示する］もオンにしてください。この表示は初期値がオフです。

小窓には候補の比較に使った「入力位置の前」「入力位置の後」「近くの表示文」が表示されます。変換中の他の文節を使った場合は「入力中の文を含む」と表示します。保存済みの確定入力を使った場合は「入力履歴を使用」と、採点に使った履歴の本文を表示します。小窓に載せる入力履歴は末尾の最大384コードポイントで、書記素の途中では切りません。先頭を省略したときは「…」、改行は「↵」で示します。訂正が候補順を変えたときは、見出しに「訂正履歴を使用」と表示します。候補表記の照合だけを行った場合は、一致した候補を表示します。候補順が変わらない比較も「順位変更なし」として確認できます。文章を取得できなかった場合などは「文脈の使用なし」と理由を表示します。アプリが本文や位置を公開する範囲で利用できます。

Windows の入力スコープでパスワード・PIN と識別した欄や、パスワード表示を検出した標準の編集欄では、キーを変換クライアントに渡さず直接入力にします。プライベート欄や通常欄と確認できない欄では、一般辞書での変換に限定し、文脈取得、ユーザー辞書、個人学習、キーの再送用記録を止めます。入力開始後に通常欄と確認できても、その未確定文字列は保護したまま扱います。入力欄の判定はアプリが公開する情報に依存します。

保護対象の入力欄や IME のシークレットモードでは小窓の表示を抑えます。次の打鍵、本文・選択範囲・入力欄の種別の変更、フォーカス移動で小窓が閉じます。言語属性や装飾だけが更新されたときは表示を保ちます。

## 候補を評価する

Windows 版と同じ文脈の選び方と昇格条件を使うには、次のように `--product` を指定します。結果は `conversion.product` と `prediction.product` に追加されます。

```powershell
node tools/evaluate.mjs evaluation-capture.jsonl --product --model model.json
```

各行の `inputHistory` にその時点で確定済みの文字列を指定します。直近の UTF-8 最大32 KiB を使います。元の文字列または標準分解（NFD）した文字列で結合記号（Unicode の Mark）が65個以上連続する履歴は、正規化に時間がかかるため、その回の履歴採点から外します。予測では履歴が空または未指定なら元の候補順を保ちます。変換では入力欄や入力中の他文節を優先し、周辺の文脈がないときに履歴を使います。首位と次点の差、元の先頭候補からの改善幅がともに 0.15 を超えた場合に昇格します。履歴を使う場合、履歴中に出現した候補には 0.25 を加点します。モデルを省略した場合と対象モードが未学習の場合には、履歴との一致だけで採点します。

固定済みの候補列で比較するため、端末の訂正履歴による並べ替えや処理時間の制限は再現しません。部分消費候補と複数文節を消費する候補は昇格・学習から除外します。固定版の `converter_main` は消費文節数を出力しないため、判明している場合は候補ごとに `convertedSegmentCount` を指定します。省略または 0 は1文節として扱います。全文の表示・確定の可否と操作数は消費文節数に沿って計算します。残り文節数を超える候補は両方から除外し、後続の固定文節をまたぐ候補は表示の判定にだけ使います。

`baseline` は採取順です。`currentLine` と `threeLines` は、現在行だけ、または最大3行で候補表記が再出現した行数を使います。最大4文節、各文節の元の通常候補上位8枠、昇格は最大1回です。予測で採点するのは全読みを消費し、読みの先頭が一致する候補です。`oracle` は許される昇格を列挙し、指標ごとの最良値を求めます。

全件の正解率は `cases` を分母にします。採取時の通常候補列で許容表記を作れる件数は `displayedTargetReachable`、直接確定できる件数は `allCandidateReachable` です。部分消費や消費不明の予測は元の順位と分母に残ります。採点群の到達率は `reachableScoringGroups / scoringGroupsWithGold` で求めます。

評価データには `acceptedTexts` と `targets` の少なくとも一方に正解を1件以上指定します。どちらも `null` は使えません。採取前は全文の `acceptedTexts` を付けておけば、分割が予想と異なる結果も評価できます。採取後、対応が確認できた変換例にだけ `"targets":[["箸","を","取る"]]` のように文節順のラベルを付けます。許容する文節列が複数あれば、それぞれを配列として並べます。

読み、候補の表記、正解ラベルは、一つずつ正しい UTF-16 文字列にしてください。「𠮷」などのサロゲートペアを別の文節に分けたデータは、学習・評価の前にエラーになります。

訂正操作は、採取した通常候補列を使って、下キー相当の候補移動、右キー相当の文節移動、確定を数える試算です。未達の操作数には `--operation-limit`（既定40）を計上します。実際の TSF では、予測の確定キー、同一表記の扱い、文字種候補の表示に別の規則があるため、実アプリのキー操作数を測るには打鍵試験が必要です。

## 訂正学習を評価する

合成データを使い、候補の選び直しや打ち直しの前後で、正解候補の順位と確定までの操作数を比較します。別の文脈で誤った候補を先頭に上げた例も集計します。個人の入力履歴は使用しません。

Windows では Visual Studio 2022 の x64 Native Tools Command Prompt で、リポジトリのルートから実行します。Node.js 24、Rust と Cargo、C++ ビルドツールが必要です。

```powershell
node tools/evaluate-corrections.mjs --output corrections.json
node --test test/corrections.test.mjs
```

[測定条件と指標](docs/benchmarks/correction-evaluation.md)・[3.35.6382.100 の評価結果](docs/benchmarks/correction-6382.md)

## 履歴容量と応答性能を測定する

[単語履歴の実装前後の予測率と応答時間](docs/benchmarks/word-memory.md)では、学習前と1回確定した後に分けて、読みの最後の1文字を打つ前の予測、読み切った時点の予測、Space による変換を比較しています。

確定入力履歴を 0・8・16・32 KiB に変え、予測の最終キーと手動変換の Space キーについて、サーバーの応答時間、AI 採点の適用率、期限切れ率を比較します。専用の一時プロファイルと合成データを使います。

Windows x64 の開発環境で、モデル付きでステージ済みの Mozc ルートを指定します。ビルド用にソースのコピーが作られます。

```powershell
node tools/benchmarks/history/build.mjs C:\src\mozc-catj --jobs=2
node --test test/history-bench.test.mjs
```

[ビルドと測定手順](docs/benchmarks/history-evaluation.md)・[3.35.6382.100 の測定結果](docs/benchmarks/history-6382.md)・[検証記録](docs/benchmarks/history-verification.md)

## 小型モデルを学習する

学習用の各行に `inputHistory` を明示すると、空文字を含めて `--product` と同じ規則で文脈を選びます。省略した行は既存の訓練データとの互換性を保つため、従来どおり入力欄の文脈を使います。

同じ辞書で採取した学習用と評価用のデータを用意します。変換の学習用レコードには `targets`、予測には `acceptedTexts` または `targets` が必要です。学習から外した候補群も、評価ファイルに含めれば評価の分母に残ります。精度を判断する際は、出典と利用条件を確認し、同じ文書・テンプレートと近似重複が分割をまたがないよう、先に学習・調整・最終評価へ分けてください。

```powershell
node tools/train.mjs train-capture.jsonl model.json --epochs 5 --seed 42
node tools/evaluate.mjs evaluation-capture.jsonl --model model.json
```

モデルは文字1〜3-gramのハッシュ埋め込みと、64・32次元の中間層、変換・予測それぞれの出力を持ちます。INT8 で保存し、読み込み時に辞書のハッシュと重みの形式を検証します。学習されたモードは `trainedModes` に入り、それ以外では基準候補を使います。`modelCurrentLine` と `modelThreeLines` は同じ重みで比較します。昇格閾値は `--conversion-min-lead`、`--conversion-min-gain`、`--prediction-min-lead`、`--prediction-min-gain` で指定できます。

## 現在の実装範囲

- 文脈抽出のオフライン実装は ICU の Unicode 17.0 を使います。Windows 版には Rust と utf8proc v2.11.3 を使います。左3行用の既存モデルも読み込めます。
- 編集プロトコルの試作では、クライアント・サーバー・セッション・入力欄の ID、フォーカス・文書・読み・未確定文字列の世代、機密区分を開始時と受信時に確認します。
- 編集プロトコルの試験は、Prepare の未着・応答消失、Ack の応答消失、書き込みの部分失敗、欄と機密区分の変更を模擬します。実アプリでの composition の所有と書き込みは未検証です。
- 文脈モデル入りの TSF パッケージは、対応欄で入力中の予測と Space／「変換」キーによる手動変換にモデルを使います。アプリごとの対応状況と実データでの変換精度を引き続き測定します。

</details>
