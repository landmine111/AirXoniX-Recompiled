@echo off
rem Serve the prebuilt WebAssembly version locally and open it in the browser.
cd /d "%~dp0dist"
if not exist "index.html" (
  echo dist\index.html missing - run build_wasm.bat first.
  exit /b 1
)
start "" "http://localhost:8080/"
python -m http.server 8080
