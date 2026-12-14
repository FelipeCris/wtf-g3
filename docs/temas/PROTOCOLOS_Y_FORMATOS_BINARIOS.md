# Anexo Técnico — Protocolos y Formatos Binarios (Especificación Byte a Byte)

> **Propósito:** Referencia de ingeniería lista para implementar parsers, dissectors y scripts sin tener que releer los reportes dispersos. Todo lo listado aquí está **✅ verificado** contra capturas reales salvo nota explícita `🟡`.

---

## 1. DUML v1 (`0x55`) y DUSS (`0xDEAD1221`)

Fuentes: `REA-QWEN/analysis/dumlv1_protocol.md`, `usb_firmware_protocol.md`, `gem/front2_usb_logs_log.md`.

### 1.1 Cabecera y Framing DUML v1 (little-endian)
```text
Offset  Tamaño  Campo      Detalle
0x00    1       sof        0x55
0x01    2       ver_len    u16 LE: length = ver_len & 0x03FF (máx 1023 B); version = ver_len >> 10 (1 = 0x0400)
0x03    1       crc8       CRC-8 DJI sobre [0..2]: init=0x77, poly=0x31 (reflejado 0x8C)
0x04    1       src        dev_type = src & 0x1F; dev_id = (src >> 5) & 0x07
0x05    1       dst        dev_type = dst & 0x1F; dev_id = (dst >> 5) & 0x07
0x06    2       seq        u16 LE
0x08    1       cmd_type   bit7(0x80)=Resp/ACK, bit6(0x40)=Req-ACK, bit5(0x20)=ACK-before/ext
0x09    1       cmd_set    u8
0x0A    1       cmd_id     u8
0x0B    L-13    payload    datos
L-2     2       crc16      CRC-16 DJI LE sobre [0..L-3]: init=0x3692, poly=0x1021 (reflejado 0x8408)
```
> **Ojo con USBPcap:** En the third-party framework (`session-04`) hay relación 1:1 URB ↔ trama DUML; en DJI Assistant 2 (`install2/3`) el canal `EP 0x04 OUT` es un **stream DUML continuo cortado en URBs de hasta 2,048 B** (concatenar por `(bus, dev, ep)` antes de parsear).

### 1.2 Mapa de Nodos y Comandos DUML Observados
| Nodo | `(type, id)` | Rol confirmado | Comandos clave |
|---|---|---|---|
| `0x0A` / `0x2A` | `(10,0)` / `(10,1)` | Host PC (the third-party framework / DJI Assistant 2) | Origen de comandos; `0x2A` recibe beacons `0x00/0x81` y envía `0x00/0x51` / `0x00/0x2A→0xBC` |
| `0x1E` | `(30,0)` | the third-party framework `pluginloader-bulk` (`test:0`) | `0x3F/0x7F` (PLB1 JSON-RPC), `0x3F/0x7E` (eventos push) |
| `0x3C` | `(28,1)` | `dji_sys` (sistema DJI) | `0x00/0x01` GetVersion (`"zv902 gl Ver.04"`), `0x00/0x0B` Reboot (14×`0x00`) |
| `0x5C` | `(28,2)` | Identidad / Serial | `0x00/0x51` (req `0x04` → resp 21 B) |
| `0x5D` | `(29,2)` | Upgrade / Archivos (`/blackbox/upgrade/`) | `0x00/0x2A` (the third-party framework OUT `op=0x04`; DJI/the third-party framework IN encapsulado `0xDEAD1221`) |
| `0x97` | `(23,4)` | DCS Export/Import (`/data/export/`) | `0x50/0x10` (`op=1,2,5,8`), `0x00/0x2A` (`op=0x02,0x08`), `0x03/0xF7`, `0x00/0xAA` |
| `0xBC` | `(28,5)` | Firmware Center / Beacon `ZV902` | `0x00/0x2A` (DJI oficial flasheo `2A→BC`), `0x00/0x81` (beacons 64 B), `0x00/0x4F`, `0x00/0x85`, `0x00/0x42` |

