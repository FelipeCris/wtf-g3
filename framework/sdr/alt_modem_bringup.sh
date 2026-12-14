#!/system/bin/sh
# alt_modem_bringup.sh - bringup del modem Sparrow2 con las 4 imagenes alternativas
# (dsp/l1c/cp/ap, build DJI 2024-12-11), replicando el flujo del framework de terceros
# SIN nuestro hook del M7. Carga SOLO en RAM del modem (volatil; se restaura reiniciando).
#
# Lo ejecuta Invoke-AltModemBringup.ps1 (desde el PC). Nunca escribe en /cali ni /blackbox.
# Nunca OTP ni reflash persistente. El lector va a prioridad NORMAL con sleep (un bucle RT
# congelo las gafas).
#
# Parametros por variable de entorno (los fija el .ps1):
#   IMGDIR  carpeta en el dispositivo con dsp.img l1c.img cp.img ap.img  (def /data/local/tmp/altimg)
#   FREQ    MHz de sintonia para la fase controller                      (def 5880)
#   SCALE   valor INITIAL_SCALE para la fase controller                  (def 36)
#   ADUR    duracion (s) de la lectura iface7/EP0x88                     (def 4)
#   GPIO0   1 = pulsar gpio0 (reset del modem) antes de brload / en restore
#
# Subcomando = $1 : preflight | load | read | controller | restore | status | cleanup

set -u

IMGDIR="${IMGDIR:-/data/local/tmp/altimg}"
FREQ="${FREQ:-5880}"
SCALE="${SCALE:-36}"
SECONDS_DUR="${ADUR:-4}"
GPIO0="${GPIO0:-0}"

FWV=/vendor/modem_firmware/sparrow2
PROF="$FWV/za530_pro"
NV=/cali/sdr/nvram
HOST=/blackbox/system/thirdparty/libexec/thirdparty-analog-host
AGENT=dji.sdrs_agent_service

die() { echo "ERR $1"; exit "${2:-1}"; }

agent_wait_stopped() {
  i=0
  while [ "$i" -lt 20 ]; do
    s=$(getprop init.svc.$AGENT 2>/dev/null)
    if [ "$s" = stopped ] || [ -z "$s" ]; then return 0; fi
    sleep 1
    i=$((i + 1))
  done
  return 1
}

gpio0_pulse() {
  if [ "$GPIO0" = 1 ]; then
    if [ -w /sys/class/gpio/gpio0/value ]; then
      echo 0 > /sys/class/gpio/gpio0/value 2>/dev/null
      sleep 1
      echo 1 > /sys/class/gpio/gpio0/value 2>/dev/null
      sleep 1
      echo "gpio0 pulsed"
    else
      echo "gpio0 no escribible (se omite)"
    fi
  fi
}

