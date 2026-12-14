#!/usr/bin/env python3
"""flow_usb_pcap_summary.py - resumen de usb-bus.pcap (USBPcap, linktype 249) sin guardar payloads.

Uso: python -I flow_usb_pcap_summary.py <usb-bus.pcap> [bucket_seconds=30]
Lee secuencialmente (solo cabeceras + salto de datos). Por (bus,device,endpoint,transfer): paquetes, bytes
de datos.  Tabla por buckets de bulk-OUT/IN por (dev,ep) con hora UTC, para cruzar con flows.jsonl y Frida.
Cabecera USBPcap (27 B): u16 hdrLen, u64 irpId, u32 usbdStatus, u16 function, u8 info(bit0=1: IN/PDO->FDO),
u16 bus, u16 device, u8 endpoint(bit7=IN), u8 transfer(0 iso,1 int,2 ctrl,3 bulk), u32 dataLength.
"""
import struct, sys, collections, datetime

H = struct.Struct('<HQIHBHHBBI')
UTC = datetime.timezone.utc


def main():
    path = sys.argv[1]
    B = int(sys.argv[2]) if len(sys.argv) > 2 else 30
    tot = collections.defaultdict(lambda: [0, 0])
    buck = collections.defaultdict(lambda: collections.defaultdict(int))
    first = last = None
    n = 0
    with open(path, 'rb', buffering=1 << 22) as f:
        f.read(24)
        while True:
            ph = f.read(16)
            if len(ph) < 16:
                break
            ts, us, incl, orig = struct.unpack('<IIII', ph)
            body = f.read(incl)
            if len(body) < H.size:
                break
            hl, irp, st, fn, info, bus, dev, ep, tr, dl = H.unpack_from(body, 0)
            n += 1
            if first is None:
                first = ts
            last = ts
            # contar datos solo en el sentido en que viajan (OUT: info bit0==0 en request; IN: bit0==1 en completion)
            direction = 'IN' if (ep & 0x80) else 'OUT'
            has_data = (direction == 'OUT' and not (info & 1)) or (direction == 'IN' and (info & 1))
            nbytes = dl if has_data and tr in (1, 2, 3) else 0
            k = (bus, dev, ep, tr)
            tot[k][0] += 1
            tot[k][1] += nbytes
            if nbytes and tr == 3:
                buck[(ts - first) // B][(dev, ep)] += nbytes
    ft = lambda t: datetime.datetime.fromtimestamp(t, UTC).strftime('%H:%M:%S')
    print(f'# {path}  paquetes={n} primero={ft(first)} ultimo={ft(last)} (UTC)')
    print('# (bus,dev,ep,transfer) -> paquetes, bytes_de_datos   [transfer: 1 int,2 ctrl,3 bulk]')
    for k, v in sorted(tot.items(), key=lambda x: -x[1][1])[:20]:
        print(f'  bus{k[0]} dev{k[1]} ep0x{k[2]:02x} tr{k[3]}  pkts={v[0]:>9} bytes={v[1]:>13}')
    print(f'# buckets de {B}s: bytes bulk por (dev,ep)')
    for b in sorted(buck):
        items = ', '.join(f'd{d}/ep{e:02x}={v}' for (d, e), v in sorted(buck[b].items(), key=lambda x: -x[1])[:4])
        print(f'  {ft(first + b * B)}  {items}')


if __name__ == '__main__':
    main()
