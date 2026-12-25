# AtomS3U ESP-NOW bridge

M5Stack AtomS3U を、PC から ESP-NOW を使うための USB アダプタにするファームウェアと、PC 側の Python ツール。

![AtomS3U](images/atoms3u.jpg)

- USB シリアルの 1 行 = ESP-NOW の 1 パケット（中身は 16 進の文字）。アダプタは相手のことを何も知らない
- やりとりの決まりは `src/main.cpp` の先頭に書いてある

## 中身

| ファイル | 内容 |
|---|---|
| `platformio.ini` | AtomS3U のボード設定（PlatformIO） |
| `src/main.cpp` | アダプタのファームウェア |
| `tools/espnow_bridge.py` | PC 側でアダプタとやりとりする部品（pyserial） |
| `tools/scan.py` | 全員宛てに `#?` を送って、返事をした相手を並べる |
| `tools/ping.py` | 1 台に `#?` と `b` を送って、返事の数と時間を測る |
| `tools/video_test.py` | 映像（240 バイトずつの JPEG）を受けて、そろったコマを数える |

`scan.py` / `ping.py` / `video_test.py` は、作者のロボットの決まりごとに合わせてある。

## 使い方

```
pip install pyserial
python tools/scan.py COM9
```

## ライセンス

コードは MIT。写真は CC BY-NC 4.0。