usb_1020() {
  for d in /sys/bus/usb/devices/*; do
    [ -f "$d/idVendor" ] || continue
    if [ "$(cat "$d/idVendor"):$(cat "$d/idProduct")" = 2ca3:1020 ]; then
      echo "$(basename "$d") speed=$(cat "$d/speed" 2>/dev/null)M"
      return 0
    fi
  done
  return 1
}

cmd_preflight() {
  echo "=== preflight (solo lectura) ==="
  echo "device=$(getprop ro.product.device) build=$(getprop ro.build.version.incremental)"
  echo "selinux=$(getenforce 2>/dev/null) id=$(id)"
  echo "pigeon_current_type=$(cat $NV/pigeon_current_type 2>/dev/null)"
  echo "$AGENT=$(getprop $AGENT) init.svc=$(getprop init.svc.$AGENT)"
  echo "-- herramientas stock --"
  for t in brload fastboot dji_mb_ctrl setprop getprop sha256sum; do
    if [ -x "/system/bin/$t" ]; then echo "ok  /system/bin/$t"; else echo "FALTA /system/bin/$t"; fi
  done
  echo "-- firmware stock requerido --"
  for f in "$FWV/bootarea.img" "$PROF/scp.img" "$PROF/pwr.bin" "$PROF/ipc.bin" \
           "$NV/share_info.bin" "$NV/amt.bin" "$NV/rf_nvram.bin" "$NV/cp_nvram.bin"; do
    if [ -f "$f" ]; then echo "ok  $f ($(stat -c %s "$f" 2>/dev/null) B)"; else echo "FALTA $f"; fi
  done
  echo "-- imagenes alternativas en $IMGDIR --"
  for f in dsp.img l1c.img cp.img ap.img; do
    if [ -f "$IMGDIR/$f" ]; then echo "ok  $IMGDIR/$f ($(stat -c %s "$IMGDIR/$f" 2>/dev/null) B)"; else echo "FALTA $IMGDIR/$f (corre -Phase run)"; fi
  done
  echo "-- plugin de terceros (para read/controller) --"
  if [ -x "$HOST" ]; then echo "ok  $HOST"; else echo "ausente $HOST (read/controller no disponibles)"; fi
  echo "PREFLIGHT DONE"
}

cmd_load() {
  # VOLATIL. Carga brload + 12 fastboot, con dsp/l1c/cp/ap alternativas.
  [ -f "$IMGDIR/dsp.img" ] && [ -f "$IMGDIR/l1c.img" ] && [ -f "$IMGDIR/cp.img" ] && [ -f "$IMGDIR/ap.img" ] || die "faltan imagenes alternativas en $IMGDIR" 2
  [ -f "$FWV/bootarea.img" ] || die "falta $FWV/bootarea.img" 2
  # Instantanea de cp_nvram de la unidad (copia de SOLO LECTURA a nuestro tmp; no se escribe /cali).
  cp "$NV/cp_nvram.bin" "$IMGDIR/cpnvram.bin" || die "no pude copiar cp_nvram.bin" 2
  echo "=== load (VOLATIL) ==="
  echo "parando agente stock ($AGENT 0)"
  setprop $AGENT 0
  if agent_wait_stopped; then echo "agente detenido (init.svc=$(getprop init.svc.$AGENT))"; else echo "AVISO: el agente no reporto 'stopped'"; fi
  gpio0_pulse
  echo "brload $FWV/bootarea.img"
  /system/bin/brload "$FWV/bootarea.img"; rc=$?
  echo "brload rc=$rc"
  [ "$rc" -eq 0 ] || die "brload (BootROM no acepto bootarea.img) -> APAGA Y ENCIENDE" 3
  fb() {
    /system/bin/fastboot flash "$1" "$2" -B 1 -T 10000; r=$?
    echo "fastboot flash $1 <- $2 rc=$r"
    [ "$r" -eq 0 ] || die "fastboot $1 fallo -> APAGA Y ENCIENDE" 4
  }
  # Orden stock (s2_fastboot.json), con las sustituciones del tercero:
  fb modem-pub_key "$FWV/bootarea.img"
  fb scp           "$PROF/scp.img"
  fb info          "$NV/share_info.bin"
  fb amt           "$NV/amt.bin"
  fb pwr           "$PROF/pwr.bin"
  fb cpnvram       "$IMGDIR/cpnvram.bin"
  fb rfnvram       "$NV/rf_nvram.bin"
  fb ipc           "$PROF/ipc.bin"
  fb dsp           "$IMGDIR/dsp.img"
  fb l1c           "$IMGDIR/l1c.img"
  fb cp            "$IMGDIR/cp.img"
  fb ap            "$IMGDIR/ap.img"
  echo "ALT-LOAD OK (firmware alternativo en RAM del modem; agente stock detenido)"
}

cmd_read() {
  # Lectura acotada de iface 7 / EP 0x88, prioridad NORMAL, con medicion de bytes/s por /proc/io.
  [ -x "$HOST" ] || die "sin $HOST (reutilizamos su --reader para iface7/EP0x88)" 2
  OUT="$IMGDIR/reader.out"
  rm -f "$OUT"
  echo "=== read iface7/EP0x88 ${SECONDS_DUR}s (prioridad normal) ==="
  "$HOST" --reader --interface 7 --endpoint 0x88 --duration "$SECONDS_DUR" --read-bytes 65536 > "$OUT" 2>&1 &
  rp=$!
  echo "reader pid=$rp dur=$SECONDS_DUR"
  prev=0; t=0
  while [ "$t" -lt "$SECONDS_DUR" ]; do
    sleep 1; t=$((t + 1))
    if [ ! -d "/proc/$rp" ]; then echo "reader salio en t=$t"; break; fi
    cur=$(awk '/^rchar/{print $2}' "/proc/$rp/io" 2>/dev/null)
    [ -n "$cur" ] || cur=$prev
    echo "t=$t rchar=$cur delta=$((cur - prev))"
    prev=$cur
  done
  wait "$rp" 2>/dev/null
  echo "--- reader.out (cola) ---"
  tail -20 "$OUT" 2>/dev/null
  avg=0; [ "$SECONDS_DUR" -gt 0 ] && avg=$((prev / SECONDS_DUR))
  echo "ALT-READ DONE total_rchar=$prev bytes_per_s_avg=$avg"
}

cmd_controller() {
  # GATED/experimental. El handshake completo (--controller-upload + --controller + sus comandos
  # por dji_mb_ctrl) vive en el plugin de terceros; sin su blob de controlador y su --serve esto es
  # best-effort. Solo invoca --controller-upload si CTRL_RUN=1; si no, imprime el argv reconstruido.
  SES="${SES:-/data/local/tmp/altses}"
  mkdir -p "$SES" 2>/dev/null
  echo "=== controller (reconstruido; ver ALT_MODEM_BRINGUP.md (b)) ==="
  echo "argv reconstruido del tercero:"
  echo "  $HOST --controller-upload $SES"
  echo "  $HOST --controller $SES $FREQ $SCALE memfd:<fd>   # FREQ=MHz, SCALE=INITIAL_SCALE"
  echo "retune en caliente (texto al fd de control del hijo): 'frequency $FREQ' / 'frequency-generation $FREQ <32hex>'"
  if [ "${CTRL_RUN:-0}" = 1 ]; then
    [ -x "$HOST" ] || die "sin $HOST" 2
    echo "-- intentando --controller-upload (requiere blob de controlador en $SES) --"
    "$HOST" --controller-upload "$SES"; echo "controller-upload rc=$?"
  else
    echo "(CTRL_RUN!=1: no se ejecuta nada; usa -Yes -RunController para intentarlo)"
  fi
}

cmd_restore() {
  echo "=== restore ==="
  setprop $AGENT 0
  sleep 1
  GPIO0=1 gpio0_pulse
  setprop $AGENT 1
  i=0
  while [ "$i" -lt 15 ]; do
    if d=$(usb_1020); then echo "RESTORED $d"; exit 0; fi
    sleep 1; i=$((i + 1))
  done
  echo "NO-1020 (el modem no volvio a 2ca3:1020; APAGA Y ENCIENDE las gafas)"
  exit 5
}

cmd_status() {
  echo "=== status (solo lectura) ==="
  echo "$AGENT=$(getprop $AGENT) init.svc=$(getprop init.svc.$AGENT)"
  echo "pigeon_current_type=$(cat $NV/pigeon_current_type 2>/dev/null)"
  echo -n "usb 2ca3:1020: "; if d=$(usb_1020); then echo "$d"; else echo "ausente (modem no en modo stock)"; fi
  echo "altimg:"; ls -l "$IMGDIR" 2>/dev/null
}

cmd_cleanup() {
  echo "=== cleanup (solo nuestros temporales) ==="
  rm -rf "$IMGDIR" /data/local/tmp/altses 2>/dev/null
  echo "borrado $IMGDIR y /data/local/tmp/altses"
}

case "${1:-}" in
  preflight)  cmd_preflight ;;
  load)       cmd_load ;;
  read)       cmd_read ;;
  controller) cmd_controller ;;
  restore)    cmd_restore ;;
  status)     cmd_status ;;
  cleanup)    cmd_cleanup ;;
  *) echo "uso: alt_modem_bringup.sh preflight|load|read|controller|restore|status|cleanup"; exit 64 ;;
esac
