// usb_dump_frida.js -- generic buffer dumper (backup path for the USB capture tool)
//
// Backup mechanism for when the kernel usbmon interface is unavailable
// (no CONFIG_USB_MON). It hooks ONE function -- given by module+symbol, by
// module+offset, or by absolute address -- and, on each call, dumps a buffer
// described by a pointer argument and a length argument to a file ON THE DEVICE.
// It is fully generic: which function and which argument indices are the
// pointer/length is passed as configuration, so the sealed-object front can
// point it at the loader function that holds the decrypted firmware without
// changing this script.
//
// It only READS process memory and writes capture files; it never modifies
// arguments, return values or traffic. Config comes from globalThis.USBDUMP_CFG,
// which Capture-FridaBuffer.ps1 prepends; rpc.exports.configure() is also
// available when driving from a frida-python host.
//
// CONFIG (all optional except a target):
//   module    : "libanalog_loader.so"        (module to resolve symbol/offset in)
//   symbol    : "av_protected_upload_v1"     (exported symbol name) -- or
//   offset    : "0x3f200"                     (hex file/module offset) -- or
//   address   : "0x7fabcd1234"                (absolute runtime address)
//   ptrArg    : 1          (zero-based index of the buffer-POINTER argument)
//   lenArg    : 2          (zero-based index of the buffer-LENGTH argument)
//   lenConst  : 32768      (use a fixed length instead of an argument)
//   outDir    : "/data/local/tmp/usbdump"     (device dir for dumped buffers)
//   maxBytes  : 4194304    (cap per dump, default 4 MiB)
//   maxDumps  : 64         (stop after N dumps, default 64)
//   onLeave   : false      (read the buffer on return instead of on entry)
//
// Dumps: <outDir>/dump-<seq>-<len>.bin   (+ a manifest.txt with seq,len).
// Pull them with Capture-FridaBuffer.ps1 -Pull. NEVER commit captured buffers.

'use strict';

var CFG = (typeof globalThis !== 'undefined' && globalThis.USBDUMP_CFG) || {};

function log(m) { console.log('[usbdump] ' + m); }

function resolveTarget(cfg) {
    if (cfg.address) {
        return ptr(cfg.address);
    }
    if (cfg.symbol) {
        // Prefer a module-scoped lookup when a module is given.
        if (cfg.module) {
            var m = Process.findModuleByName(cfg.module);
            if (m) {
                var e = m.findExportByName(cfg.symbol);
                if (e) return e;
            }
        }
        var ex = Module.findExportByName(cfg.module || null, cfg.symbol);
        if (ex) return ex;
        // Fall back to DebugSymbol (works for non-exported symbols with symtab).
        var ds = DebugSymbol.fromName(cfg.symbol);
        if (ds && !ds.address.isNull()) return ds.address;
        throw new Error('symbol not found: ' + cfg.symbol);
    }
    if (cfg.offset) {
        if (!cfg.module) throw new Error('offset needs module');
        var mod = Process.getModuleByName(cfg.module);
        return mod.base.add(ptr(cfg.offset));
    }
    throw new Error('no target: set address, symbol, or module+offset');
}

function ensureDir(dir) {
    try {
        var mkdir = new NativeFunction(Module.getExportByName(null, 'mkdir'),
                                       'int', ['pointer', 'int']);
        mkdir(Memory.allocUtf8String(dir), 0x1ff /* 0777 */);
    } catch (e) { /* best effort */ }
}

function dumpBuffer(seq, p, len) {
    var cap = CFG.maxBytes || (4 * 1024 * 1024);
    if (len > cap) { log('WARN truncating dump ' + seq + ' from ' + len + ' to ' + cap); len = cap; }
    if (len <= 0) { log('skip dump ' + seq + ' (len=' + len + ')'); return; }
    var outDir = CFG.outDir || '/data/local/tmp/usbdump';
    var path = outDir + '/dump-' + seq + '-' + len + '.bin';
    var bytes = Memory.readByteArray(p, len);
    var f = new File(path, 'wb');
    f.write(bytes);
    f.close();
    var man = new File(outDir + '/manifest.txt', 'a');
    man.write('seq=' + seq + ' len=' + len + ' ptr=' + p + '\n');
    man.close();
    log('dumped seq=' + seq + ' len=' + len + ' -> ' + path);
}

var g_seq = 0;
var g_installed = false;

function install(cfg) {
    if (g_installed) { log('already installed'); return; }
    for (var k in cfg) CFG[k] = cfg[k];
    var outDir = CFG.outDir || '/data/local/tmp/usbdump';
    ensureDir(outDir);
    var target = resolveTarget(CFG);
    var ptrArg = (CFG.ptrArg !== undefined) ? CFG.ptrArg : 0;
    var lenArg = (CFG.lenArg !== undefined) ? CFG.lenArg : 1;
    var maxDumps = CFG.maxDumps || 64;
    var onLeave = !!CFG.onLeave;

    log('hooking ' + target + ' ptrArg=' + ptrArg +
        ' lenArg=' + (CFG.lenConst ? ('const ' + CFG.lenConst) : lenArg) +
        ' onLeave=' + onLeave + ' outDir=' + outDir);

    Interceptor.attach(target, {
        onEnter: function (args) {
            this.ptr = args[ptrArg];
            this.len = CFG.lenConst ? CFG.lenConst : args[lenArg].toInt32();
            if (!onLeave) {
                if (g_seq >= maxDumps) return;
                try { dumpBuffer(g_seq++, this.ptr, this.len); }
                catch (e) { log('ERR ' + e.message); }
            }
        },
        onLeave: function (retval) {
            if (!onLeave) return;
            if (g_seq >= maxDumps) return;
            try { dumpBuffer(g_seq++, this.ptr, this.len); }
            catch (e) { log('ERR ' + e.message); }
        }
    });
    g_installed = true;
    log('installed (read-only; never modifies args/traffic)');
}

rpc.exports = {
    configure: function (cfg) { install(cfg || {}); },
    status: function () { return { installed: g_installed, dumps: g_seq }; }
};

// Auto-install when a target is already configured via globalThis.USBDUMP_CFG.
if (CFG && (CFG.address || CFG.symbol || CFG.offset)) {
    try { install({}); } catch (e) { log('install failed: ' + e.message); }
} else {
    log('no target in USBDUMP_CFG; call rpc.exports.configure({...}) to arm.');
}
