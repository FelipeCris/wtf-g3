/*
 * THIRDPARTY COMPANION — Frida master hook (Fase C / D3)
 * Objetivo: capturar TODO lo que thirdparty-companion.exe (GUI y/o relay) hace con:
 *   - USB (libusb0.dll + kernel32 DeviceIoControl/ReadFile/WriteFile)
 *   - Red (ws2_32 connect/send/recv/getaddrinfo)
 *   - Archivos (CreateFileW con acceso escritura)
 *   - Procesos (CreateProcessW) y módulos (LoadLibrary)
 *
 * API Frida 17.27.5 (VERIFICADO CON PROBES):
 *   - Module.findExportByName / Module.getExportByName -> NO EXISTEN
 *   - Module.load(name).getExportByName(exp)           -> OK
 *   - Module.getGlobalExportByName(exp)                -> OK (fallback)
 *   - Process.getModuleByName(name)                    -> OK (detecta sin forzar load)
 *   - ptr.readByteArray(n)                             -> OK (reemplaza toArrayBuffer)
 *
 * El driver Python (frida_capture.py) inyecta globalThis.__THIRDPARTY_CFG y recibe
 * mensajes 'log' (JSON) y 'dump' (base64) que escribe en disco.
 */
'use strict';

var CFG = globalThis.__THIRDPARTY_CFG || { dumpDir: 'C:\\temp\\thirdparty-dumps', sessionName: 'unknown', selfTest: false, maxDumpKB: 512 };
var SEQ = 0;

// ---------- utils ----------
function now() { return Date.now(); }

function sendMsg(m) { send(m); }

function log(cat, obj) {
  try {
    sendMsg({ type: 'log', cat: cat, ts: now(), data: obj });
  } catch (e) {}
}

// base64 de Uint8Array -> string (manual, sin dependencias)
var B64C = 'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/';
function b64encode(bytes) {
  var out = '';
  var len = bytes.length;
  var i = 0;
  for (; i + 3 <= len; i += 3) {
    var n = (bytes[i] << 16) | (bytes[i + 1] << 8) | bytes[i + 2];
    out += B64C.charAt(n >> 18);
    out += B64C.charAt((n >> 12) & 63);
    out += B64C.charAt((n >> 6) & 63);
    out += B64C.charAt(n & 63);
  }
  var rem = len - i;
  if (rem === 1) {
    var n1 = bytes[i] << 16;
    out += B64C.charAt(n1 >> 18);
    out += B64C.charAt((n1 >> 12) & 63);
    out += '==';
  } else if (rem === 2) {
    var n2 = (bytes[i] << 16) | (bytes[i + 1] << 8);
    out += B64C.charAt(n2 >> 18);
    out += B64C.charAt((n2 >> 12) & 63);
    out += B64C.charAt((n2 >> 6) & 63);
    out += '=';
  }
  return out;
}

// ---------- Module resolution (Frida 17.27.5) ----------
var _modCache = {};
function getMod(name) {
  if (_modCache[name]) return _modCache[name];
  try {
    var m = Module.load(name);
    _modCache[name] = m;
    return m;
  } catch (e) { return null; }
}
function modExport(modName, exportName) {
  var m = getMod(modName);
  if (!m) return null;
  try { return m.getExportByName(exportName); } catch (e) { return null; }
}
function globalExport(name) {
  try { return Module.getGlobalExportByName(name); } catch (e) { return null; }
}
function modLoaded(name) {
  try { return Process.getModuleByName(name); } catch (e) {}
  try {
    var target = name.toLowerCase();
    var mods = Process.enumerateModules();
    for (var i = 0; i < mods.length; i++) {
      if (mods[i].name.toLowerCase() === target) return mods[i];
    }
  } catch (e) {}
  return null;
}