### 1.3 Sub-protocolo `0x00/0x2A` (Transferencia de Archivos)
- `op=0x01` (**UPLOAD_START**): `[0x01][declared_size:u32_le][name_len:u8][filename][0x00 0x01 0x01]` (DJI oficial: `[0x01][size:u32_le][name_len:u8][name\0]`).
- `op=0x04` (hacia `0x5D` o `0xBC`) / `op=0x02` (hacia `0x97`): `[op:u8][block_idx:u32_le][data]`.
  - En OUT (`0x5D`/`0xBC`): bloques completos de **980 B** (trama DUML de `998 B = 0x3E6`), offset = `block_idx * 980`.
  - En IN (`5D → 0A` exportación DJI): bloques completos de **976 B** (trama DUML de `994 B = 0x3E2`).
- `op=0x03` (**UPLOAD_FINISH**): `[0x03][md5:16 B]` → ACK payload `0x00`.
- `op=0x08` (**DOWNLOAD**): lectura desde `0x97` (`/data/export/exported/*.json`) o `0x5D` (`/blackbox/export_tmp/*.json`).

### 1.4 Encapsulado DUSS `0xDEAD1221` (24 B header, solo `EP 0x85` IN desde `0x5D`)
```text
0x00..0x03  magic       21 12 ad de (0xDEAD1221 LE)
0x04..0x05  reserved0   0x0000
0x06..0x09  ruta        dst_id=0x00, dst_type=0x0A, src_id=0x02, src_type=0x1D (0x5D)
0x0A..0x0B  reserved1   0x0000
0x0C..0x0D  seq         u16 LE
0x0E..0x10  ctrl        cmd_type (0x00/0x40/0xA0/0xC0), cmd_set=0x00, cmd_id=0x2A
0x11..0x13  pad         00 00 00
0x14..0x17  payload_len u32 LE (p. ej. 0x7C40 = 31,808 B = 32 tramas DUML × 994 B en export DJI)
0x18..      payload     ACKs 0x00/0x2A o tramas DUML 0x55 embebidas
```

---

## 2. Protocolo `PLB1` (JSON-RPC sobre DUML `0x3F/0x7F`)

Fuentes: `REA-QWEN/analysis/plb1_protocol.md`, `gem/front2_usb_logs_log.md`.

```text
Struct: <4sBBBBIIII (24 bytes)
0x00..0x03  magic        "PLB1" (50 4C 42 31)
0x04        version      0x01
0x05        msg_type     0x02=Request, 0x03=Response, 0x04=FragmentPull (sin cuerpo)
0x06        flags        0x01=FIRST, 0x00=CONT/Pull, 0x02=LAST, 0x03=SINGLE
0x07        reserved     0x00
0x08..0x0B  tx_id        u32 LE (identificador de transacción)
0x0C..0x0F  total_len    u32 LE (longitud total del JSON UTF-8)
0x10..0x13  chunk_offset u32 LE (múltiplo de 768)
0x14..0x17  chunk_len    u32 LE (máx 768 B; max_message=16,384 B)
0x18..      json_bytes   UTF-8 JSON: {"v":1,"id":N,"method":"...","params":{...}}
```
- **Pull fragmentation:** Si `total_len > 768`, la respuesta llega con `flags=0x01` (primeros 768 B) y el host envía pulls `msg_type=0x04, flags=0x00` incrementando `chunk_offset` de 768 en 768 hasta recibir `flags=0x02`.

---

## 3. Formatos Criptográficos y Contenedores de the third-party framework

Fuentes: `REA-QWEN/analysis/{vartd001_format,crypto_envelope,the third-party frameworkbundle_format,capsule_inventory}.md`.

