// frida_usb_rx_dump.js -- captura ACOTADA y SOLO-LECTURA del flujo USB de RX del
// analogico v2 (receptor -> decodificador) en las DJI Goggles 3.
//
// El lector `thirdparty-analog-host --reader --interface 7 --endpoint 0x88` recibe las
// transferencias del modem por USBDEVFS. Este agente engancha `ioctl` y, cuando el
// kernel entrega una URB completada (USBDEVFS_REAPURB / REAPURBNDELAY) del endpoint
// configurado, copia el payload recibido a un archivo en el dispositivo y cuenta el
// ritmo. No envia los bytes por el canal frida (seria lento y gastaria CPU): escribe
// a disco y se recoge despues con `adb pull`.
//
// GARANTIA SOLO-LECTURA: solo Memory.readByteArray (lee) y File (escribe en
// /data/local/tmp). Nada de Memory.write*/alloc*/patchCode, Interceptor.replace ni
// escritura en la memoria del proceso. No toca modem, flash ni OTP.
//
// CONFIG (globalThis.RX_CFG, todo opcional):
//   epMatch      : 0x88        endpoint a capturar (IN). Default 0x88.
//   outDir       : "/data/local/tmp/usbrx"   carpeta de volcado en el dispositivo.
//   maxDumps     : 200         para de volcar tras N URBs (sigue contando). Default 200.
//   maxBytesEach : 262144      tope por URB (256 KiB). Default 262144.
//   maxBytesTot  : 33554432    tope total volcado (32 MiB). Default 32 MiB.
//   rateMs       : 500         periodo del resumen de ritmo. Default 500.

'use strict';

var CFG = (typeof globalThis !== 'undefined' && globalThis.RX_CFG) ? globalThis.RX_CFG
        : (typeof RX_CFG !== 'undefined' ? RX_CFG : {});
var EP        = CFG.epMatch     != null ? (CFG.epMatch | 0) : 0x88;
var OUT       = CFG.outDir       || '/data/local/tmp/usbrx';
var MAXDUMPS  = CFG.maxDumps     != null ? (CFG.maxDumps | 0) : 200;
var MAXEACH   = CFG.maxBytesEach != null ? (CFG.maxBytesEach | 0) : 262144;
var MAXTOT    = CFG.maxBytesTot  != null ? (CFG.maxBytesTot | 0) : 33554432;
var RATEMS    = CFG.rateMs       != null ? (CFG.rateMs | 0) : 500;

function log(m) { console.log('[usbrx] ' + m); }

// struct usbdevfs_urb (aarch64 LP64): type@0 u8, endpoint@1 u8, status@4 i32,
// flags@8 u32, buffer@16 ptr, buffer_length@24 i32, actual_length@28 i32.
var O_EP = 1, O_STATUS = 4, O_BUFFER = 16, O_BUFLEN = 24, O_ACTLEN = 28;

var seq = 0;           // URBs del endpoint vistas
var dumped = 0;        // URBs volcadas a disco
var totBytes = 0;      // bytes volcados
var rateCount = 0, rateBytes = 0, rateT0 = Date.now();
function emitRate(force) {
    var now = Date.now(), dt = now - rateT0;
    if (!force && dt < RATEMS) return;
    if (dt <= 0) return;
    send({ t: 'rate', urbs_s: Math.round(rateCount * 1000 / dt),
           bytes_s: Math.round(rateBytes * 1000 / dt),
           seq: seq, dumped: dumped, tot: totBytes });
    rateCount = 0; rateBytes = 0; rateT0 = now;
}

function onReap(urbp) {
    if (urbp.isNull()) return;
    var ep = urbp.add(O_EP).readU8();
    if (ep !== EP) return;
    var actlen = urbp.add(O_ACTLEN).readS32();
    var status = urbp.add(O_STATUS).readS32();
    var buf = urbp.add(O_BUFFER).readPointer();
    seq++; rateCount++; if (actlen > 0) rateBytes += actlen;
    emitRate(false);
    if (actlen <= 0 || buf.isNull()) return;
    if (dumped >= MAXDUMPS || totBytes >= MAXTOT) return;
    var n = actlen; if (n > MAXEACH) n = MAXEACH;
    if (totBytes + n > MAXTOT) n = MAXTOT - totBytes;
    if (n <= 0) return;
    try {
        // Envia los bytes por el canal frida (data = 2do arg de send); el driver los
        // guarda en el PC. Sin API de archivos del dispositivo.
        send({ t: 'dump', seq: seq, ep: ep, status: status, actual: actlen, saved: n },
             buf.readByteArray(n));
        dumped++; totBytes += n;
        if (dumped === MAXDUMPS || totBytes >= MAXTOT)
            log('tope de volcado alcanzado (dumps=' + dumped + ' bytes=' + totBytes + '); sigo contando ritmo');
    } catch (e) { log('error volcando seq=' + seq + ': ' + e.message); }
}

function install() {
    var ioctl = Module.findGlobalExportByName('ioctl');
    Interceptor.attach(ioctl, {
        onEnter: function (args) {
            var req = args[1].toInt32() >>> 0;
            // USBDEVFS_REAPURB=_IOW('U',12,ptr), REAPURBNDELAY=nr 13: bajos 16 bits 0x550c/0x550d
            var low = req & 0xffff;
            this.isReap = (low === 0x550c || low === 0x550d);
            if (this.isReap) this.pp = args[2];   // void** -> *pp = urb al volver
        },
        onLeave: function (retval) {
            if (!this.isReap) return;
            if (retval.toInt32() !== 0) return;   // solo URBs entregadas OK
            try { onReap(this.pp.readPointer()); } catch (e) { }
        }
    });
    log('instalado: ep=0x' + EP.toString(16) + ' maxDumps=' + MAXDUMPS +
        ' maxEach=' + MAXEACH + ' outDir=' + OUT);
    send({ t: 'ready', ep: EP, outDir: OUT });
}

rpc.exports = {
    status: function () { return { seq: seq, dumped: dumped, totBytes: totBytes }; },
    flush: function () { emitRate(true); return { seq: seq, dumped: dumped, totBytes: totBytes }; }
};

install();
