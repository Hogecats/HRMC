# HRMC（はらみこ） Ver.0.2

**High Resolution & Multi-Color**  
**512×424**

<img src="encoder/mascot.webp" alt="はらみこちゃん" width="180">

はらみこ（HRMC）は、MSX2以降のSCREEN 5/7を利用した最大512×424画素の高解像度・多色静止画ビューアです。走査線ごとにパレットを少しずつ変えることで、画面全体で通常の16色より多くの色を表現します。

画像の変換にはWeb版エンコーダーを使用できます。HRMCとSCREEN 8の比較プレビューや複数画像の一括変換、MSX用の起動ディスクイメージの生成に対応しています。画像処理はすべてブラウザ内で行います。

画像データは独自のHRMC形式（拡張子 .hmc）で保存し、LZSS圧縮によってファイルサイズを削減します。

対応モード：SCREEN 5 / 7、それぞれインターレース ON / OFF。

## 動作環境

- MSX2以降
- VRAM 128KB
- MSX-DOS 1または2

## エンコーダー・説明書

- [はらみこエンコーダー](encoder/hrmc_encode.html)
- [説明書](encoder/hrmc_manual.html)

詳細な使い方は説明書をご覧ください。

## プロジェクト構成

| フォルダ | 内容 |
|---|---|
| [encoder/](encoder/) | Web版エンコーダー・説明書 |
| [encode_cli/](encode_cli/) | Cによるエンコードアルゴリズムのリファレンス実装およびコマンドライン版 |
| [viewer/](viewer/) | MSX-DOS用ビューア |

C版のエンコードコアは、他のソフトウェアへの組み込みも可能です。RGB888画像をメモリ上で受け取り、HRMC形式のデータを生成します。コア自体はlibpngやファイル入出力に依存しません。

## ビルド方法

### MSX-DOS用ビューア

必要なツール：SDCC 4.5.0、sdasz80、makebin、GNU make。

```sh
make -C viewer
```

生成物： `viewer/HRMC.COM`

### コマンドライン版エンコーダー

必要なツール：C11対応のCコンパイラ、GNU make、libpng開発パッケージ（libpng-configを含む）。

```sh
make -C encode_cli
```

生成物： `encode_cli/hrmc_encode`

コアの単体テストは次のコマンドで実行できます。

```sh
make -C encode_cli test
```

### Web版エンコーダー

HTMLとJavaScriptで構成されているため、ビルドは不要です。ローカルでもWebサーバー上でも動作します。

MSX-DOS用ビューアを再ビルドした場合は、Python 3で次のコマンドを実行すると、Web版に内蔵されるビューアが更新されます。

```sh
python3 encoder/embed_dos.py
```

## ライセンス

はらみこ本体は [BSD Zero Clause License（0BSD）](LICENSE) で公開しています。

Copyright (c) 2026 Hogecats

### 謝辞

起動用ディスクの生成には、Gaku氏の [似非DOS for MSX](https://github.com/tablacus/dosformsx) を使用しています。Gaku氏ならびに [LSX-Dodgers](https://github.com/tablacus/LSX-Dodgers) の開発に感謝いたします。

似非DOS for MSXとLSX-Dodgersは、それぞれMITライセンスで配布されています。はらみこ本体の0BSDとは別のライセンスです。ライセンス原文と出典は [encoder/vendor/dosformsx/](encoder/vendor/dosformsx/) および生成ディスクの DOS-LIC.TXT に収録しています。

## 連絡先

ほげきゃっつ — [X（@hogecats2）](https://x.com/hogecats2)
