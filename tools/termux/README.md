# x1term — Termux テキスト専用 X1 フロントエンド

RetroArch を使わず、Termux の中でパッチ済み xmil コア＋TapeOS を
触るための極小 libretro フロントエンドです。画面は X1 のテキスト面
（TRAM）だけを端末に文字として描きます（ANSI エスケープ、色属性・
反転・点滅つき）。グラフィック面（GRAM）はコア内部で通常どおり
エミュレートされ、表示だけをしません。グラフィックを読む
プログラムは壊れません。

## 割り切り（v1）

- 音は出ません。
- PCG の再定義文字は標準グリフ（同じコードの ANK）か `?` で表示します。
- 漢字セル（TRAM の漢字モード）と GRAM に描かれた漢字
  （MDV / KSCED の美咲フォント表示など）は表示されません。
  テキスト面の文字は読めます。半角カタカナは端末へ写します。
- 80 桁モード・倍角属性は端末側では等幅 1 セルとして描きます。

## 使い方（Termux / arm64）

配布物（`x1term`、`x1_libretro.so`、`system/`、ディスクイメージ）を
同じディレクトリに置いて:

```
chmod +x x1term
./x1term --system system shell.d88
```

- `Ctrl+]` 終了、`Ctrl+O` ディスクイメージ交換（パス入力）
- `--core PATH` コア指定（既定: `./x1_libretro.so`、`$X1TERM_CORE`、
  実行ファイルと同じ場所の順）
- `--system DIR` IPLROM.X1 / FNT0808.X1 のあるディレクトリ
- `--speed N` 1 ティックで N フレーム進める（起動待ち短縮用。既定 1）

コアは `xmil_get_text_screen()` を輸出するこのフォークのビルドが
必要です（古いコアではその旨を表示して終了します）。

## 自分でビルドする

フロントエンド（Termux 内でも可）:

```
cc -O2 -o x1term x1term.c -ldl
```

コア（Android NDK、arm64）:

```
cd libretro
ndk-build NDK_PROJECT_PATH=$PWD APP_ABI=arm64-v8a
# libs/arm64-v8a/libretro.so を x1_libretro.so に改名して使う
```

注意: ndk-build は `NDK_PROJECT_PATH` に絶対パスを渡さないと
ソースパスが二重化して失敗します（NDK r27c で確認）。

## ヘッドレス検証

```
./x1term --core ./x1_libretro.so --system system \
  --frames 4000 --keys 'f\n\w' --dump shell.d88
```

`--frames N` で N フレーム実行して終了、`--keys` は起動後に
タイプする文字列（`\n` = Enter、`\w` = 300 フレーム待ち）、
`--keys-at N` はタイプ開始フレーム（既定 700）、
`--dump` は最終テキスト画面をプレーンテキストで出力します。