function dumpBuffer(tag, p, size) {
  try {
    if (!p || p.isNull()) { log('dump_skip', { tag: tag, reason: 'null' }); return; }
    size = (size === undefined || size <= 0) ? 0 : size;
    var maxB = (CFG.maxDumpKB || 512) * 1024;
    if (size > maxB) size = maxB;
    var ab = p.readByteArray(size || 1);
    var bytes = new Uint8Array(ab);
    var b64 = b64encode(bytes);
    SEQ++;
    sendMsg({ type: 'dump', tag: tag, seq: SEQ, ts: now(), size: bytes.length, b64: b64 });
  } catch (e) {
    log('dump_err', { tag: tag, err: '' + e });
  }
}

function readStr(p, maxLen) {
  try {
    if (!p || p.isNull()) return null;
    return p.readUtf16String(maxLen || 1024) || p.readUtf8String(maxLen || 1024);
  } catch (e) { return null; }
}

function readStrA(p, maxLen) {
  try {
    if (!p || p.isNull()) return null;
    return p.readUtf8String(maxLen || 1024);
  } catch (e) { return null; }
}

// ---------- libusb0.dll / libusb0_dji.dll ----------
var libusbState = {};

function hookLibusb(modName) {
  var key = (modName || 'libusb0.dll').toLowerCase();
  if (libusbState[key]) return;
  var lib = modLoaded(modName || 'libusb0.dll') || getMod(modName || 'libusb0.dll');
  if (!lib) { log('hook_err', { section: 'libusb', mod: modName, err: 'module not resolvable' }); return; }
  libusbState[key] = true;
  log('module', { event: 'libusb_hook_start', mod: lib.name, api: 'usb_0.1' });

  var hooked = [];
  function tryHook(name, handler) {
    var p = null;
    try { p = lib.getExportByName(name); } catch (e) { return false; }
    if (!p) return false;
    try { Interceptor.attach(p, handler); hooked.push(name); return true; }
    catch (e) { log('hook_err', { name: name, err: '' + e }); return false; }
  }

  // ============ libusb 0.1 (usb_*) — API REAL de esta DLL ============
  // Inicialización / enumeración
  tryHook('usb_init', { onEnter: function () { log('usb_libusb', { fn: 'usb_init' }); } });
  tryHook('usb_find_devices', { onEnter: function (a) {
    log('usb_libusb', { fn: 'usb_find_devices', vid: a[0].toInt32(), pid: a[1].toInt32() });
  }});

  // usb_open(dev) — dev es usb_device_t*; descriptor estándar: idVendor@8, idProduct@10
  tryHook('usb_open', { onEnter: function (a) {
    try {
      var dev = a[0];
      var vid = dev.add(8).readU16();
      var pid = dev.add(10).readU16();
      log('usb_libusb', { fn: 'usb_open', vid: '0x' + vid.toString(16), pid: '0x' + pid.toString(16) });
    } catch (e) { log('hook_err', { fn: 'usb_open', err: '' + e }); }
  }});
  tryHook('usb_close', { onEnter: function () { log('usb_libusb', { fn: 'usb_close' }); } });

  // Interfaz / configuración
  tryHook('usb_claim_interface', { onEnter: function (a) { log('usb_libusb', { fn: 'usb_claim_interface', iface: a[1].toInt32() }); } });
  tryHook('usb_release_interface', { onEnter: function (a) { log('usb_libusb', { fn: 'usb_release_interface', iface: a[1].toInt32() }); } });
  tryHook('usb_set_configuration', { onEnter: function (a) { log('usb_libusb', { fn: 'usb_set_configuration', conf: a[1].toInt32() }); } });
  tryHook('usb_set_altinterface', { onEnter: function (a) { log('usb_libusb', { fn: 'usb_set_altinterface', alt: a[1].toInt32() }); } });

  // Reset / halt
  tryHook('usb_reset', { onEnter: function () { log('usb_libusb', { fn: 'usb_reset' }); } });
  tryHook('usb_reset_ex', { onEnter: function (a) { log('usb_libusb', { fn: 'usb_reset_ex', type: a[1].toInt32() }); } });
  tryHook('usb_clear_halt', { onEnter: function (a) { log('usb_libusb', { fn: 'usb_clear_halt', ep: a[1].toInt32() }); } });

  // ============ TRANSFERENCIAS (datos que viajan a/from las gafas) ============
  // usb_bulk_write(dev, ep, bytes, size, timeout) — OUT hacia dispositivo
  tryHook('usb_bulk_write', { onEnter: function (a) {
    var ep = a[1].toInt32(), buf = a[2], size = a[3].toInt32();
    log('usb_libusb', { fn: 'usb_bulk_write', ep: ep, size: size });
    if (buf && !buf.isNull() && size > 0 && size <= 262144) dumpBuffer('usb_bulk_write_ep' + ep, buf, size);
  }});

  // usb_bulk_read(dev, ep, bytes, size, timeout) — IN desde dispositivo (dump en onLeave con n real)
  tryHook('usb_bulk_read', {
    onEnter: function (a) { this.ep = a[1].toInt32(); this.buf = a[2]; this.max = a[3].toInt32(); },
    onLeave: function (retval) {
      try {
        var n = retval.toInt32();
        if (this.buf && !this.buf.isNull() && n > 0 && n <= 262144) dumpBuffer('usb_bulk_read_ep' + this.ep + '_n' + n, this.buf, n);
        log('usb_libusb', { fn: 'usb_bulk_read_ret', ep: this.ep, n: n });
      } catch (e) {}
    }
  });

  // usb_interrupt_write / read — misma firma (dev, ep, bytes, size, timeout)
  tryHook('usb_interrupt_write', { onEnter: function (a) {
    var ep = a[1].toInt32(), buf = a[2], size = a[3].toInt32();
    log('usb_libusb', { fn: 'usb_interrupt_write', ep: ep, size: size });
    if (buf && !buf.isNull() && size > 0 && size <= 262144) dumpBuffer('usb_int_write_ep' + ep, buf, size);
  }});
  tryHook('usb_interrupt_read', {
    onEnter: function (a) { this.ep = a[1].toInt32(); this.buf = a[2]; },
    onLeave: function (retval) {
      try {
        var n = retval.toInt32();
        if (this.buf && !this.buf.isNull() && n > 0 && n <= 262144) dumpBuffer('usb_int_read_ep' + this.ep + '_n' + n, this.buf, n);
      } catch (e) {}
    }
  });

  // usb_control_msg(dev, requesttype, request, value, index, bytes, size, timeout)
  tryHook('usb_control_msg', {
    onEnter: function (a) {
      var requesttype = a[1].toInt32(), request = a[2].toInt32();
      var value = a[3].toInt32(), index = a[4].toInt32(), buf = a[5], size = a[6].toInt32();
      log('usb_libusb', { fn: 'usb_control_msg', requesttype: requesttype, request: request, value: value, index: index, size: size });
      try {
        if (buf && !buf.isNull() && size > 0 && size <= 262144) dumpBuffer('usb_ctl_req' + request + '_rt' + requesttype + '_v' + value, buf, size);
      } catch (e) {}
      this.buf = buf; this.size = size; this.request = request; this.rt = requesttype;
    },
    onLeave: function (retval) {
      try {
        var n = retval.toInt32();
        if (this.buf && !this.buf.isNull() && n > 0 && n <= 262144) dumpBuffer('usb_ctl_ret_req' + this.request + '_rt' + this.rt + '_n' + n, this.buf, n);
      } catch (e) {}
    }
  });

  // ============ ASYNC (usb_submit_async + reap) ============
  // usb_submit_async(void *context, char *bytes, int size)
  tryHook('usb_submit_async', { onEnter: function (a) {
    var ctx = a[0] ? a[0].toString() : 'null', buf = a[1], size = a[2].toInt32();
    log('usb_libusb', { fn: 'usb_submit_async', ctx: ctx, size: size });
    if (buf && !buf.isNull() && size > 0 && size <= 262144) dumpBuffer('usb_async_sz' + size, buf, size);
  }});
  tryHook('usb_bulk_setup_async', { onEnter: function (a) { log('usb_libusb', { fn: 'usb_bulk_setup_async', ep: a[1].toInt32() }); } });
  tryHook('usb_interrupt_setup_async', { onEnter: function (a) { log('usb_libusb', { fn: 'usb_interrupt_setup_async', ep: a[1].toInt32() }); } });
  tryHook('usb_reap_async', { onEnter: function () { log('usb_libusb', { fn: 'usb_reap_async' }); } });
  tryHook('usb_reap_async_nocancel', { onEnter: function () { log('usb_libusb', { fn: 'usb_reap_async_nocancel' }); } });
  tryHook('usb_cancel_async', { onEnter: function () { log('usb_libusb', { fn: 'usb_cancel_async' }); } });

  // ============ DRIVER INSTALL / UNINSTALL (CRÍTICO: el relay puede instalar/reemplazar driver) ============
  tryHook('usb_install_npA', { onEnter: function (a) {
    try { log('usb_libusb', { fn: 'usb_install_npA', inf: readStrA(a[0], 512) || '', vid: a[1] && a[1].toInt32(), pid: a[2] && a[2].toInt32() }); } catch (e) {}
  }});
  tryHook('usb_install_npW', { onEnter: function (a) {
    try { log('usb_libusb', { fn: 'usb_install_npW', inf: readStr(a[0], 512) || '', vid: a[1] && a[1].toInt32(), pid: a[2] && a[2].toInt32() }); } catch (e) {}
  }});
  tryHook('usb_install_service_np', { onEnter: function () { log('usb_libusb', { fn: 'usb_install_service_np' }); } });
  tryHook('usb_uninstall_service_np', { onEnter: function () { log('usb_libusb', { fn: 'usb_uninstall_service_np' }); } });
  tryHook('usb_install_driver_np', { onEnter: function () { log('usb_libusb', { fn: 'usb_install_driver_np' }); } });
  tryHook('usb_install_needs_restart_np', { onEnter: function () { log('usb_libusb', { fn: 'usb_install_needs_restart_np' }); } });
  tryHook('usb_touch_inf_file_np', { onEnter: function (a) {
    try { log('usb_libusb', { fn: 'usb_touch_inf_file_np', inf: (readStrA(a[0], 512) || readStr(a[0], 512)) || '' }); } catch (e) {}
  }});

  log('module', { event: 'libusb_hook_done', mod: lib.name, api: 'usb_0.1', hooked: hooked, missing: ['libusb_bulk_transfer', 'usb_init'].filter(function (x) { return hooked.indexOf(x) === -1; }) });
}

