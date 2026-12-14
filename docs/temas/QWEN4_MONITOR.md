# Monitor del modelo local (Qwen 4 / llama-server)

Página HTML local y autocontenida que muestra el estado del `llama-server` del PC. Abrir
`scripts/qwen4/monitor.html` con doble clic. No requiere instalar nada.

## Uso recomendado

Doble clic en `scripts/qwen4/Monitor.cmd`. Arranca `monitor-hw.py` (si no está ya) y abre
`http://127.0.0.1:8099/`. El sidecar sirve la página y reenvía bajo `/api/` solo lecturas GET del
`llama-server` (`/slots`, `/props`, `/v1/models`, `/metrics`, `/health`). Todo sale del mismo
origen, sin CORS ni bloqueos de «acceso a red local» del navegador.

- ❌ Abrir `monitor.html` directamente como `file://` (2026-12-07): funcionó en el Chrome de prueba
  pero **no conectó en el navegador de Felipe**, con el servidor activo. Causas probables: el bloqueo
  de `file://` → `localhost` en navegadores recientes, o que la página se abrió en la Mac, donde
  `127.0.0.1` es la propia Mac. El modo `file://` se conserva, pero ya no es el recomendado.
- ✅ Verificado servido por el sidecar: fase «En espera», 262.144 tokens de contexto, GPU/RAM y
  enlace RPC. La Mac apareció en `192.168.1.15:50053` (antes `.31`), descubierta sin configurar IP.
- **Desde la Mac:** `Monitor.cmd --lan` y abrir `http://<nombre-del-PC>.local:8099/`. Usa el nombre
  del equipo, no la IP. 🟡 No probado desde la Mac: depende de que Windows responda a mDNS
  (`.local`). Con `--lan`, el monitor queda expuesto en la LAN, pero solo en lectura.

## Uso directo (archivo)

- **Servidor:** por defecto `http://127.0.0.1:8080`. El lanzador enlaza el servidor a
  loopback, así que el monitor no depende de la IP de la LAN. Para otro servidor, abrir con
  `monitor.html?server=http://host:puerto` o editar el campo «Servidor» (se recuerda en el navegador).
- **Hardware (opcional):** `python scripts/qwen4/monitor-hw.py` (solo biblioteca estándar, ~20 MB
  de RAM) sirve `http://127.0.0.1:8099/hw` con VRAM, uso, temperatura y consumo de la GPU, la RAM y
  la memoria comprometida libre, la memoria de `llama-server` y el **enlace RPC con la Mac**.
  El enlace se descubre en las conexiones TCP establecidas del proceso, así que no hace falta
  configurar la IP de la Mac. Sin el sidecar, la tarjeta de hardware indica cómo activarlo.
- **Métricas acumuladas:** se leen de `/metrics`. `Start-Qwen4Rpc.ps1` ya añade `--metrics`, que se
  aplica en el próximo arranque.

## Qué muestra

Muestra la fase actual: en espera, leyendo el prompt (prefill), generando (pensando o escribiendo),
cargando, sin respuesta o desconectado. También indica la tarea, el tiempo transcurrido, el primer
token aproximado, el prompt, la caché reutilizada, los tokens generados frente al máximo y si el
razonamiento está activo.

Incluye el contexto ocupado, libre y total, la ventana de entrenamiento y los slots. Calcula la
velocidad instantánea y media de generación y prefill, los ms por token y el pico. Dibuja gráficas
de los últimos 5 minutos para generación, prefill, contexto y GPU/VRAM, y guarda el historial de
las últimas 20 peticiones. También muestra la ficha del modelo y el muestreo por defecto.

## Coste

En cada intervalo (1 s por defecto, 5 s con la pestaña oculta) hace una petición de ~1,5 KB a
`/slots`. Consulta `/metrics` cada 5 s y `/props` cada 60 s, y solo usa el sidecar si existe. No
usa librerías, red externa ni animaciones, y dibuja únicamente con la pestaña visible. El sidecar
mantiene un único `nvidia-smi -lms` en lugar de lanzar un proceso por muestra.

## Hechos y limitaciones

- ✅ En `b13024`, `/slots` expone `id_task`, `n_prompt_tokens`, `n_prompt_tokens_processed`,
  `n_prompt_tokens_cache`, `next_token[0].n_decoded/n_remain` y `params.generation_prompt`.
  Comprobado en una petición real de 34 tokens de prompt y 262 generados.
- ✅ Durante la generación, `n_prompt_tokens` crece con los tokens generados: 210 = 34 + 176.
  El monitor lo usa como ocupación del contexto.
- ✅ CORS: el servidor responde `Access-Control-Allow-Origin: null` a una página `file://`, así que
  la página funciona sin servidor web.
- 🟡 «Pensando» frente a «escribiendo»: `/slots` indica si el razonamiento está activo, porque
  `generation_prompt` termina en `<think>`. No expone el texto, así que no se puede saber cuándo se
  cierra `</think>`. El monitor muestra «Pensando / escribiendo» en ese caso.
- 🟡 El primer token y las medias por petición son aproximados ±1 intervalo de sondeo. Pueden no
  aparecer las peticiones más cortas que el intervalo.
- ✅ La prueba visual en Chrome con el sidecar activo mostró correctamente En espera, Leyendo,
  Sin respuesta y Desconectado. También mostró los datos de GPU/RAM/RPC (`192.168.1.31:50053`
  descubierto) y el historial.

## Incidente durante la prueba (14:46, 2026-12-07)

La petición de prueba (34 tokens) se envió a una instancia de 262.144 tokens lanzada por otra
sesión (`env/local-models/qwen4/llama-server-lowram.err.log`). El servidor terminó durante el
prefill con `ggml-rpc.cpp:859: Remote RPC server crashed or returned malformed response`. El fallo
viene del trabajador RPC de la Mac. Coincide en el tiempo con una modificación de
`env/local-models/qwen4/mac_rpc_qwen4_server.py` a las 14:46:05 por esa otra sesión. 🟡 No se
determinó si la petición influyó. El monitor solo hace lecturas GET y no envía inferencias. No se
reinició nada para no interferir con la otra sesión.

## Commits

- `tools(qwen4): monitor HTML local del modelo y sidecar de hardware` (ver `git log -- scripts/qwen4/monitor.html`).
