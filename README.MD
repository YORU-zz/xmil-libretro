# パッチ版 xmil（TapeOS 用）— 暫定版 2026-11-25

これは、OUROBO/ROS 再現プロジェクト（P2）の **TapeOS を動かすための、自作パッチを当てた
libretro 版 X1 エミュレータコア**（xmil-libretro のフォーク）です。
パッチはブランチ **`tapeos-patch-20261122`** にあります（基点は上流コミット
`3106aa54ffb244cca4019a6e95dacaa698781bc3`）。

> **暫定版の注記**：これは **暫定版 2026-11-25**（開発中スナップショット）です。
> 開発中につき内容は変更されうるもので、正本リポジトリではありません。
> マイルストーンごとに再生成される輸出形として公開しています。

## パッチ内容（上流との差分）

- **CMT テープ再生の実装**（`io/cmt.c`、`io/ppi.c`）：上流では `cmt_read()` がスタブで
  テープ入力が永遠に届かず、IPL のテープ起動が成立しませんでした。CPU クロック同期の
  ビットストリームプレイヤーを実装し、PPI ポート B bit1 を駆動するようにしました。
  テープイメージは環境変数 `XMIL_TAPE` で指定する `.cmt` 形式（パックドビット列）です。
- **WAV テープ対応**（`io/cmt.c`、2026-11-24 追加）：`XMIL_TAPE`（録音は
  `XMIL_TAPE_REC`）のパスが `.wav` なら、clean な PCM WAV（8/16 ビット、モノ／
  ステレオ、任意のサンプルレート）の再生／録音もできます。コア側の処理は固定
  しきい値でのデジタイズのみで、汚れた WAV の正規化はホスト側ツール
  `wavclean`（TapeOS リポジトリ側で配布）の担当です。録音は正規形式
  （48000Hz、16 ビット、モノ）で書き出します。`.cmt` 経路は従来どおり残ります。
- **EMM 16MB ＋ RAMDISK**（`io/memio.c`、`io/memio.h`、`io/iocore.c`）：24 ビット
  アドレスラッチ式 EMM のバックングストアを実装し、TapeOS の RAMDISK を載せました。
