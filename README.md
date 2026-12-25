# AtomS3U ESP-NOW bridge

M5Stack AtomS3U を、PC から ESP-NOW を使うための USB アダプタにするファームウェアと、PC 側の Python ツールです。
PC に挿すと、Python から ESP-NOW の機器を探したり、送ったり受けたりできます。

![AtomS3U](images/atoms3u.jpg)

アダプタは相手のことを何も知らない作りです。USB シリアルの 1 行が ESP-NOW の 1 パケットで、中身は 16 進の文字です。誰に何を送るかは PC 側で決めます。

## 用意するもの

- M5Stack AtomS3U
  - 販売: [スイッチサイエンス](https://www.switch-science.com/products/9124)
  - ドキュメント: [M5Stack 公式](https://docs.m5stack.com/ja/core/AtomS3U)
- PC(手元は Windows 11。Linux でも動きました)
- VS Code と、拡張機能の PlatformIO IDE
- Python 3(手元は 3.11)と pyserial(手元は 3.5)

AtomS3U は USB-A の端子が付いているので、ケーブル無しで PC に挿せます。

## 書き込み

1. このページの「Code」→「Download ZIP」でダウンロードして、展開します
2. PlatformIO のホームの「Open Project」で、展開したフォルダを開きます
3. AtomS3U を PC の USB に挿します
4. 画面の下のバーの「→」(Upload)を押します。下に `SUCCESS` と出たら完了です

書き込むと LED が暗い青で点きます。送ったり受けたりするたびに緑、エラーのときは赤に光ります。
ライブラリやツールの版は `platformio.ini` で固定してあります。ほかの版では試していません。

## PC 側の準備

`tools/` のフォルダでターミナルを開いて、pyserial を入れます。

```
pip install pyserial
```

AtomS3U の COM ポートの番号は、Windows の「デバイス マネージャー」の「ポート (COM と LPT)」で見られます。下の `COM9` は自分の番号に読み替えてください。Linux では `/dev/ttyACM0` になりました。

## 使い方

| ファイル | 内容 |
|---|---|
| `tools/espnow_bridge.py` | PC 側でアダプタとやりとりする部品(ほかのツールが使います) |
| `tools/scan.py` | 全員宛てに `#?` を送って、返事をした相手を並べます |
| `tools/ping.py` | 1 台に `#?` と `b` を送って、返事の数と時間を測ります |
| `tools/video_test.py` | 映像を受けて、全部そろったコマを数えます(最後の 1 枚を保存できます) |

```
python scan.py COM9
python ping.py COM9 <相手の MAC>
python video_test.py COM9 <相手の MAC> 10 last.jpg
```

`scan.py`、`ping.py`、`video_test.py` は、作者のロボットの決まりごと(`#?` を送ると `#!` が返る、`b` で電池の電圧が返る、`stream` で映像が来る)に合わせてあります。ほかの機器と話すときは、このあたりを書き換えてください。
アダプタとのやりとりの決まりは、`src/main.cpp` の先頭に書いてあります。

## ライセンス

- プログラム(`src/`、`tools/`、`platformio.ini`): MIT License(`LICENSE`)
- 写真(`images/`): CC BY-NC 4.0(作者を表示すれば、営利目的以外で自由に使えます)
