#!/usr/bin/env python3
"""
USBPcap parser (linktype 249) for usb-bus.pcap.
Extracts bulk frames on EP 0x04 (OUT) and EP 0x85 (IN) for VID 2ca3 PID 0020.
Writes concatenated streams + per-frame index.
"""
import struct, sys, json, os, collections

PCAP = r"<REPO_ROOT>\captures\session-20261124-04\usb-bus.pcap"
OUT_DIR = r"<REPO_ROOT>\REA-QWEN\work"
os.makedirs(OUT_DIR, exist_ok=True)

# USBPcap header layout (38 bytes):
# uint32 ts_sec, uint32 ts_usec, uint32 pkt_index, uint32 bus_id,
# uint16 dev_addr, uint8 data_ep, uint8 urb_func, uint8 transfer_type,
# uint8 setup_ep, uint32 status, uint64 irp, uint32 data_len
HDR = struct.Struct("<IIIIIBBBBI Q I")
HDR_SIZE = HDR.size  # should be 38
print("Header size:", HDR_SIZE)

def parse():
    with open(PCAP, "rb") as f:
        gh = f.read(24)
        magic = struct.unpack("<I", gh[:4])[0]
        linktype = struct.unpack("<I", gh[20:24])[0]
        print(f"magic={magic:#x} linktype={linktype}")
        assert linktype == 249, "not USBPcap"

        out_frames = []  # (pkt_index, ts, ep, status, data)
        in_frames = []
        pkt_i = 0
        while True:
            ph = f.read(16)  # standard pcap record header
            if len(ph) < 16: break
            ts_sec, ts_usec, incl, orig = struct.unpack("<IIII", ph)
            hdr_bytes = f.read(HDR_SIZE)
            if len(hdr_bytes) < HDR_SIZE: break
            data = f.read(incl - HDR_SIZE)
            pkt_i += 1

            (ts_s, ts_us, idx, bus, dev, dep, urb, ttype, sep,
             status, irp, dlen) = HDR.unpack(hdr_bytes)
            # EP 0x04 OUT and 0x85 IN only
            if dep in (0x04, 0x85):
                rec = (idx, ts_s, ts_us, dep, urb, status, len(data))
                if dep == 0x04:
                    out_frames.append(rec)
                else:
                    in_frames.append(rec)

        print(f"packets scanned: {pkt_i}")
        print(f"OUT EP04 records: {len(out_frames)}")
        print(f"IN  EP85 records: {len(in_frames)}")

    return out_frames, in_frames

if __name__ == "__main__":
    parse()
