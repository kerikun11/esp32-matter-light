# 開発指示

- デバイス固有コードは `firmware/main/`、共通基盤は `firmware/components/device_common/` に置く。
- 共通コンポーネントからアプリケーション側のヘッダ・設定・ファイルパスを参照しない。
- `docs/coding-rules.md` と `docs/architecture.md` に従う。
- コードを変更したら関連するホストテストとESP-IDFビルドを実行する。
- 実機操作・OTA転送は、対象と操作がユーザーから指定された場合に実行する。
- `managed_components/`・`build/` は生成物。直接編集しない。
- 共通コンポーネントはGit submodule。変更はsubmodule内で行い、各デバイスのビルドと関連テストを確認する。
