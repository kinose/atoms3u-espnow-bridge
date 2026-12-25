"""Find robots through the AtomS3U bridge.

Broadcasts the connection check `#?` (struct_message: char[2] + int32 x 8)
and lists everyone that answers or sends anything (video, battery, status) within the wait time.
The robots reply to the sender since 2026-11-29, so no MAC table is needed on the robots' side.

    python scan.py COM9 [seconds]
"""
import struct
import sys
import time

from espnow_bridge import BROADCAST, Bridge

# Names are only for display. Unknown MACs are still listed.
KNOWN = {
    # "xx:xx:xx:xx:xx:xx": "My Robot",
}


def struct_message(cmd: str, *values: int) -> bytes:
    """char message[2]; int value[8]  (36 bytes, 2 bytes padding)."""
    v = list(values) + [0] * (8 - len(values))
    return struct.pack("<2s2x8i", ("#" + cmd).encode(), *v)


def kind(data: bytes) -> str:
    if data[:2] == b"#!":
        return "pong"
    if data[:1] == b"#" and len(data) >= 36 and data[1:2] in (b"p", b"i"):
        batt = struct.unpack_from("<8i", data, 4)[3]
        return f"status V{batt / 100:.1f}"
    if data[:1] == b"V":
        return "battery " + data.rstrip(b"\0").decode(errors="replace")
    if data[:1] in (b"\x00", b"\x01", b"\xff"):
        return "video"
    if data[:1] == b"L":
        return "console"
    return f"{len(data)} bytes"


def main() -> None:
    port = sys.argv[1] if len(sys.argv) > 1 else "COM9"
    wait = float(sys.argv[2]) if len(sys.argv) > 2 else 2.0
    with Bridge(port) as br:
        print("adapter", br.my_mac(), br.info())
        br.send(BROADCAST, struct_message("?"))
        seen: dict[str, dict] = {}
        end = time.time() + wait
        while time.time() < end:
            pkt = br.recv(timeout=0.1)
            if not pkt:
                continue
            e = seen.setdefault(pkt.mac, {"rssi": pkt.rssi, "kinds": set()})
            e["rssi"] = pkt.rssi or e["rssi"]
            e["kinds"].add(kind(pkt.data))
        if not seen:
            print("no robots answered")
        for mac, e in sorted(seen.items()):
            print(f"{mac}  {KNOWN.get(mac, '?'):13s}  rssi {e['rssi']:4d}  {', '.join(sorted(e['kinds']))}")
        for line in br.control_lines():
            if line.startswith("E"):
                print("adapter:", line)


if __name__ == "__main__":
    main()