### 3.1 `VARTD001` (`.vseal` / `.the third-party frameworkpart` cifrado — AES-256-GCM sin padding)
```text
0x00..0x07          magic       "VARTD001"
0x08..0x0B          header_len  u32 LE (H: 228 en core, 220 en font-engine)
0x0C..0x0C+H-1      json_hdr    UTF-8 JSON {release_id, role, nonce(12B hex), plaintext_size, plaintext_sha256}
0x0C+H..EOF-17      ciphertext  AES-256-GCM (longitud exacta = plaintext_size)
EOF-16..EOF-1       gcm_tag     16 B
```
- `core` (`2,520,519 B`): `nonce=bd3d3f32196069841a9e488b`, `plaintext_size=2,520,263`, `plaintext_sha256=c5a6eb8b75665fff37642490e336d485ee1783c7b595ecd2e3fcc6dbb0d14205`.
- `font-engine` (`74,906,677 B`): `nonce=f8f4fa8929364e3ee915c85d`, `plaintext_size=74,906,429`, `plaintext_sha256=abc6d4c0c97a2aa56d7cb82849cb5c20afa2ab8af08480fa412ae0c39f6a6aff`.

### 3.2 Sobre `WRAP` / `sealed.wrap` y Cadena de Descifrado TEE
- Formato archivo `the third-party framework-upload-wrap-*.the third-party frameworkpart` (161 B):
  `WRAP <server_nonce:16B hex> <iv:12B hex> <wrapped_key:32B hex> <tag:16B hex>\n`
- Evidencia TEE (`/data/export/exported/the third-party framework_evidence.json` o PLB1 `sealed.status`):
  `production_sn`, `rtk_header` (24 B: `[0..2]=10 00 00`, `[3..6]="VVVV"`, `[7..10]` var, `[11..15]=00*5`, `[16..23]` var), `rtk_ciphertext` (16 B = 1 bloque AES-128 único por sesión).
- Cadena (`🟡` derivación interna exacta de `cmac_wrap` aún en segmento virtualizado):
  `secreto_TEE_16B ← /dev/tee0 (ta_decrypt)` → `KEK = cmac_wrap(secreto_TEE, server_nonce)` → `DEK (32 B) = AES-GCM-Decrypt(KEK, iv, wrapped_key, tag)` → `THIRD-PARTYBND = AES-256-GCM-Decrypt(DEK, vartd.nonce, ciphertext, tag)`.

### 3.3 Claves Públicas Ed25519 (RFC 8032, 32 B raw) y Certificado `VPSIGN01`
- **`core.pub`:** `bfbe2eed5a03ce3a0fed40b3638f7a9ded466d874c01720801392af3b1bf5180`
- **`packages.pub`:** `f80d76b75b8a6f44b41f2c1e8b7833d0a8052c4e0f57c3ad19f5c5002dc78112`
- **`recovery.pub`:** `0a255b7f8dc823cc132b937bcc271944b3e9d5db11e350ee66d7f181c74146d3`
- **`VPSIGN01` (116 B en `sealed.begin`):**
  `[0..7]="VPSIGN01" | [8]=plugin_len(11) | [9..19]="font-engine" | [20..51]=delegated_pub (2e4e250e...4588) | [52..115]=Ed25519_Sign(packages.pub, b"THIRD-PARTY-PLUGIN-SIGNER-V1\x00" + cert[0:52])` (**✅ verificada**).

### 3.4 `THIRD-PARTYBND` v1 (`standard.the third-party frameworkbundle`, 963,205 B)
```text
0x00..0x1F  Header (32 B, <8sHHIIIQ): "THIRD-PARTYBND", ver=1, hdr_sz=32, count=4, toc_sz=639, flags=1, payload_sz=962470
0x20..0x29E TOC (639 B): count entradas de 120 + name_len B:
            [name_len:u32][entry_flags:u32][data_off:u64 rel a 0x2DF][data_sz:u64][sha256:32B][sig_ed25519:64B][name]
0x29F..0x2DE Firma global Ed25519 (64 B) sobre file[0:671] (Header||TOC) — ✅ verificada con packages.pub
0x2DF..EOF   4 paquetes .ipk (formato ar: debian-binary="2.0\n", control.tar.gz, data.tar.gz) — 4/4 SHA-256 y Ed25519 ✅
```

