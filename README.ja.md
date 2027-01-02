# Disk Bridge · 盘桥

[English](README.md) · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · **日本語**

**ネイティブ開発ブランチ** · [Windows 版 APFS 閲覧と書き出し](windows/README.md#windows-quick-start) · [Mac ビルド 64](docs/bench/direct-64-finder.md#english) · [検証結果](docs/bench/apfs-read.md#english-summary) · [MIT と依存関係](docs/DEPENDENCIES.md#scope-in-english)

Windows プレビュー版は暗号化されていない通常の APFS ボリュームを読み取り、ファイルを別のフォルダに書き出せます。ドライブ文字の割り当てと書き戻しには未対応です。Windows 実機での検証はこれからです。下記の Mac 版はリリース済みのビルドです。

**Mac の Finder で外付け NTFS ドライブのファイルを直接編集し、元の場所に保存できます。** 初回設定後は、ドライブを接続すると Disk Bridge が自動でチェックします。条件を満たしたボリュームはルートから開けます。ドライブごとの選択やターミナル操作は不要です。

[**ビルド 63 プレビュー · DMG**](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0-63) · [インストールと削除の手順（英語）](https://github.com/CroissanTTs/DiskBridge/blob/v0.4.0-63/docs/DMG-SETUP.md#install-from-finder) · [保存テスト（英語）](https://github.com/CroissanTTs/DiskBridge/blob/v0.4.0-63/docs/bench/direct-63-save.md#english)

「プレビュー」で PDF に注釈を付けた後、保存できない場合がある問題を修正しました。認識した Mac の付随ファイルは Windows で既定では非表示になります。直接置き換える際に、対応する Windows のダウンロード元情報を保持します。保存できない場合は書類を閉じず、別名で保存してください。

Disk Bridge を「アプリケーション」にドラッグします。新規インストールと対象のビルド 60 からの更新に対応しています。更新後はディスクサービスも更新してください。ビルド 52 は専用のアンインストーラで先に削除してください。このプレビュー版は Apple の公証を受けていません。

### 安定版 · ビルド 52

[**新規インストール**](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0-52/DiskBridge-0.4.0-52-mac-arm64.pkg) · [**ビルド 51 から更新**](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0-52/DiskBridge-0.4.0-52-mac-arm64-UPDATE.pkg) · [アンインストーラ](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0-52/DiskBridge-0.4.0-52-mac-arm64-Remove.pkg) · [初回設定](#初回設定) · [リリースノート](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0-52) · [SHA-256](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0-52/SHA256SUMS.txt)

**v0.4.0 · ビルド 52** &nbsp; Apple シリコン搭載 Mac · macOS 26.4 以降 &nbsp; · &nbsp; インストーラ 3.34 MiB &nbsp; · &nbsp; [MIT](LICENSE)

> [!IMPORTANT]
> ビルド 52 のアプリとインストーラは英語、簡体字中国語、繁体字中国語に対応しています。日本語 UI は未対応です。このページでは英語 UI のボタン名を使用します。インストーラには Developer ID 署名がなく、Apple の公証も受けていません。テスト環境では Gatekeeper がインストーラを拒否しました。配布元と [Apple の案内](https://support.apple.com/ja-jp/102445)を確認してください。大切なファイルは別の機器にバックアップし、まずは復元できるコピーでお試しください。

更新前にファイルを保存し、ドライブを安全に取り出して Disk Bridge を終了してください。更新用パッケージは公開ビルド 51 専用です。 ビルド 49 をお使いの場合は先に[ビルド 51 の更新用パッケージ](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0-51)を適用してください。

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/direct/en/ready-dark.png">
  <img src="docs/direct/en/ready-light.png" width="334" alt="メニューバーのパネル。Data ボリュームが読み書き可能な状態で、右側に取り出しボタンがある">
</picture>

言語は **Settings → Language** で変更できます。ログイン時の起動、メニューバーの表示、自動書き込みを個別に設定できます。アイコンを非表示にしたら Spotlight から Disk Bridge を開いてください。

<details>
<summary>起動、メニューバー、自動書き込み、言語の設定</summary>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/direct/en/settings-normal-dark.png">
  <img src="docs/direct/en/settings-normal-light.png" width="478" alt="起動、メニューバー、自動書き込み、言語の設定">
</picture>

</details>

## 初回設定

1. 復旧ログを保存する Mac 内の APFS ボリュームに 5 GiB 以上の空き容量を確保します。同じボリュームを別の NTFS ドライバで同時に使用しないでください。
2. インストール後に Disk Bridge を開き、**Open System Settings…** をクリックします。「システム設定 → プライバシーとセキュリティ → フルディスクアクセス」で **DiskBridge Access** だけを許可します。この権限により、サービスは Mac 上の保護されたファイルにもアクセスできるようになります。
3. 一覧にない場合は **Show in Finder** を押し、Finder に表示された `/Library/PrivilegedHelperTools/DiskBridge Access.app` を追加します。
4. 外付け NTFS データドライブを接続して **Verify Access**（権限を確認）を押します。読み取り専用の確認が成功したら **Finish & Enable**（完了して有効にする）を押します。ドライブがない場合は **Set Up Later**（後で設定）を選べます。
5. **Read & Write**（読み書き可能）が表示されたら、ボリューム名をクリックして Finder で開きます。マウントには Mac 内の専用ソケットを使います。macOS はこれをネットワークボリュームとして扱うため、初回アクセス時にアプリごとに許可を求められることがあります。

**取り出しに失敗したとき**は、原因と対処方法をローカル通知でお知らせします。ドライブを使用中のアプリを特定できた場合は、通知とパネルにアプリ名を表示します。パネルには失敗時刻も表示します。通知にファイル名やパスは含まれません。

<details>
<summary>取り出しに失敗したときのパネル例（英語）</summary>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/direct/en/eject-in-use-dark.png">
  <img src="docs/direct/en/eject-in-use-light.png" width="334" alt="14:32:08 に Data の取り出しに失敗し、WPS Office が使用中と表示された例">
</picture>

</details>

## 使い方とトラブル対処

| 表示 | 対応 |
|---|---|
| **Writes disabled** または **Read Only** | 書き込みが無効です。権限、空き容量、ほかのドライバの使用状況を確認します。Windows のシステムボリュームや休止中のボリュームは書き込み対象外です。 |
| **Writes stopped** | 書き込みが停止しました。上書きを中止し、元のファイル、保存できたコピー、復旧ログを残してください。ログだけでは過去のファイル全体を復元できません。 |
| **Verifying writes. Keep the drive connected.** | 書き込み内容を検証しています。数分かかる場合があります。**Safely ejected**（取り出し完了）が表示されるまでケーブルを抜かないでください。 |

使用中はメニューバーのアプリを起動したままにします。自動書き込みを一時停止する場合は接続前に **Automatic NTFS Writes** をオフにします。削除する場合はファイルを閉じ、ドライブを安全に取り出し、**Open Menu → Quit Disk Bridge** で終了してから同じバージョンの `Remove.pkg` を実行します。

対象は macOS が読み取り専用でマウントした外付け NTFS 3.1 データパーティションです。GPT と MBR、USB、Thunderbolt、PCIe 接続に対応します。内蔵ディスク、書き込み保護されたドライブ、整合性を確認できないボリューム、一部の特殊なファイルには書き込めません。APFS と exFAT は macOS が処理します。

## 性能と検証範囲

ビルド 52 はコアとボリュームのテスト 29 件、パッケージテスト 15 件、画面表示テスト 174 件に合格しました。HFS+ のテスト用イメージで、ファイルを開いているプロセスを特定し、閉じた後に正常に取り出せることを確認しました。通知の送信はシミュレーションです。実際のバナー表示と NTFS マウント上での使用中アプリの検出は未検証です。このビルドでは SSD の速度を再測定していません。[検証結果](docs/bench/direct-52-verification-20261220.csv)

下表は**以前の制限付きビルド 47** の実測値です。512.1 GB の外付け SSD を USB 10 Gb/s で接続し、各条件で 1 回測定しました。単位は MB/s です。書き込み時間には同期とファイルを閉じる処理を含みます。

| 64 GiB のデータ | 読み取り | 新規書き込み | 上書き | 上書き後の読み取り |
|---|---:|---:|---:|---:|
| 単一ファイル | 948.3 | 869.1 | 782.3 | 963.3 |
| 380 ファイルのプロジェクト | 940.0 | 522.6 | 704.9 | 943.3 |

同じ SSD での 64 GiB の APFS 比較値はありません。[測定結果](docs/bench/README.en.md) · [ビルド手順](docs/guide.en.md#build-from-source) · [今後の予定](docs/roadmap.md) · [不具合報告](docs/guide.en.md#report-a-problem) · [過去のリリース](docs/history.md)
