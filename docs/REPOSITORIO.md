# Repositorio y publicación

Configurado el **25 de noviembre de 2026**, por solicitud de Felipe.

- GitHub privado: https://github.com/user/visualRea
- Carpeta de trabajo: `<REPO_ROOT>`
- Rama inicial: `main`

## Qué se guarda

Documentación técnica en `docs/`, scripts en `capture-kit/`, `REA-QWEN/scripts/`
y `env/*.py`, desarrollos futuros y configuraciones reutilizables. Los manifiestos,
hashes y resúmenes pequeños permiten relacionar el repositorio con la evidencia
original en disco. El repositorio no constituye un respaldo de esa evidencia.

## Qué permanece local

Capturas de red/USB/Frida/ProcMon, imágenes eMMC, firmware, paquetes de the third-party framework,
ejecutables, bibliotecas compiladas, archivos comprimidos, dependencias, caches,
grabaciones, sesiones y credenciales. `.gitignore` excluye esas rutas y formatos.
Los respaldos y capturas existentes se conservan sin cambios.

Git no admite exclusiones por tamaño en `.gitignore`. Los hooks `pre-commit` y
`pre-push` añaden un límite de **5 MiB (5.242.880 bytes) por archivo**. El primero
revisa el contenido del índice y rechaza rutas ignoradas añadidas por la fuerza;
el segundo revisa los objetos de todo el historial local alcanzable para impedir
que un archivo pesado añadido y borrado en commits anteriores termine en GitHub.
El límite también se comprueba antes de preparar archivos con el publicador.
La validación no sustituye una revisión del contenido para detectar secretos.

## Publicar nuevos scripts, desarrollos o documentación

Requisitos: Git, Python 3 y acceso de escritura al repositorio en GitHub.
Desde PowerShell:

```powershell
Set-Location '<REPO_ROOT>'
git status --short
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\Publish-Changes.ps1 -Message 'Documenta resultados y agrega scripts de análisis'
```

El script valida, incluye archivos nuevos/modificados y eliminaciones no
ignoradas, crea el commit si hay cambios y hace push a la rama con upstream
configurado. Revisar antes el estado: incluye todos los cambios pendientes.
Si la red falla, el commit queda local y se puede repetir el comando.

Los agentes deben publicar los cambios de cada tarea siguiendo `AGENTS.md`.
Git no sube cada archivo inmediatamente al guardarlo: los cambios se publican
al ejecutar el comando anterior o al hacer commit y push al cerrar la tarea.
No se instala una tarea programada ni un vigilante en segundo plano.

## Un clon nuevo

```powershell
git clone https://github.com/user/visualRea.git
Set-Location visualRea
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\Configure-Git.ps1
```

Los hooks son locales a cada clon y requieren esa configuración. GitHub no
impone este límite personalizado a clientes que omitan los hooks.
Para recuperar la evidencia pesada se necesita una copia local separada.

## Si la validación bloquea un archivo

Guardar el resultado pesado en `captures/`, `REA-QWEN/work/` o en otra carpeta
ignorada, conservando en `docs/` un resumen con su ruta, tamaño y hash.
Si se preparó por error, ejecutar `git restore --staged -- ruta/al/archivo`;
eso lo retira del índice sin borrar la copia local. Si ya quedó en un commit,
corregir ese commit antes de publicarlo; borrarlo en un commit posterior no lo
elimina del historial. No omitir las validaciones.

## Compuerta de pre-publicación (ejecutar ANTES de hacer el repo público)

> Regla de Felipe (2026-12-09). **En desarrollo NO importa**: las referencias a la
> herramienta de terceros son normales mientras investigamos. Esta compuerta corre
> **solo al publicar**.

1. **La palabra "the third-party framework" NO debe aparecer en nada publicable.** (La palabra "OpenDJI"
   sí puede quedarse.)
   - **Archivos que solo la mencionan** (tracker, `ROADMAP`, `HANDOFF`, `INDEX`, nuestras
     RE que la citan como fuente): reescribir "the third-party framework" → **"el framework de terceros"**.
   - **Archivos cuyo tema ENTERO es esa herramienta** (dumps/manifiestos, RE de la
     herramienta, tooling `install-the third-party framework*.ps1`/`uninstall-the third-party framework.ps1`, `capture-kit/*the third-party framework*`,
     `gem/front*/the third-party framework*`, `docs/the third-party framework-explainer.html`): **desrastrear** a evidencia local
     ignorada (siguen en disco, no se publican). No se "vacían", se sacan de lo publicable.
   - **Nombres de archivo** con `THIRD-PARTY`/`the third-party framework`: renombrar.
2. **La herramienta de terceros NO figura como inspiración ni crédito** en ningún lado.
   Fue objeto de ingeniería inversa / referencia de estudio, nada más. El ethos de
   "modding abierto" se enmarca de forma propia (a lo sumo guiño cultural tipo WTFOS),
   nunca atribuido a esa herramienta.
3. **Historial de git:** limpiar el árbol actual NO borra la palabra de los commits viejos.
   Purgar con `git filter-repo` (junto con el scrub de secretos pendiente; ver
   `secrets/HISTORY_SCRUB.md`).
4. Verificación de cierre: `git grep -i the third-party framework` sobre el árbol rastreado debe dar **0**.