---

## 4. Formato Oficial de Firmware DJI `IM*H` v2

Fuente: `REA-QWEN/analysis/firmware_imh_format.md` (verificado en 15 objetos / 116 respuestas CDN).

```text
Offset      Tamaño  Campo             Detalle verificado
0x00        4       magic             49 4D 2A 48 ("IM*H")
0x04        4       header_ver        2
0x08        4       total_size        Tamaño exacto del archivo
0x0C        4       reserved          00 00 82 00 (CPLD = 00 00 00 00; byte 0x82 🟡)
0x10        4       header_size       0xE0 (0xC0 cabecera + 0x20 tabla 1 chunk)
0x14        4       signature_size    0x180 (384 B; RSA-3072 PSS/SHA-256 según o-gs)
0x18        4       payload_size      Tamaño [0x260, EOF) con padding a 32 B
0x1C        4       target_size       Igual a total_size
0x20..0x23  4       flags             00 00 00 00
0x24        4       auth_alg          0x00040003 (UFIE) | 0x00000003 (en claro)
0x28        4       auth_id           "PRAK"
0x2C        4       enc_id            "UFIE" (1500/1600) | "\0\0\0\0" (resto)
0x30        16      wrapped_key       No nulo en UFIE; ceros en el resto
0x40        32      module_id         "0000", "2803", "2805", "1403" (NUL-padded)
0x60        4       module_type       "CNFG", "CPLD", "ZV90", "GFSK"
0x64        4       module_ver        4 bytes invertidos (11 43 00 0A → 10.00.67.17)
0x68        4       date_bcd          AAAAMMDD invertido (19 10 26 20 → 2026-10-19)
0x6C        4       checksum_stored   -(sum_u32(header[0x6C=0] + tabla + payload)) mod 2^32
0x98        4       checksum_plain    sum_u32(chunk_lógico_pad4) (verificado en los 13 claros)
0x9C        4       chunk_count       1
0xA0        32      payload_sha256    SHA-256 de [0x260, EOF)
0xC0..0xDF  32      chunk_entry       <4sIIIQ8s: id, rel_off=0, logical_len, flags=0, addr=0, res=0
0xE0..0x25F 384     signature         384 B
0x260..EOF  var     payload           XML (CNFG) | ZIP OTA BLOCK (0900-1400) | UFIE (1500-1600) | CPLD/GFSK
```

---

## 5. Protocolo WebSocket Local de DJI Assistant 2 (`ws://localhost:19870/general`)

Fuentes: `REA-QWEN/scripts/dji_decode_keys.py`, `dji_ws_client.py`, `REA-QWEN/archivos.md` §18.

- **Transporte:** WebSocket texto/Base64 en `ws://localhost:19870/general` (otros hosts vistos en ASAR: `:19871/controller/p4_ext/`, `:9999`, `:19881`).
- **Cifrado:** **AES-256-CBC**, **IV = `\x00` × 16**, **PKCS7**, **Base64**.
  - **TX (Cliente → `DJIService.exe`):** `key = b"‹keyvault:ws_secret_key_enc›"` sobre JSON `{"CMD":"...","SEQ":N,"VALUE":{...}}`. *(valor redactado por política de privacidad; obtén el tuyo con `secrets/keyvault.py` / extracción en `secrets/README.md`)*
  - **RX (`DJIService.exe` → Cliente):** `key = b"‹keyvault:ws_secret_key_dec›"` → JSON.
- **Comandos identificados:** `get_file_list`, `get_log_list`, `download_file_list`, `export_log_list`, `download_data_file`.
