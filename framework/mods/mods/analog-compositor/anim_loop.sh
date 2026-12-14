#!/system/bin/sh
# Etapa 1 (sin RF): reproduce en bucle los cuadros de make_test_anim.py como si
# fueran la salida del daemon, reemplazando sdr-canvas.bin de forma atomica
# (copia a un temporal y mv). Se detiene al crear anim/stop, borra el canvas y
# deja en anim/loop.stats cuantos cuadros produjo y en cuantos segundos.
#   sh anim_loop.sh [DELAY]   DELAY en segundos entre cuadros (por defecto 0.1;
#                             0 = sin espera, a la maxima velocidad posible)
D=/data/local/tmp/wtfg3
A=$D/anim
T=$D/sdr-canvas.bin.anim.tmp
DELAY=${1:-0.1}
rm -f "$A/stop" "$A/loop.stats"
start=$(date +%s)
n=0
while [ ! -e "$A/stop" ]; do
    for f in "$A"/frame_*.bin; do
        [ -e "$A/stop" ] && break
        cp "$f" "$T" && mv "$T" "$D/sdr-canvas.bin" && n=$((n + 1))
        [ "$DELAY" != "0" ] && sleep "$DELAY"
    done
done
end=$(date +%s)
rm -f "$T" "$D/sdr-canvas.bin"
echo "frames=$n seconds=$((end - start)) delay=$DELAY" > "$A/loop.stats"
