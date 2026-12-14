# Qwen 4 abliterated entre Windows y macOS

El PC con i7-14700K, 32 GB de RAM y RTX 4070 Ti de 12 GB dirige la inferencia. La MacBook Pro M4 Pro aporta Metal mediante RPC por Ethernet. Los pesos quedan en Windows.

## Estado y evidencia

- ✅ La instancia inicial usaba `llama.cpp b12683` con Qwen 3.8 27B Uncensored v3 `Q4_K_M` y `n_ctx=131072`, según `/props` y `/v1/models` en el puerto 8080. Cinco respuestas registradas en `D:\llama-rpc\llama-server-rpc.log` produjeron entre 1,96 y 2,91 tokens/s. Es una referencia histórica, con entradas de tamaños diferentes.
- ✅ Los tres paquetes oficiales `b13024` pasaron SHA-256. El ejecutable nuevo informó el commit `2ed8d0971` y detectó `CUDA0`. El paquete arm64 contiene `llama-b13024/ggml-rpc-server`. [Publicación oficial y hashes](https://github.com/ggml-org/llama.cpp/releases/expanded_assets/b13024)
- ✅ Verificación local de sintaxis en Bash, Python y PowerShell. El ejecutable reconoció las opciones del lanzador. La ruta HTTP del instalador devolvió los mismos bytes que el script en disco y la raíz devolvió 404 en loopback. Una respuesta simulada validó el conteo, la lectura del flujo y los marcadores del comprobador a 256 y 120.000 tokens.
- ✅ Los dos pesos `UD-Q4_K_M` están completos en `env/local-models/qwen4/models/` y coincidieron con sus SHA-256 esperados. La comprobación de integridad precedió al renombrado de `.part` a `.gguf`. [Revisión del modelo](https://huggingface.co/SC117/Qwen4-35B-A3B-abliterated-UD-GGUF/tree/317dd24/UD-Q4_K_M)
- ✅ Felipe reinició ambos equipos y ejecutó el instalador. El registro `env/local-models/qwen4/run/mac-http.stderr.log` muestra tres respuestas HTTP 200 a `192.168.1.31`. La consulta de dispositivos de `llama.cpp b13024` desde Windows mostró `CUDA0` y `RPC0` con 16 GiB expuestos por Metal. La sesión restringida de Windows no puede abrir el puerto RPC de la Mac. La consulta pasó con autorización de red.
- ✅ Se cerró el instalador temporal y arrancó Qwen 4 en el puerto 8080 con 131.072 tokens y una sesión. El registro `env/local-models/qwen4/run/qwen4-131072-f16.stderr.log` confirma la carga. Hubo una conexión RPC establecida y una transferencia inicial a aproximadamente 93 MB/s por Ethernet.
- ✅ A 131.072 tokens configurados, la prueba corta evaluó 291 tokens sin truncar, recuperó ambos marcadores y generó a 22,16 tokens/s. El primer token tardó 3,06 s. El GGUF exige `enable_thinking=false` junto a `reasoning_effort=off` al desactivar el razonamiento en esa prueba. Evidencia en `env/local-models/qwen4/run/context-131072-smoke.txt`.
- ✅ Qwen 4 evaluó 120.261 tokens a 131.072 de capacidad con caché f16, sin truncar y con ambos marcadores recuperados. Primer token a los 447,56 s, prefill a 269,00 tokens/s y generación a 18,82 tokens/s para 14 tokens. `env/local-models/qwen4/run/context-131072-long.stdout.log` guarda el resultado. Durante la prueba se observaron 0,89 GiB de RAM disponible y 323 MiB de VRAM libre en Windows.
- ✅ El servidor arrancó con 262.144 tokens y caché `q8_0`. La prueba de 291 tokens recuperó ambos marcadores sin truncar, con un primer token a los 3,76 s y generación a 12,81 tokens/s. `env/local-models/qwen4/run/context-262144-smoke.txt` guarda el resultado.
- 🟡 La prueba larga de 250.491 tokens está en ejecución. El perfil de 131.072 con f16 sirve de respaldo probado.

## Artefactos locales

| Archivo | Bytes | SHA-256 esperado |
| --- | ---: | --- |
| `Qwen4-35B-A3B-abliterated-UD-Q4_K_M-00001-of-00002.gguf` | 23664328800 | `93808e18f16e4b34ed3a40d016f1eaa4464e520ccc4b247cba1d842d71137f4a` |
| `Qwen4-35B-A3B-abliterated-UD-Q4_K_M-00002-of-00002.gguf` | 11520258240 | `419b93856e79a6f2338160d98d3b6b75042c57786af92c3010405b7b808dc4b4` |

Los paquetes van en `env/local-models/qwen4/bundles/`. Los ZIP de Windows se extraen juntos en `env/local-models/qwen4/runtime/`. `scripts/qwen4/Get-Qwen4Weights.ps1` permite reanudar y verificar los pesos. `scripts/qwen4/` contiene también el instalador, el servidor temporal, el lanzador y la prueba de contexto. `env/local-models/` queda fuera de Git, incluidos los pesos parciales y los registros.

## Continuación después del reinicio

1. Confirmar las IP del enlace Ethernet. Tras el reinicio, el PC tenía `192.168.1.39` y la Mac respondió en `192.168.1.31`. Ejecutar `python scripts/qwen4/serve-mac.py --bind <PC> --peer <Mac>` y entregar a Felipe `curl -fsS http://<PC>:18765/mac | zsh`. La ruta `/mac` descarga el instalador y verifica su SHA-256 antes de ejecutarlo. Dejar el proceso abierto hasta recibir la Mac o hasta que expire el plazo.
2. Ejecutar `scripts/qwen4/Start-Qwen4Rpc.ps1 -MacAddress <Mac> -Probe` y comprobar los dispositivos CUDA y RPC Metal. La Mac ejecuta un trabajador separado en `50053`. El puerto `50052` queda disponible para la configuración previa.
3. Si Qwen 3.8 quedó activo, comprobar `/slots`, esperar que quede libre y detener solo esa instancia. Levantar Qwen 4 con `scripts/qwen4/Start-Qwen4Rpc.ps1 -MacAddress <Mac>`. El lanzador usa el puerto local 8080, una sesión, reparto por capas y lectura diferida de embeddings.
4. Probar primero con `python scripts/qwen4/check-context.py --tokens 256` y luego con `--tokens 120000`. Si pasa, probar 262.144 de capacidad con 250.000 de entrada. Si falla, probar 196.608 de capacidad con 185.000 de entrada. Registrar tiempos y memoria junto con los dispositivos que el servidor realmente utilizó.
5. Si falla la asignación de memoria, probar caché `q8_0` y después `q4_0`, conservando el contexto de 131.072. Si 128K sigue fallando, restaurar el servidor previo con `scripts/qwen4/Start-Qwen4Rpc.ps1 -MacAddress <Mac> -RestoreLegacy`. El lanzador reproduce la configuración de `D:\llama-rpc\start-rpc-128k.cmd` con la IP vigente del trabajador `50052`. Verificar `/health` y `/props` tras recuperar el servicio.

Si el reinicio dejó disponible solo el nuevo trabajador en `50053`, añadir `-UseUpdatedWorker` a `-RestoreLegacy` para cargar los pesos de Qwen 3.8 con los dos binarios nuevos.

La Mac deja una copia del lanzador en `~/.local/share/visualrea/qwen4/install-mac.sh`. Ejecutarlo con la IP actual del PC después de otros reinicios.

## Commits

- `8695f77` `docs(qwen4): registra la preparacion de inferencia por RPC`.
- `9971883` `tools(qwen4): prepara CUDA, Metal y validacion de contexto`.
- `98d4d65` `tools(qwen4): conserva el arranque Metal tras reiniciar`.
- `c2f6161` `docs(qwen4): verifica los pesos y deja lista la vuelta tras reiniciar`.
- `7f7721d` `tools(qwen4): ofrece un comando corto para instalar Metal`.
- `2f104c0` `docs(qwen4): verifica Metal remoto e inicia la carga a 128K`.
- `cfda9f0` `tools(qwen4): valida inferencia inicial con la plantilla del GGUF`.
- `22b8d07` `docs(qwen4): confirma inferencia de 120261 tokens a 128K`.
