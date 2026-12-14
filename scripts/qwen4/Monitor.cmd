@echo off
rem Abre el monitor del modelo local: arranca monitor-hw.py (si no esta ya) y abre el navegador.
rem Para verlo tambien desde la Mac: Monitor.cmd --lan  y abrir http://<nombre-del-PC>.local:8099/
curl -s -m 2 http://127.0.0.1:8099/hw >nul 2>&1
if errorlevel 1 start "monitor-hw" /min python "%~dp0monitor-hw.py" %*
timeout /t 2 /nobreak >nul
start "" http://127.0.0.1:8099/