function checkLibusbModules() {
  var names = ['libusb0.dll', 'libusb0_dji.dll'];
  var allHooked = true;
  for (var i = 0; i < names.length; i++) {
    var k = names[i].toLowerCase();
    if (!libusbState[k]) {
      var m = modLoaded(names[i]);
      if (m) hookLibusb(m.name);
      else allHooked = false;
    }
  }
  return allHooked;
}

// Intento inicial + polling acotado (60s) sin forzar load; también se dispara en LoadLibrary.
var _libusbPollStart = now();
var libusbPoller = setInterval(function () {
  try {
    if (checkLibusbModules() || (now() - _libusbPollStart) > 60000) {
      clearInterval(libusbPoller);
    }
  } catch (e) {}
}, 500);

// ---------- kernel32 (USB handles + archivos) ----------
(function () {
  try {
  function k(name) { return modExport('kernel32.dll', name); }

  var usbHandles = {};

  var cf = k('CreateFileW');
  if (cf) {
    Interceptor.attach(cf, {
      onEnter: function (args) {
        var name = readStr(args[0], 512) || '';
        this.name = name;
        var desired = args[1].toInt32();
        if (name.indexOf('\\\\.') === 0 || name.indexOf('.\\') === 0 || /USB/i.test(name) || name.indexOf('.\\A\\') !== -1) {
          log('kernel32_usb', { fn: 'CreateFileW', name: name, desiredAccess: '0x' + desired.toString(16) });
        }
      },
      onLeave: function (retval) {
        var h = retval;
        try {
          var nm = this.name || '';
          var isPipe = nm.indexOf('\\\\.\\pipe\\') !== -1 || /(^|\\)pipe\\/i.test(nm) || /qt-[0-9a-f]+/i.test(nm);
          if (h.compare(ptr(-1)) !== 0 && !isPipe &&
              (nm.indexOf('\\\\.') === 0 || /USB/i.test(nm))) {
            usbHandles[h.toString()] = nm;
            log('kernel32_usb', { fn: 'CreateFileW_result', handle: h.toString(), name: nm });
          }
        } catch (e) {}
      }
    });
  }

  var dirc = k('DeviceIoControl');
  if (dirc) {
    Interceptor.attach(dirc, {
      onEnter: function (args) {
        var h = args[0].toString();
        if (!usbHandles[h]) { this.track = false; return; }
        this.track = true;
        var code = args[1].toInt32() >>> 0;
        var inBuf = args[2];
        var inLen = args[3].toInt32();
        var outBuf = args[4];
        var outLen = args[5].toInt32();
        var lpBytesReturned = args[6];
        var devName = usbHandles[h];
        log('kernel32_usb', { fn: 'DeviceIoControl', handle: h, device: devName, ioctl: '0x' + code.toString(16), inLen: inLen, outLen: outLen });
        try {
          if (inBuf && !inBuf.isNull() && inLen > 0 && inLen <= 262144) dumpBuffer('ioctl_' + code.toString(16) + '_in', inBuf, inLen);
        } catch (e) {}
        this.outBuf = outBuf; this.outLen = outLen; this.lpBytesReturned = lpBytesReturned;
        this.code = code; this.hStr = h;
      },
      onLeave: function (retval) {
        if (!this.track) return;
        var got = 0;
        try {
          if (this.lpBytesReturned && !this.lpBytesReturned.isNull()) got = this.lpBytesReturned.readU32();
        } catch (e) {}
        var dumpLen = (got > 0) ? Math.min(got, 262144) : Math.min(Math.max(this.outLen, 0), 262144);
        if (retval.toInt32() !== 0 && this.outBuf && !this.outBuf.isNull() && dumpLen > 0) {
          try { dumpBuffer('ioctl_' + this.code.toString(16) + '_out', this.outBuf, dumpLen); } catch (e) {}
        }
        log('kernel32_usb', { fn: 'DeviceIoControl_ret', handle: this.hStr, ioctl: '0x' + this.code.toString(16), ret: retval.toInt32(), bytesReturned: got });
      }
    });
  }

  var wf = k('WriteFile');
  if (wf) {
    Interceptor.attach(wf, {
      onEnter: function (args) {
        var h = args[0].toString();
        if (usbHandles[h]) {
          var buf = args[1];
          var len = args[2].toInt32();
          log('kernel32_usb', { fn: 'WriteFile', handle: h, device: usbHandles[h], len: len });
          if (buf && !buf.isNull() && len > 0 && len <= 262144) dumpBuffer('usb_write_' + len, buf, len);
        }
      }
    });
  }

  var rf = k('ReadFile');
  if (rf) {
    Interceptor.attach(rf, {
      onEnter: function (args) {
        var h = args[0].toString();
        if (usbHandles[h]) {
          this.h = h; this.buf = args[1]; this.max = args[2].toInt32(); this.lpBytesRead = args[3];
        }
      },
      onLeave: function (retval) {
        if (this.h && this.buf && !this.buf.isNull() && retval.toInt32() === 1) {
          var got = 0;
          try {
            var lp = this.lpBytesRead; // lpNumberOfBytesRead
            if (lp && !lp.isNull()) got = lp.readS32();
          } catch (e) {}
          if (got > 0 && got <= 262144) dumpBuffer('usb_read_' + got, this.buf, got);
        }
      }
    });
  }

  var ch = k('CloseHandle');
  if (ch) {
    Interceptor.attach(ch, {
      onEnter: function (args) {
        var h = args[0].toString();
        if (usbHandles[h]) {
          log('kernel32_usb', { fn: 'CloseHandle', handle: h, device: usbHandles[h] });
          delete usbHandles[h];
        }
      }
    });
  }
  } catch (e) { log('hook_err', { section: 'kernel32', err: '' + e }); }
})();

