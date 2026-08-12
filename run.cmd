@echo off
setlocal
rem Start the engine HTTP server (serves web/ + /api on http://127.0.0.1:8080).
rem Usage: run.cmd [port]

if not exist build\engine.exe (
  echo engine.exe missing - building first...
  call build.cmd
  if errorlevel 1 exit /b 1
)

set PORT=8080
if not "%~1"=="" set PORT=%~1

echo Starting engine on http://127.0.0.1:%PORT%
echo Press Ctrl+C in this window to stop.
echo.
build\engine.exe --port %PORT% --root .
endlocal