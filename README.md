# AirXoniX-Recompiled

C reconstruction of the old AirXonix (mostly the v1.36 layout). The goal is to keep the game logic, data formats and audio behaviour the same as the original, but run it natively on modern Windows without D3DX7.

There are now two builds in the repo: the native Windows port in the root (`src/`, `include/`, `assets/`, `build.bat`) and a WebAssembly/browser port in its own `web/` folder. They don't share build files, so working on one doesn't break the other.

## What's in it

Most of the original game is ported: the menu wheel, options and control binding, high scores, info screens, pack/level select, save/load, prelude and intro, gameplay, death, level clear/win and game over.

Rendering is a software 3D renderer written for the port (RGB565, z-buffer, wrapping textures with bilinear/trilinear mip filtering, colorkey and additive blending) that replaces the old D3D7 renderer. It draws straight to a 16bpp framebuffer at the client resolution. Window resize is free, F10 cycles 640x480 up to 1600x1200, and F11 / Alt+Enter toggles borderless fullscreen. If the window isn't 4:3, the original 4:3 view is kept centred and fitted instead of being stretched or cropped.

Audio is a port of the original engine as well: 51 SFX, the software ring mixer, music stepper/fades, and DirectSound loaded at runtime.

There's also `AIRX_BOOT_SMOKE=1`, which runs the startup path headless without showing a window, writing settings files or opening DirectSound. `build.bat` uses it for the smoke check.

## Layout

```
include/        headers
src/            game sources (assets_bmppack.c is the generated BMPPACK blob)
src/shim/       small Win32/D3DX7/DirectSound/CRT replacement shims
tools/          maspack_view.c (pack inspector)
assets/bin/     BIN_BMPPACK.bin, BIN_WAVEPACK.bin, BIN_SOUNDINF.bin
assets/music/   29.mus (SFX bank) and 00..09.mus (music tracks)
build.bat       local MinGW build script
web/            WebAssembly/browser port (own sources, assets, build script, dist/ and README)
.github/workflows/build.yml   GitHub Actions: Windows + Web builds, artifacts and tag releases
```

## Downloading a build

Releases have two zips attached: `AirXonix-win64-<tag>.zip` for Windows and `AirXonix-web-<tag>.zip` for the browser version.

- **Windows:** unzip and run `airx_boot.exe`; the `assets` folder next to it is picked up automatically.
- **Web:** unzip the `AirXonix-web` folder, serve it over HTTP (any static host, or locally with `python -m http.server 8080` inside the folder) and open the page. It has to be served over HTTP, not opened as `file://`.

Every push also runs `.github/workflows/build.yml`, which builds both targets and uploads the **AirXonix-win64** and **AirXonix-web** artifacts. The Windows job installs MinGW-w64 on Ubuntu and compiles with `x86_64-w64-mingw32-gcc`; the web job uses Emscripten. Pushing a `v*` tag also creates a GitHub release with both zips.

## Building locally (Windows)

You need 64-bit MinGW-w64 GCC on Windows (the bundled w64devkit works, or any GCC on PATH).

Just run `build.bat`. It checks the `CC` environment variable first, then `..\tools\w64devkit\bin\cc.exe`, then falls back to `gcc` from PATH. The exes end up in `build\`, and the boot smoke test runs against the repo's `assets` folder if the old dev-layout paths aren't around.

To run it:

```
build\airx_boot.exe [binDir] [musicDir]
```

The arguments are optional. By default it checks the original dev paths (`..\..\analysis\assets\bin` and `..\..\original\music`), then `assets\bin` / `assets\music` relative to the working directory, then the same folders next to or one level above the executable. If you launch `build\airx_boot.exe` from the repo root or from `build\`, it finds `assets/` either way.

## WebAssembly build

The browser port lives in `web/` with its own copy of the sources, web shims, assets and Emscripten build script. A prebuilt copy is in `web/dist/`; run `web\serve.bat` (or `python -m http.server -d web/dist 8080`) and open <http://localhost:8080>. It fills the browser window, starts at native window/DPR resolution and adapts down if needed to stay smooth (F10 cycles Auto and the fixed resolutions, F11/Alt+Enter is fullscreen). See `web/README.md` for details and build instructions.

## Controls

- Menus: arrows to move around, Enter or Space to pick, Esc/Backspace to go back.
- Gameplay: arrows steer and carve. `P` or `Pause` pauses, `Q` opens save, `R` opens load, Backspace does a quick save/resume, Esc opens the quit confirmation.
- Display: F10 cycles the render size (640x480, 800x600, 1024x768, 1280x960, 1600x1200). F11 or Alt+Enter toggles borderless fullscreen. In the web build F10 starts with an Auto/native mode first.

## Environment variables

- `AIRX_BOOT_SMOKE` - headless boot check. Keeps the window hidden, skips settings writes, skips DirectSound init and caps the menu loop so it terminates by itself.
- `AIRX_2D` - optional 2D fallback instead of the 3D scene, mostly there for debugging.