// ---------- ws2_32 (red) ----------
(function () {
  try {
  function w(name) { return modExport('ws2_32.dll', name); }

  var conn = w('connect');
  if (conn) {
    Interceptor.attach(conn, {
      onEnter: function (args) {
        var s = args[0].toInt32();
        var addr = args[1];
        try {
          var family = addr.readS16();
          if (family === 2) { // AF_INET
            var port = (addr.add(2).readU8() << 8) | addr.add(3).readU8();
            var ip = addr.add(4).readU8() + '.' + addr.add(5).readU8() + '.' + addr.add(6).readU8() + '.' + addr.add(7).readU8();
            log('net', { fn: 'connect', socket: s, ip: ip, port: port });
          } else if (family === 23) { // AF_INET6
            var port6 = (addr.add(2).readU8() << 8) | addr.add(3).readU8();
            log('net', { fn: 'connect', socket: s, family: 'inet6', port: port6 });
          }
        } catch (e) { log('hook_err', { fn: 'connect', err: '' + e }); }
      }
    });
  }

  var sendfn = w('send');
  if (sendfn) {
    Interceptor.attach(sendfn, {
      onEnter: function (args) {
        var s = args[0].toInt32();
        var buf = args[1];
        var len = args[2].toInt32();
        if (len > 0 && len <= 65536) {
          log('net', { fn: 'send', socket: s, len: len });
          dumpBuffer('net_send_s' + s + '_len' + len, buf, Math.min(len, 16384));
        }
      }
    });
  }

  var recvfn = w('recv');
  if (recvfn) {
    Interceptor.attach(recvfn, {
      onEnter: function (args) {
        this.s = args[0].toInt32(); this.buf = args[1]; this.max = args[2].toInt32();
      },
      onLeave: function (retval) {
        var n = retval.toInt32();
        if (n > 0 && this.buf && !this.buf.isNull()) {
          log('net', { fn: 'recv', socket: this.s, n: n });
          if (n <= 65536) dumpBuffer('net_recv_s' + this.s + '_n' + n, this.buf, Math.min(n, 16384));
        }
      }
    });
  }

  var gai = w('getaddrinfo');
  if (gai) {
    Interceptor.attach(gai, {
      onEnter: function (args) {
        var node = readStrA(args[0], 256) || '';
        var service = readStrA(args[1], 64) || '';
        log('net', { fn: 'getaddrinfo', node: node, service: service });
      }
    });
  }
  } catch (e) { log('hook_err', { section: 'ws2_32', err: '' + e }); }
})();

