# firmware/tests

## test_web.py

`../tools/web/`のビルドパイプライン（最小化・gzip圧縮・HTTPネゴシエーション・実際のC++
ヘッダとの整合性）を実機なしで検証する自動テスト。g++が必要です。

```sh
python -m unittest discover -s firmware/tests -v
```

## verify_device.py

実機に対する黒箱動作検証スクリプト。`/version`・`/`・`/state`・`/action`・
`/settings`のHTTP APIをWi-Fi経由で叩き、トグル操作の反映・発振しないこと・
不正な入力への耐性・設定の保存/復元などを確認します。Matterコントローラや
実機のIR受光部が必要な項目（本当に照明が反応するかなど）は対象外です。

```sh
python3 firmware/tests/verify_device.py --host xiao.local
python3 firmware/tests/verify_device.py --host 192.168.0.60 -v
```

## 動作履歴

`test_history*.py` は履歴バッファ・HTTP API・操作別表示と日時換算を検証する。
上記の一括実行に含まれ、g++とNode.jsが必要。

`test_ir_waveform.py` はRMT用の波形変換を検証する。長い区間の分割・奇数長・ゼロ長を含め、
レベルと合計時間が保存されることを確認する。実際の照明応答は実機の照度変化で別途確認する。

`test_ir_lifecycle.py` は実コードの受信・RMT送信・学習・NVS読み書きを疑似ハードウェアで検証する。
不完全な受信、再送、長時間稼働、自己受信抑止、送信エラー、学習の重複要求・タイムアウト・取消、
保存失敗・不正なNVSデータを含む。AddressSanitizer/UndefinedBehaviorSanitizerを使用する。
