# Disk Bridge · 盘桥

[English](README.md) · [简体中文](README.zh-CN.md) · [繁體中文](README.zh-TW.md) · **日本語**

**Mac の Finder で外付け NTFS ドライブのファイルを直接編集し、元の場所に保存できます。** 初回設定後は、ドライブを接続すると Disk Bridge が自動でチェックします。条件を満たしたボリュームはルートから開けます。ドライブごとの選択やターミナル操作は不要です。

[**Apple シリコン搭載 Mac 版をダウンロード**](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0/DiskBridge-0.4.0-49-mac-arm64.pkg) · [リリースノート](https://github.com/CroissanTTs/DiskBridge/releases/tag/v0.4.0) · [SHA-256](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0/SHA256SUMS.txt) · [アンインストーラ](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0/DiskBridge-0.4.0-49-mac-arm64-Remove.pkg)

**v0.4.0 · ビルド 49** &nbsp; macOS 26.4 以降 &nbsp; · &nbsp; インストーラ 3.22 MiB &nbsp; · &nbsp; [MIT](LICENSE)

> [!IMPORTANT]
> 現在のアプリとインストーラの説明は簡体字中国語です。インストーラには Developer ID 署名がなく、Apple の公証も受けていません。テスト環境では Gatekeeper がインストーラを拒否しました。配布元と [Apple の案内](https://support.apple.com/ja-jp/102445)を確認してください。大切なファイルは別の機器にバックアップし、まずは復元できるコピーでお試しください。

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/direct/ready-dark.png">
  <img src="docs/direct/ready-light.png" width="334" alt="メニューバーのパネル。Data ボリュームが読み書き可能な状態で、右側に取り出しボタンがある">
</picture>

## 初回設定

1. 復旧ログを保存する Mac 内の APFS ボリュームに 5 GiB 以上の空き容量を確保します。同じボリュームを別の NTFS ドライバで同時に使用しないでください。
2. インストール後に Disk Bridge を開き、**打开系统设置…** をクリックします。「システム設定 → プライバシーとセキュリティ → フルディスクアクセス」で **DiskBridge Access** だけを許可します。この権限により、サービスは Mac 上の保護されたファイルにもアクセスできるようになります。
3. 一覧にない場合は **在访达中显示** を押し、Finder に表示された `/Library/PrivilegedHelperTools/DiskBridge Access.app` を追加します。
4. 外付け NTFS データドライブを接続して **验证权限**（権限を確認）を押します。読み取り専用の確認が成功したら **完成并启用**（完了して有効にする）を押します。ドライブがない場合は **稍后设置**（後で設定）を選べます。
5. **可读写**（読み書き可能）が表示されたら、ボリューム名をクリックして Finder で開きます。マウントには Mac 内の専用ソケットを使います。macOS はこれをネットワークボリュームとして扱うため、初回アクセス時にアプリごとに許可を求められることがあります。

## 使い方とトラブル対処

| 表示 | 対応 |
|---|---|
| **未启用写入** または **只读** | 書き込みが無効です。権限、空き容量、ほかのドライバの使用状況を確認します。Windows のシステムボリュームや休止中のボリュームは書き込み対象外です。 |
| **写入已停止** | 書き込みが停止しました。上書きを中止し、元のファイル、保存できたコピー、復旧ログを残してください。ログだけでは過去のファイル全体を復元できません。 |
| **正在核验，请勿拔盘** | 書き込み内容を検証しています。数分かかる場合があります。**已安全推出**（取り出し完了）が表示されるまでケーブルを抜かないでください。 |

使用中はメニューバーのアプリを起動したままにします。自動書き込みを一時停止する場合は接続前に **NTFS 自动写入** をオフにします。削除する場合はファイルを閉じ、ドライブを安全に取り出し、**打开菜单 → 退出 Disk Bridge** で終了してから同じバージョンの `Remove.pkg` を実行します。

対象は macOS が読み取り専用でマウントした外付け NTFS 3.1 データパーティションです。GPT と MBR、USB、Thunderbolt、PCIe 接続に対応します。内蔵ディスク、書き込み保護されたドライブ、整合性を確認できないボリューム、一部の特殊なファイルには書き込めません。APFS と exFAT は macOS が処理します。

## 性能と検証範囲

ビルド 49 では 29 件の自動テストと 8 構成のディスクイメージ試験を実施しました。同名のボリュームの分離、ルートからの編集、障害を模擬した復旧を確認しました。macOS がテストプロセスからのネットワークボリュームへのアクセスを拒否したため、アプリ経由の保存試験は未完了です。このビルドでの実機 SSD の持続速度、Windows との往復編集、別の Mac への新規インストールは未検証です。

下表は**以前の制限付きビルド 47** の実測値です。512.1 GB の外付け SSD を USB 10 Gb/s で接続し、各条件で 1 回測定しました。単位は MB/s です。書き込み時間には同期とファイルを閉じる処理を含みます。

| 64 GiB のデータ | 読み取り | 新規書き込み | 上書き | 上書き後の読み取り |
|---|---:|---:|---:|---:|
| 単一ファイル | 948.3 | 869.1 | 782.3 | 963.3 |
| 380 ファイルのプロジェクト | 940.0 | 522.6 | 704.9 | 943.3 |

同じ SSD での 64 GiB の APFS 比較値はありません。[測定結果](docs/bench/README.en.md) · [ビルド手順](docs/guide.en.md#build-from-source) · [今後の予定](docs/roadmap.md) · [不具合報告](docs/guide.en.md#report-a-problem) · [過去のリリース](docs/history.md)
