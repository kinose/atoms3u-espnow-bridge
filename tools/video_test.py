"""Count complete JPEG frames from one robot through the bridge (video chunks: 0x01 first, 0x00 more, 0xFF end).

    python video_test.py COM9 xx:xx:xx:xx:xx:xx [seconds] [out.jpg]
Sends "stream" first and "stop" at the end. Saves the last complete frame if a path is given.
"""
import sys
import time

from espnow_bridge import Bridge


def main() -> None:
    port, mac = sys.argv[1], sys.argv[2].lower()
    secs = float(sys.argv[3]) if len(sys.argv) > 3 else 5.0
    out = sys.argv[4] if len(sys.argv) > 4 else None
    with Bridge(port) as br:
        br.send(mac, b"stream\x00")
        buf = bytearray()
        frames = bad = 0
        last = None
        t0 = time.time()
        while time.time() - t0 < secs:
            pkt = br.recv(timeout=0.1)
            if not pkt or pkt.mac != mac or not pkt.data:
                continue
            flag = pkt.data[0]
            if flag == 0x01:
                buf = bytearray(pkt.data[2:2 + pkt.data[1]])
            elif flag == 0x00 and buf:
                buf += pkt.data[2:2 + pkt.data[1]]
            elif flag == 0xFF and buf:
                if buf[:2] == b"\xff\xd8" and buf[-2:] == b"\xff\xd9":
                    frames += 1
                    last = bytes(buf)
                else:
                    bad += 1
                buf = bytearray()
        br.send(mac, b"stop\x00")
        size = len(last) if last else 0
        print(f"frames {frames} in {secs:.0f}s ({frames / secs:.1f} fps)  broken {bad}  last {size} bytes")
        print("adapter", br.info())
        if out and last:
            open(out, "wb").write(last)
            print("saved", out)


if __name__ == "__main__":
    main()
