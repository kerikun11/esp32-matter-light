# アーキテクチャ

各デバイスのファームウェアは `firmware/` でビルドし、Webプレビュー・OTA更新も同ディレクトリから実行する。
共通コンポーネントは `firmware/components/device_common/` にGit submoduleとして配置する。
新規clone後、リポジトリのルートでsubmoduleを初期化する。

```sh
git submodule update --init --recursive
```

## 責務

| 配置                        | 責務                                                            |
| --------------------------- | --------------------------------------------------------------- |
| `main/app/`                 | デバイスの状態遷移・入出力の統合                                |
| `main/board/`               | ピン定義                                                        |
| `main/drivers/`             | デバイス固有ハードウェア                                        |
| `main/matter/`              | デバイスのエンドポイントと受信イベント                          |
| `main/settings/`            | 設定スキーマと永続化                                            |
| `main/http/`                | デバイスの操作・設定API                                         |
| `main/console/`             | シリアル操作（搭載デバイスのみ）                                |
| `web/`                      | デバイス固有のHTML・CSS・JavaScript                             |
| `components/device_common/` | NVS、ネットワーク、Matter共通操作、OTA、Web共通資産・生成ツール |
| `tests/`                    | デバイス固有のテストと実機検証                                  |

## 状態とタスク

Matterのコールバックは操作をキューへ渡す。HTTPタスクは設定のmutexと操作完了通知を使う。
アプリタスクが入力、デバイス固有ルール、出力、Web表示状態の公開を順に処理する。
ローカルのON/OFF変更は `attribute::report()` で通知し、自分の変更を受信イベントへ戻さない。
照明操作は対象とON/OFF/Toggleを持つ要求として順番に処理し、手動ONを照度や過去の人感時刻で
取り消さない。Matterへの状態通知に失敗した場合は、IRを再送せず通知だけを再試行する。
Fabric参照・操作とペアリング受付は共通MatterサービスでCHIPロックを取得する。
ネットワーク監視はIPv4/IPv6のmDNS更新と、`/device-info` の `network` 診断
（DHCP状態・再接続回数など）を担当する。
Matter起動前に `NetworkHealth::prepareWifi()` でWi-Fiを初期化し、STAの11bレートを無効化する。
弱電界では11b有効時にWi-FiドライバのDHCP/DNS送信経路が接続後しばらくして止まり、リース更新が
失敗するため（ESP32-C6・IDF 5.5.5で実測）。それでも弱電界で更新が通らない場合の保険として、
DHCPがT2後の再取得（rebinding）で3分応答を得られないとき、リース満了前にWi-Fiだけ再接続する。
リンク確立中にIPv4が10分間得られない場合も同様に再接続する。IPv4を失ってもMatterはIPv6で
動作するため再起動はしない。

## 共通コンポーネントの同期

共通コンポーネントの変更はsubmodule内で行い、共通リポジトリでテスト・commit・pushする。
各デバイスのリポジトリでsubmoduleの参照commitを更新し、利用側でもcommitする。
参照先を最新commitへ進める場合は、リポジトリのルートで次を実行する。

```sh
git submodule update --remote firmware/components/device_common
git add firmware/components/device_common
```

デバイス固有コードから共通コードへの依存のみを許可する。共通コードからアプリケーションの `main/` や設定ファイルを参照しない。

## 照明の動作履歴

`main/app/light_history.*` は512件（20KiB）のRAM履歴を保持し、再起動で消去する。
操作IDで受付・状態変更・IR送信を関連付け、送信から5秒後に照度%を記録する。
後続のIR送信は前の観測を中止する。照度は照明器具の動作を保証するものではない。
`GET /history` は `after`・`through`・`limit`（最大32）・`boot_id` でページ取得する。
履歴mutexはコピー時だけ保持し、HTTP送信中は保持しない。欠落と起動IDの変更を検出する。
`web/history.js` は手動取得・操作別表示・JSON保存を担当する。
日時はブラウザで推定し、保存JSONの `time_sync.boot_epoch_ms + events[].ms` で復元できる。

IR送信はRMTで38kHz・デューティ比1/3の搬送波を生成し、学習済みの区間長を1µs単位で再生する。
送信完了まで待機する間もCPU割り込みは有効とし、自己受信を避けるため受信GPIOの割り込みのみ停止する。

IRドライバの呼び出し元はアプリタスクに限定する。受信フレームは`receive()`で一度だけ取り出し、
ISRと共有する状態は同じクリティカルセクションで保護する。先頭の立ち下がり・末尾の立ち上がり・
40msのフレーム間隔・100msの無信号期間でフレームを確定し、不完全な受信やバッファ超過は破棄する。
`app/ir_learning.*` がWeb・コンソールの学習要求を受け、10秒以内に受信した信号を保存する。
学習中も制御ループは継続し、学習したフレームは通常のリモコン操作に流さない。
学習結果は要求元が取得するまで保持する。NVSの形式は従来と同じで、サイズ・内容・読み書き結果を
検証し、保存成功後にのみ使用中の信号を更新する。送信エラーは履歴に記録し、照度観測を開始しない。
