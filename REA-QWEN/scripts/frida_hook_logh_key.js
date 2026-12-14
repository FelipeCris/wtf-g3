// Hook de instrumentación para capturar la clave/IV de runtime de DJILog.dll.
//
// Target: Rijndael::init  ->  FUN_10014390 (RVA 0x14390, ImageBase 0x10000000)
//   Signature (thiscall): FUN_10014390(this=ECX, uint* key, void* iv, int keylen, size_t ivlen)
//   - key  : 32 B para AES-256 (keylen==0x20)
//   - iv   : 16 B (ivlen==0x10)
//
// También registra las 4 rutas crypto (2 globales DAT_1002d244, 2 derivadas de QString)
// para correlacionar cuál se usa al escribir .enc.
//
// Uso con frida CLI:
//   frida -l frida_hook_logh_key.js -o captures/logh_key.jsonl --no-pause <pid DJIService>
// O vía Python (ver logh_capture_key.py).

const OUT = (globalThis.__outPath) || null;
const LOGH_DEBUG = false;

function hex(buf) {
  let out = "";
  for (let i = 0; i < buf.length; i++) out += buf[i].toString(16).padStart(2, "0");
  return out;
}

function validAesLen(n) {
  return n === 16 || n === 24 || n === 32;
}

function sendRecord(obj) {
  if (OUT) {
    try { send({ type: "logh_key", data: obj }); } catch (e) {}
  } else {
    console.log(JSON.stringify(obj));
  }
}

function resolveBase() {
  let mods = Process.enumerateModules();
  for (let m of mods) {
    if (m.name.toLowerCase() === "djilog.dll") return m.base;
  }
  return null;
}

function installHooks(base) {
  const RVA_INIT   = 0x14390; // FUN_10014390 Rijndael::init
  const RVA_ENC_Q  = 0x111c0; // FUN_100111c0 (encrypt, QString key)
  const RVA_DEC_Q  = 0x11720; // FUN_10011720 (decrypt, QString key)
  const RVA_ENC_G  = 0x11380; // FUN_10011380 (encrypt, global DAT_1002d244)
  const RVA_DEC_G  = 0x11900; // FUN_10011900 (decrypt, global DAT_1002d244)

  // ---- Rijndael::init : captura clave + IV ----
  try {
    Interceptor.attach(base.add(RVA_INIT), {
      onEnter(args) {
        // FUN_10014390(uint* key, void* iv, int keylen, size_t ivlen) — x86 __thiscall (ECX=this).
        // En Frida x86 (ia32), ECX está en this.context.ecx y la pila en args[0..3].
        try {
          let ecx = (this.context && this.context.ecx !== undefined) ? this.context.ecx.toString() : null;
          let capturedPrimary = false;
          try {
            let kp = args[0], vp = args[1];
            let kl = args[2] ? args[2].toInt32() : 0;
            let vl = args[3] ? args[3].toInt32() : 0;
            if (kp && !kp.isNull() && vp && !vp.isNull() && validAesLen(kl) && validAesLen(vl)) {
              sendRecord({
                event: "rijndael_init", interp: "x86_thiscall_stack",
                this: ecx, keylen: kl, ivlen: vl,
                key: hex(new Uint8Array(kp.readByteArray(kl))),
                iv:  hex(new Uint8Array(vp.readByteArray(vl)))
              });
              capturedPrimary = true;
            }
          } catch (eB) { sendRecord({ event: "rijndael_init_err_primary", e: eB.toString() }); }

          if (!capturedPrimary) {
            try {
              let kp = args[1], vp = args[2];
              let kl = args[3] ? args[3].toInt32() : 32;
              let vl = args[4] ? args[4].toInt32() : 16;
              if (kl <= 0 || kl > 64) kl = 32;
              if (vl <= 0 || vl > 32) vl = 16;
              if (kp && !kp.isNull() && vp && !vp.isNull()) {
                sendRecord({
                  event: "rijndael_init", interp: "fallback_arg0_this",
                  this: args[0] ? args[0].toString() : null, keylen: kl, ivlen: vl,
                  key: hex(new Uint8Array(kp.readByteArray(kl))),
                  iv:  hex(new Uint8Array(vp.readByteArray(vl)))
                });
              }
            } catch (eA) { sendRecord({ event: "rijndael_init_err_fallback", e: eA.toString() }); }
          }
          if (LOGH_DEBUG) console.log("[+] init captured (primary=" + capturedPrimary + ")");
        } catch (e) {
          sendRecord({ event: "rijndael_init_error", error: e.toString() });
        }
      }
    });
    console.log("[+] hooked Rijndael::init @ " + base.add(RVA_INIT).toString());
  } catch (e) {
    console.log("[-] failed hook init: " + e);
  }

  // ---- Rutas crypto : contexto (puntero de datos + tamaño) ----
  const routes = [
    ["enc_q", RVA_ENC_Q], ["dec_q", RVA_DEC_Q],
    ["enc_g", RVA_ENC_G], ["dec_g", RVA_DEC_G]
  ];
  for (let r of routes) {
    try {
      let [label, rva] = r;
      Interceptor.attach(base.add(rva), {
        onEnter(args) {
          try {
            let rec = { event: "crypto_route", route: label, args: [] };
            for (let i = 0; i < 4; i++) rec.args.push(args[i] ? args[i].toString() : "null");
            sendRecord(rec);
          } catch (e) {}
        }
      });
      console.log("[+] hooked " + label + " @ " + base.add(rva).toString());
    } catch (e) {
      console.log("[-] failed hook " + r[0] + ": " + e);
    }
  }
}

function waitForModule(callback, timeoutMs) {
  let start = Date.now();
  let iv = setInterval(() => {
    let b = resolveBase();
    if (b) { clearInterval(iv); callback(b); return; }
    if (timeoutMs && (Date.now() - start) > timeoutMs) {
      clearInterval(iv);
      console.log("[-] timeout waiting for DJILog.dll");
    }
  }, 50);
}

// Punto de entrada: esperar carga del módulo (spawn/attach lo maneja frida).
waitForModule((base) => { installHooks(base); }, 30000);