- **キーボード対応の修正**（`libretro/sdlkbd.c`、`keystat.tbl`）。いずれも
  実機／上流の割り当てをそのまま使うと現代の JIS キーボードの慣行と食い違う
  ため、使い勝手に寄せた**意図的な乖離**です。
  - `RETROK_QUOTE` を X1 のコロンキー（0x27）へ割り当て、JIS キーボードで
    「:」が打てるようにした（`libretro/sdlkbd.c`）。
  - シフト段の「~」と「`」を入れ替えた（`keystat.tbl`、2026-12-10）。
    上流の表では Shift+「^」が「`」、Shift+「@」が「~」になるが、現代 JIS の
    慣行（Shift+「^」=「~」、Shift+「@」=「`」）に合わせて2バイトを
    入れ替えた。実機 X1 の内蔵テーブル準拠ではない。
- **RS-232C ボード**（`io/usart.c`／`io/usart.h`、iocore に登録）。i8251
  （USART）のレジスタモデルを I/O ページ 0x0C（0x0C00 = データ、
  0x0C01 = コントロール／ステータス）に実装しました。モード／コマンド
  ワードの状態機械、TxRDY／RxRDY／TxEMPTY の実チップ準拠のステータス、
  名目ボーレート（ボードクロック 153.6kHz、×16 分周で 9600bps）に
  基づく送信タイミングを持ちます。ホスト側は環境変数 `XMIL_SERIAL` で
  指定したキャラクタデバイス（PTY 等）に橋渡しします。未設定時は
  ボードだけが存在する状態（送信は名目速度で排出、受信なし）となり、
  既存の動作は変わりません。
- **アナログパレットボード**（`io/crtc.c`／`io/iocore.c`／
  `vram/palettes.c`、2026-11-25 追加）。X1turboZ のアナログ
  パレット仕様（4096 色、12bit RGB）を、素の X1 向けの任意
  デバイスとして実装しました。上流に眠っていた `SUPPORT_TURBOZ`
  パレット経路を設計図に、専用マクロ `SUPPORT_ANALOGPAL` で
  切り分けて配線しています。パレットデータポート
  （0x1000–0x12FF、アナログモード時）と制御レジスタ
  （0x1FB0 EXTPALMODE、0x1FB9–0x1FBF テキストパレット、
  0x1FC0 ZPRY、0x1FC5 EXTGRPHPAL）を持ち、環境変数
  `XMIL_ANALOG_PALETTE` が設定されているときだけ存在します。
  未設定時はレジスタが一切現れず、映像出力は従来とビット単位で
  同一です。有効時も既定パレットは従来色に一致します。
  turboZ の 64 色／4096 色ダイレクトモードは含みません。
  なお、この変更に触れる場合は**クリーンビルド必須**です
  （Makefile がヘッダ依存を追跡しないため、増分ビルドでは
  陳腐化したオブジェクトが混ざります）。

差分の実体は `patches/xmil-libretro-3106aa5.patch`（14 ファイル、+1367/−36）にも
同梱しています。起動シーケンス（IPL の FDD→拡張 ROM→CMT の試行順）には手を入れていません。

## ビルド手順

```sh
make -C libretro        # -> libretro/x1_libretro.so（Linux の場合）
```

生成されたコアを RetroArch のコアディレクトリに配置してください。

### 別名ビルド（複数のコアを RetroArch 上で区別する）

ビルド時に `CORE_NAME` を指定すると、生成ファイル名・RetroArch へ申告するコア名（library_name）・対応する `.info` ファイルがその名前で生成され、複数のビルドを並べても区別できます（名前に空白は使えません）。未指定時は従来どおり `x1` です。

```sh
make -C libretro CORE_NAME=x1_tape   # -> libretro/x1_tape_libretro.so と x1_tape_libretro.info
```

Android（ndk-build）の場合も同じ変数です：`ndk-build CORE_NAME=x1_tape` とし、生成された `libretro.so` を `x1_tape_libretro_android.so` の名前で配置してください。なお ndk-build はフラグ変更だけでは再コンパイルしないため、名前を切り替えるときは `libretro.c` を touch するかクリーンビルドしてください。

## TapeOS の起動手順

1. 上記のとおり本コアをビルドし、RetroArch から使えるようにします。
2. 同梱の互換 IPL ROM `rom/X1_compatible_rom.bin` を、RetroArch の system
   ディレクトリ内 `xmil/IPLROM.X1` として配置します（meister68k 氏作、CC0）。
   あわせて、同じ system/xmil フォルダに `FNT0808.X1`（8×8 フォント、
   meister68k 氏の X1 互換フォント配布／美咲フォント由来）を置いてください。
3. **TapeOS 本体（ディスクイメージ）は本リポジトリには含まれません。**
   別リポジトリ **[YORU-zz/tapeos](https://github.com/YORU-zz/tapeos)** で配布します
   （暫定版を公開中です）。そちらのイメージを本コアで起動すれば、TapeOS がそのまま起動します。

RetroArch 側の操作（起動、ゲームフォーカスの ON/OFF、全画面、終了、ディスク交換）は
`docs/retroarch-operations.md` に、起動や表示で困った時の対処は
`docs/retroarch-troubleshooting.md` にまとめています。
互換 IPL に内蔵されたマシン語モニタのコマンドは `docs/ipl-monitor.md` にあります。

## ライセンスとクレジット

- コア本体（xmil）：**Yui 氏 © 2015**、BSD 様式ライセンス（`LICENSE` 参照）。
  本リポジトリは libretro/xmil-libretro のフォークです。
- 当プロジェクトのパッチ：**MIT**（asa2yoru、全文は `NOTICE` 参照）。
- 同梱 IPL ROM：**meister68k 氏**の X1 compatible ROM ver 0.7.3、**CC0 1.0**。
- 詳細は `NOTICE` を参照してください。

---

## 上流の README（原文）

以下は、上流 libretro ポートに付属していた README の原文です。帰属表示のため、
内容を変更せずに残しています（当プロジェクトのパッチ内容や現在の配布状況とは
関係ありません）。

Libretro port of X Millennium Sharp X1 emulator


svn: http://amethyst.yui.ne.jp/svn/x1/xmil/trunk/ 
Website: http://www.turboz.to/


WIP and basic port 

bios load from retroarch system directory in a folder named
xmil: ("IPLROM.X1" "IPLROM.X1T")

valid_extensions = "dx1|zip|2d|2hd|tfd|d88|88d|hdm|xdf|dup|cmd"

Know bugs:

- Opening disk from gui not working for now (endless loop & freeze)


## ビルド済みコア（モバイル用）

Android 用（arm64-v8a／armeabi-v7a）のビルド済みコアを `binaries/` に
同梱しています。iOS 用（arm64）は GitHub Actions でビルドし、同じ場所と
Releases に置きます。使い方の詳細は `binaries/README.md` を参照して
ください。スマホ＋RetroArch＋Bluetooth キーボードで、そのまま
モバイル X1 として使えます。
