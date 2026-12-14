@echo off
setlocal DisableDelayedExpansion

if defined GHIDRA_HOME (
    set "GHIDRA_ANALYZER=%GHIDRA_HOME%\support\analyzeHeadless.bat"
) else (
    for %%I in (analyzeHeadless.bat) do set "GHIDRA_ANALYZER=%%~$PATH:I"
)
if not exist "%GHIDRA_ANALYZER%" (
    >&2 echo Ghidra headless not found. Set GHIDRA_HOME to the Ghidra installation directory or add its support directory to PATH.
    exit /b 1
)

rem Keep Ghidra and Java state writable in sandboxed workspaces.
for %%I in ("%~dp0..\REA-QWEN\work\ghidra-runtime") do set "GHIDRA_RUNTIME=%%~fI"
set "APPDATA=%GHIDRA_RUNTIME%\roaming"
set "LOCALAPPDATA=%GHIDRA_RUNTIME%\local"
set "TEMP=%GHIDRA_RUNTIME%\temp"
set "TMP=%TEMP%"
for %%I in ("%APPDATA%" "%LOCALAPPDATA%" "%TEMP%") do (
    if not exist "%%~I\." mkdir "%%~I"
    if not exist "%%~I\." exit /b 1
)

call "%GHIDRA_ANALYZER%" %*
exit /b %ERRORLEVEL%
