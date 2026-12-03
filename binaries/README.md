# ビルド済みコア（モバイル用）

RetroArch でそのまま読み込める、ビルド済みの libretro コアです。
ソースからビルドしなくても、スマホで TapeOS を動かせます。

## Android

| ファイル | 対象 |
|---|---|
| `android/x1_libretro_android.so` | arm64-v8a（最近の Android 端末はこちら） |
| `android/x1_libretro_android_armeabi-v7a.so` | armeabi-v7a（古い 32bit 端末用） |

使い方：RetroArch（Play ストア版で可）で「コアをロード → コアをインストール
または復元」から `.so` ファイルを選び、コンテンツとして TapeOS の
ディスクイメージ（`.d88`）を指定して起動します。Bluetooth キーボードを
繋ぐと実用的です。ディスクイメージと IPL／フォント ROM は TapeOS
リポジトリ（YORU-zz/tapeos）側で配布しています。

## iOS

`ios/x1_libretro_ios.dylib`（arm64）は GitHub Actions（macOS ランナー）で
ビルドしています。App Store 版 RetroArch はコアが同梱固定のため追加でき
ません。AltStore 等でサイドロードした RetroArch 向けです（署名は
サイドロード時に付け替わります）。
