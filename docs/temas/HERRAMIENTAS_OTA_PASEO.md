# Herramientas de extracción OTA en Paseo

## Instalación

Ejecutar desde la raíz de este repositorio con la cuenta de Windows que inicia Paseo.
Se requiere Python 3.11 o posterior con pip, Git, Ubuntu en WSL 2 x64 con `e2fsprogs` y
`%USERPROFILE%\.local\bin` en el `PATH` de Paseo.

```powershell
powershell.exe -NoProfile -ExecutionPolicy Bypass -File .\scripts\Install-OtaTools.ps1
```

El instalador verifica las descargas contra los identificadores de blob de las revisiones indicadas.
Deja los archivos de trabajo en `REA-QWEN/work/paseo-ota-staging/`, los conversores en
`~/.local/lib/visualrea-ota/` de Ubuntu y los lanzadores en `%USERPROFILE%\.local\bin` de Windows.
Instala la biblioteca Python `ext4==1.4.1` para la cuenta de Windows.

| Herramienta | Origen |
| --- | --- |
| `debugfs`, `mke2fs` | Ubuntu `e2fsprogs` 1.47.2, ya presente. |
| `e2fsdroid`, `img2simg`, `simg2img` | [Binarios oficiales de AOSP](https://android.googlesource.com/kernel/prebuilts/build-tools/+/010d8a83d84ced4beef7779453766350db8c08cd/linux-x86/bin/). |
| `sdat2img` 1.2 | [xpirt/sdat2img](https://github.com/xpirt/sdat2img/tree/0eec6c264645ad610169b3c807175c437e1f3aa4). |
| `img2sdat` 3.0 | [UN1CA/external_img2sdat para Python 3](https://github.com/UN1CA/external_img2sdat/tree/fc05bbf92bc0218d86145e85145a3fbdcbad0ce6). |
| Biblioteca `ext4` 1.4.1 y Brotli 1.2.1 | [ext4 en PyPI](https://pypi.org/project/ext4/1.4.1/) y [Brotli en PyPI](https://pypi.org/project/Brotli/). Brotli ya estaba instalado. |

## Uso y alcance verificado

En PowerShell o CMD de Paseo, los nombres se resuelven como comandos. Los lanzadores convierten
rutas absolutas de Windows pasadas como argumentos independientes. Para rutas relativas, usar
`/` o prefijarlas con `.\` o `..\`. Para comandos internos de `debugfs -R`, usar la sintaxis
de Linux dentro de la cadena, incluida la ruta `/mnt/d/...` si el destino está en la unidad D:.

```powershell
Get-Command sdat2img,img2sdat,debugfs,mke2fs,e2fsdroid,img2simg,simg2img
python -c "import brotli; from ext4 import Volume"
sdat2img .\system.transfer.list .\system.new.dat .\system.img
debugfs -R 'ls /' .\system.img
```

Para un `*.new.dat.br`, descomprimir primero con Brotli. `sdat2img` se verificó
con una transferencia completa. Una OTA incremental necesita aplicar sus parches
sobre la imagen base correspondiente.

- **✅ Confirmado (2026-11-26)**. Desde una terminal nueva de Paseo se creó una imagen
  ext4 sintética de 8 MiB con `mke2fs`, se pobló con `e2fsdroid` y se leyó el archivo
  de prueba con `debugfs` y Python. Las conversiones de ida y vuelta con
  `img2simg`/`simg2img` e `img2sdat`/`sdat2img` conservaron el SHA-256
  `b5bdd55ea750640e477dbe9a7b195f1be4f417b627a79ed171aede50f0c2bcb6`.
  Registro local en `REA-QWEN/work/paseo-ota-validation.txt`.
- **🟡 Pendiente**. Ejecutar la extracción de las OTA del proyecto. La prueba cubre una
  OTA completa sintética y rutas de Windows con espacios.
