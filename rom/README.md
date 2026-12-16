# 同梱 IPL ROM について

`X1_compatible_rom.bin` は、meister68k 氏（Meister）の
**X1 compatible ROM ver 0.7.3** です。

- ライセンス： **CC0 1.0 Universal**
- 実機の IPL ROM とは無関係にフルスクラッチで実装された互換 IPL で、
  FDD／CMT／BASIC ROM 等からの起動に対応します。
- 使い方： RetroArch の system ディレクトリ内 `xmil/IPLROM.X1` として
  配置してください。
- SHA-256: 59d3c278c8f7f911e0e7f48906508d93e5c52877a9510083ae577b6ea865763a

## 自作 IPL（任意、2HD 単独起動用）

`tos-ipl.bin` は TapeOS プロジェクトの自作 IPL（MIT、ソースは
tapeos リポジトリ `src/ipl_x1.z80`、678 バイト）です。互換 IPL が
読まないメディア切替ポート `0xFFE` を読むため、2HD システム
ディスク単独で起動できます。FDD ドライブ 0（2D／2HD 自動切替）
優先、失敗時は CMT 起動へフォールバックします。モニタ、EMM 起動、
BASIC ROM 起動には対応しません。

- 使い方： 上記と同様、`xmil/IPLROM.X1` の名前で配置してください
  （互換 IPL と差し替えになります）。
- SHA-256: 245eff9a0f9e68bc1eed7e36bb1aa92f21f36488555697e786f430a5bada390f