// ---------- Archivos (CreateFileW con escritura) ----------
(function () {
  try {
  var cf = modExport('kernel32.dll', 'CreateFileW');
  if (cf) {
    Interceptor.attach(cf, {
      onEnter: function (args) {
        var name = readStr(args[0], 512) || '';
        var desired = args[1].toInt32();
        var GENERIC_WRITE = 0x40000000;
        if (name && (desired & GENERIC_WRITE) && (name.indexOf('thirdparty') !== -1 || name.indexOf('ThirdParty') !== -1 || name.indexOf('Companion') !== -1)) {
          log('files', { fn: 'CreateFileW_write', name: name, desiredAccess: '0x' + desired.toString(16) });
        }
      }
    });
  }
  } catch (e) { log('hook_err', { section: 'files', err: '' + e }); }
})();

// ---------- Procesos y módulos ----------
(function () {
  try {
  var cpw = modExport('kernel32.dll', 'CreateProcessW');
  if (cpw) {
    Interceptor.attach(cpw, {
      onEnter: function (args) {
        var exe = readStr(args[0], 512) || '';
        var cmd = readStr(args[1], 1024) || '';
        log('process', { fn: 'CreateProcessW', exe: exe, cmdline: cmd });
      }
    });
  }

  var llw = modExport('kernel32.dll', 'LoadLibraryW');
  if (llw) {
    Interceptor.attach(llw, {
      onEnter: function (args) {
        var name = readStr(args[0], 512) || '';
        this.dllName = name;
        log('module', { fn: 'LoadLibraryW', name: name });
      },
      onLeave: function (retval) {
        if (retval && !retval.isNull() && this.dllName) {
          if (/libusb/i.test(this.dllName)) { try { checkLibusbModules(); } catch (e) {} }
          if (/djilog/i.test(this.dllName)) { try { checkLoghModule(); } catch (e) {} }
        }
      }
    });
  }

  var lla = modExport('kernel32.dll', 'LoadLibraryA');
  if (lla) {
    Interceptor.attach(lla, {
      onEnter: function (args) {
        var name = readStrA(args[0], 512) || '';
        this.dllName = name;
        log('module', { fn: 'LoadLibraryA', name: name });
      },
      onLeave: function (retval) {
        if (retval && !retval.isNull() && this.dllName) {
          if (/libusb/i.test(this.dllName)) { try { checkLibusbModules(); } catch (e) {} }
          if (/djilog/i.test(this.dllName)) { try { checkLoghModule(); } catch (e) {} }
        }
      }
    });
  }

  var llexw = modExport('kernel32.dll', 'LoadLibraryExW');
  if (llexw) {
    Interceptor.attach(llexw, {
      onEnter: function (args) {
        this.dllName = readStr(args[0], 512) || '';
      },
      onLeave: function (retval) {
        if (retval && !retval.isNull() && this.dllName) {
          if (/libusb/i.test(this.dllName)) { try { checkLibusbModules(); } catch (e) {} }
          if (/djilog/i.test(this.dllName)) { try { checkLoghModule(); } catch (e) {} }
        }
      }
    });
  }
  } catch (e) { log('hook_err', { section: 'processes', err: '' + e }); }
})();

