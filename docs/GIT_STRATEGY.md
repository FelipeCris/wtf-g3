# Estrategia de Git — Ramas, Worktrees y Convenciones

> **Repositorio:** `user/visualRea` (privado)  
> **Carpeta primaria:** `<REPO_ROOT>` (rama `main`)

---

## 1. Modelos de Trabajo

| Modelo | Cuándo usarlo | Ubicación |
|---|---|---|
| **Trabajo directo en `main`** | Fase 1 (fundación), correcciones menores de docs, commits atómicos de organización. | `<REPO_ROOT>` |
| **Rama + commit + merge a `main`** | Investigaciones que generan múltiples commits (Fase 2–4). | `<REPO_ROOT>` (cambiando de rama con `git checkout`) |
| **Worktree aislado** | Trabajo paralelo que no debe interferir con la rama activa (p. ej., parchear `capture-kit` mientras se audita JS en `main`). | `D:\repo\worktrees/<nombre>` |

**Nota:** Los worktrees comparten el objeto de git pero tienen su propia copia de trabajo. Como las evidencias pesadas (`captures/`, `snapshots/`) están **fuera de git** (ignoradas), un worktree secundario no las contiene; se accede a ellas por ruta absoluta desde `<REPO_ROOT>`.

---

## 2. Convención de Ramas

| Prefijo | Uso | Ejemplo |
|---|---|---|
| `main` | Rama protegida de integración; siempre publicable. | — |
| `research/<tema>` | Ingeniería inversa, análisis de protocolos, extracción de datos. | `research/the third-party framework-frontend-js` |
| `tools/<tema>` | Scripts, parches de `capture-kit`, clientes WS, herramientas propias. | `tools/capture-kit-fix` |
| `docs/<tema>` | Actualizaciones puramente documentales o reorganizaciones. | `docs/roadmap-phase2` |
| `framework/<tema>` | Desarrollo del framework propio (Pilar 4). | `framework/inject-base` |

**Reglas:**
- Una rama = un objetivo acotado del `ROADMAP.md`.
- No mezclar investigación, código y docs en la misma rama si son independientes.
- Cerrar rama con merge `--no-ff` a `main` para mantener historial visible.

---

## 3. Worktrees (Trabajo Paralelo)

```powershell
# Crear worktree para rama existente
git worktree add ..\worktrees\capture-kit-fix tools/capture-kit-fix

# Crear worktree + nueva rama
git worktree add -b research/ota-rootfs ..\worktrees\ota-rootfs main

# Listar / eliminar
git worktree list
git worktree remove ..\worktrees\capture-kit-fix
```

**Convención de ubicación:** `D:\repo\worktrees/<nombre>` (hermano de `<REPO_ROOT>`).

**Uso recomendado:**
- `main` permanece en `<REPO_ROOT>` para trabajo diario y acceso directo a evidencias.
- Worktrees solo para ramas activas que requieren aislamiento (p. ej., experimentos destructivos sobre scripts).

---

## 4. Convenciones de Commits

Formato: `<tipo>(<alcance>): <descripción>`

| Tipo | Alcance típico | Ejemplo |
|---|---|---|
| `feat` | Nueva funcionalidad, framework, scripts nuevos | `feat(inject): script de inyección USB` |
| `fix` | Parche a `capture-kit`, bugs de parsers | `fix(capture-kit): filtrar handles libusb en master.js` |
| `docs` | Actualización de `docs/`, README, ROADMAP | `docs(frontend): catalogar device-jobs de the third-party framework.technology` |
| `research` | Hallazgo de ingeniería inversa, análisis binario | `research(ota): extraer rootfs 01.00.1400` |
| `chore` | Configuración de git, hooks, limpieza | `chore(git): añadir worktree para tools` |
| `test` | Nuevos tests o validaciones | `test(ws): prueba de get_file_list en vivo` |

**Reglas:**
- **Atómico:** Un commit = una unidad lógica (un fix, un doc, un script).
- **Sin archivos pesados:** Nunca `git add -f` sobre `captures/`, `snapshots/`, `My Backup/`.
- **Sin secretos:** No cookies, tokens, sesiones o claves privadas.
- **Mensajes en inglés o español consistente** (elección actual: español para descriptivos técnicos, inglés para convenciones).

---

## 5. Flujo de Publicación

1. Trabajar en la rama correspondiente (en `<REPO_ROOT>` o en un worktree).
2. `git status` → verificar que solo hay archivos propios.
3. `git add <archivos>` (nunca `-A` si hay ruido).
4. `git commit -m "<tipo>(<alcance>): <descripción>"`.
5. Para publicar en `main`: merge `--no-ff` + `scripts/Publish-Changes.ps1`.
6. Para ramas de investigación: push de la rama remota (`git push origin <rama>`) solo si se necesita respaldo compartido.

---

## 6. Estructura de Directorios en el Repo

```
<REPO_ROOT>
├── docs/              # Documentación única de verdad (trackeada)
├── docs/temas/        # Documentación temática profunda
├── REA-QWEN/scripts/  # Scripts de análisis (trackeados)
├── capture-kit/       # Kit de captura (trackeado, con bugs activos)
├── env/               # Herramientas ligeras (trackeado)
├── framework/         # [Futuro] Framework propio (Pilar 4)
├── captures/          # Evidencia pesada (IGNORADA)
├── snapshots/         # Evidencia pesada (IGNORADA)
├── My Backup/         # Evidencia pesada (IGNORADA)
└── REA-QWEN/work/     # Extracciones pesadas (IGNORADA, salvo manifest.json)
```
