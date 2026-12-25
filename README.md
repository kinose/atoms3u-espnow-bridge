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

### まず、アダプタが動いているか確かめる

`tools/` のフォルダで、次の 1 行を打ちます。

```
python scan.py COM9
```

```
adapter xx:xx:xx:xx:4d:18 {'v': '1.0', 'ch': '1', 'txp': '20.00', 'rate': '24', ...}
xx:xx:xx:xx:6f:a8  ?              rssi  -33  36 bytes, pong, status V4.2, video
```

- 1 行目の `adapter` は、アダプタ自身の MAC と設定です。これが出れば、書き込みと USB はうまくいっています
- 2 行目からは、全員宛てに送った `#?` に返事をした(または何か送ってきた)相手です。近くに ESP-NOW の機器が無ければ、1 行目だけになります
- 相手の MAC(`xx:xx:xx:xx:6f:a8` のところ)は、このあとのツールで使います

### 自分の Python から使う

`tools/espnow_bridge.py` を同じフォルダに置いて、こう書きます。相手が何を送ってくるかは、相手のプログラム次第です。

```python
from espnow_bridge import Bridge, BROADCAST

with Bridge("COM9") as br:                       # Linux では "/dev/ttyACM0"
    br.send(BROADCAST, b"hello")                 # 全員宛て。相手の MAC を書けば 1 台宛て
    pkt = br.recv(timeout=1.0)                   # 受けたら Packet(mac, rssi, data)、来なければ None
    if pkt:
        print(pkt.mac, pkt.rssi, pkt.data)
```

1 台宛てに送ると、届かなかったときは ESP-NOW が送り直してくれます。全員宛ては送り直しがありません。

### 付属のツール

| ファイル | 内容 |
|---|---|
| `tools/scan.py` | 全員宛てに `#?` を送って、返事をした相手を並べます(上の例) |
| `tools/ping.py` | 1 台に `#?` と `b` を何回か送って、返事が来た数と時間を数えます |
| `tools/video_test.py` | 映像を何秒か受けて、全部そろったコマを数えます。最後の 1 枚を保存できます |

```
> python ping.py COM9 xx:xx:xx:xx:6f:a8
pong 5/5  battery 5/5  delivered 10/10  rtt avg 55 ms

> python video_test.py COM9 xx:xx:xx:xx:6f:a8 10 last.jpg
frames 39 in 10s (3.9 fps)  broken 0  last 7498 bytes
```

`ping.py` と `video_test.py` は、作者のロボットの決まりごと(`#?` を送ると `#!` が返る、`b` で電池の電圧が返る、`stream` で映像が 240 バイトずつ来る)に合わせてあります。ほかの機器と話すときは、このあたりを書き換えてください。

### アダプタとのやりとり(USB シリアル、115200 bps)

Python を使わなくても、シリアルモニタから 1 行ずつ打って試せます。中身は 16 進の文字です(`hello` なら `68656c6c6f`)。

| PC → アダプタ | 意味 |
|---|---|
| `S <mac> <hex>` | その MAC へ送る(`ff:ff:ff:ff:ff:ff` で全員宛て) |
| `M` | アダプタの MAC を返す |
| `C <ch>` | チャンネル(1〜13) |
| `P <dBm>` | 送信出力(2〜20) |
| `B <Mbps>` | 送る速さ(1, 2, 5, 6, 11, 12, 24, 54) |
| `I` | 状態(受けた数、送った数、失敗した数など) |

| アダプタ → PC | 意味 |
|---|---|
| `R <mac> <rssi> <hex>` | 受けた(rssi は電波の強さ、dBm) |
| `T <mac> <1\|0>` | 送った結果(1 = 届いた。全員宛ては常に 1) |
| `E <理由>` | エラー |
| `# ...` | 説明や起動時の表示 |

## ライセンス

- プログラム(`src/`、`tools/`、`platformio.ini`): MIT License(`LICENSE`)
- 写真(`images/`): CC BY-NC 4.0(作者を表示すれば、営利目的以外で自由に使えます)