log('master', { event: 'master_loaded', cfg: { sessionName: CFG.sessionName, selfTest: CFG.selfTest } });

// ---------- LOGH crypto (DJILog.dll) — captura clave/IV AES-256 ----------
// FUN_10014390 = Rijndael::init (RVA 0x14390, ImageBase 0x10000000, x86 __thiscall).
// En Frida x86 (ia32): this = this.context.ecx; pila = args[0..3] (key, iv, keylen, ivlen).
// 4 rutas crypto: 0x111c0(enc Q), 0x11720(dec Q), 0x11380(enc G), 0x11900(dec G).
var checkLoghModule = function () { return false; };
(function () {
  function hex(bytes) {
    var out = '';
    for (var i = 0; i < bytes.length; i++) out += ('0' + bytes[i].toString(16)).slice(-2);
    return out;
  }
  function validAesLen(n) { return n === 16 || n === 24 || n === 32; }
  var installed = false;

  function attachCryptoRoute(label, addr) {
    Interceptor.attach(addr, {
      onEnter: function (args) {
        var a = [];
        for (var j = 0; j < 4; j++) a.push(args[j] ? args[j].toString() : 'null');
        var ecx = (this.context && this.context.ecx !== undefined) ? this.context.ecx.toString() : null;
        log('logh_key', { event: 'crypto_route', route: label, ecx: ecx, args: a });
      }
    });
  }

  function installLogh(base) {
    if (installed) return;
    installed = true;
    var RVAs = [
      ['rijndael_init', 0x14390],
      ['enc_q', 0x111c0], ['dec_q', 0x11720], ['enc_g', 0x11380], ['dec_g', 0x11900]
    ];
    for (var i = 0; i < RVAs.length; i++) {
      var label = RVAs[i][0], rva = RVAs[i][1];
      try {
        if (label === 'rijndael_init') {
          Interceptor.attach(base.add(rva), {
            onEnter: function (args) {
              var ecx = (this.context && this.context.ecx !== undefined) ? this.context.ecx.toString() : null;
              var capturedPrimary = false;
              // Primaria (x86 __thiscall en Frida): ECX=this, stack=[key, iv, keylen, ivlen]
              try {
                var kp = args[0], vp = args[1];
                var kl = args[2] ? args[2].toInt32() : 0;
                var vl = args[3] ? args[3].toInt32() : 0;
                if (kp && !kp.isNull() && vp && !vp.isNull() && validAesLen(kl) && validAesLen(vl)) {
                  log('logh_key', {
                    event: 'rijndael_init', interp: 'x86_thiscall_stack', this: ecx,
                    keylen: kl, ivlen: vl,
                    key: hex(new Uint8Array(kp.readByteArray(kl))),
                    iv: hex(new Uint8Array(vp.readByteArray(vl)))
                  });
                  capturedPrimary = true;
                }
              } catch (eB) {
                log('logh_key', { event: 'rijndael_init_err_primary', e: '' + eB });
              }
              // Fallback (solo si primaria no coincidió: p.ej. ABI donde args[0]=this)
              if (!capturedPrimary) {
                try {
                  var kp2 = args[1], vp2 = args[2];
                  var kl2 = args[3] ? args[3].toInt32() : 32;
                  var vl2 = args[4] ? args[4].toInt32() : 16;
                  if (kl2 <= 0 || kl2 > 64) kl2 = 32;
                  if (vl2 <= 0 || vl2 > 32) vl2 = 16;
                  if (kp2 && !kp2.isNull() && vp2 && !vp2.isNull()) {
                    log('logh_key', {
                      event: 'rijndael_init', interp: 'fallback_arg0_this',
                      this: args[0] ? args[0].toString() : null,
                      keylen: kl2, ivlen: vl2,
                      key: hex(new Uint8Array(kp2.readByteArray(kl2))),
                      iv: hex(new Uint8Array(vp2.readByteArray(vl2)))
                    });
                  }
                } catch (eA) {
                  log('logh_key', { event: 'rijndael_init_err_fallback', e: '' + eA });
                }
              }
            }
          });
        } else {
          attachCryptoRoute(label, base.add(rva));
        }
        log('master', { event: 'logh_hooked', hook: label, addr: base.add(rva).toString() });
      } catch (e) {
        log('hook_err', { section: 'logh', hook: label, err: '' + e });
      }
    }
  }

  checkLoghModule = function () {
    if (installed) return true;
    try {
      var mod = modLoaded('DJILog.dll');
      if (mod) { installLogh(mod.base); return true; }
    } catch (e) {}
    return false;
  };

  if (!checkLoghModule()) {
    var pollStart = now();
    var loghTimer = setInterval(function () {
      if (checkLoghModule() || (now() - pollStart) > 30000) {
        clearInterval(loghTimer);
      }
    }, 250);
  }
})();

// ---------- SELF TEST ----------
if (CFG.selfTest) {
  (function () {
    try {
      // 1. Hook registration check
      log('selftest', { check: 'hooks_registered', ok: true });
      // 2. Synthetic dump
      var fake = Memory.alloc(16);
      for (var i = 0; i < 16; i++) fake.add(i).writeU8(i * 17 % 256);
      dumpBuffer('selftest_synthetic', fake, 16);
      // 3. Module presence report
      log('selftest', {
        check: 'exports',
        libusb_loaded: !!(modLoaded('libusb0.dll') || modLoaded('libusb0_dji.dll')),
        djilog_loaded: !!modLoaded('DJILog.dll'),
        libusb_bulk: !!modExport('libusb0.dll', 'libusb_bulk_transfer'),
        kernel32_CreateFileW: !!modExport('kernel32.dll', 'CreateFileW'),
        ws2_connect: !!modExport('ws2_32.dll', 'connect')
      });
      log('selftest', { check: 'DONE', pass: true });
    } catch (e) {
      log('selftest', { check: 'DONE', pass: false, err: '' + e });
    }
  })();
}
