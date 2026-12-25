"""Ping one robot through the AtomS3U bridge: `#?` (expects `#!`) and the battery query "b" (expects "V5.6").

    python ping.py COM9 xx:xx:xx:xx:xx:xx [count]
"""
import sys
import time

from espnow_bridge import Bridge
from scan import struct_message

NUL = b"\x00"


def main() -> None:
    port, mac = sys.argv[1], sys.argv[2].lower()
    count = int(sys.argv[3]) if len(sys.argv) > 3 else 5
    with Bridge(port) as br:
        pong = batt = 0
        rtts = []
        for _ in range(count):
            t0 = time.time()
            br.send(mac, struct_message("?"))
            br.send(mac, b"b" + NUL)
            got_pong = got_batt = False
            end = t0 + 1.0
            while time.time() < end and not (got_pong and got_batt):
                pkt = br.recv(timeout=0.05)
                if not pkt or pkt.mac != mac:
                    continue
                if pkt.data[:2] == b"#!" and not got_pong:
                    got_pong = True
                    pong += 1
                    rtts.append((time.time() - t0) * 1000)
                elif pkt.data[:1] == b"V" and not got_batt:
                    got_batt = True
                    batt += 1
                    text = pkt.data.rstrip(NUL).decode(errors="replace")
                    print(f"  battery {text}  rssi {pkt.rssi}")
            time.sleep(0.2)
        tx = [line for line in br.control_lines() if line.startswith("T ")]
        ok = sum(1 for line in tx if line.endswith(" 1"))
        summary = f"pong {pong}/{count}  battery {batt}/{count}  delivered {ok}/{len(tx)}"
        if rtts:
            summary += f"  rtt avg {sum(rtts) / len(rtts):.0f} ms"
        print(summary)
        print("adapter", br.info())


if __name__ == "__main__":
    main()
