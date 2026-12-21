# AirXoniX-Recompiled

C reconstruction of the old AirXonix (mostly the v1.36 layout). The goal is to keep the game logic, data formats and audio behaviour the same as the original, but run it natively on modern Windows without D3DX7.

This repo is source only. No original game files, extracted assets, reference builds or analysis dumps are tracked here, and neither is `src/assets_bmppack.c` since that one is basically a dump of the game's sprite pack. You'll need your own copy of the game to build something runnable.

## What's in it

Most of the original game is already ported: the menu wheel, options and control binding, high scores, info screens, pack/level select, save/load, prelude and intro, gameplay, death, level clear/win and game over.

Rendering is a software 3D renderer written for the port (RGB565, z-buffer, wrapping textures with bilinear/trilinear mip filtering, colorkey and additive blending) that replaces the old D3D7 renderer. It draws straight to a 16bpp framebuffer at the client resolution. Window resize is free, F10 cycles 640x480 up to 1600x1200, and F11 / Alt+Enter toggles borderless fullscreen. If the window isn't 4:3, the original 4:3 view is kept centred and fitted instead of being stretched or cropped.

Audio is a port of the original engine as well: 51 SFX, the software ring mixer, music stepper/fades, and DirectSound loaded at runtime.

There's also `AIRX_BOOT_SMOKE=1`, which runs the startup path headless without showing a window, writing settings files or opening DirectSound. Used by the old local build script and for unattended checks.

## Layout

```
include/        headers
src/            game sources
src/shim/       small Win32/D3DX7/DirectSound/CRT replacement shims
tools/          maspack_view.c (packs inspector)
build.bat       local MinGW build script
.github/workflows/build.yml   GitHub Actions build
```

## GitHub Actions

The workflow in `.github/workflows/build.yml` runs on pushes, pull requests and manual dispatch. It installs MinGW-w64 on Ubuntu and compiles both `airx_boot.exe` and `maspack_view.exe` with `x86_64-w64-mingw32-gcc`.

Since `src/assets_bmppack.c` isn't in the repo, CI writes a tiny empty placeholder before building. That's enough to check that everything compiles and links, and both exes get uploaded as artifacts. Don't expect the CI artifact to be playable though, it has no game data in it.

## Building locally

You need 64-bit MinGW-w64 GCC on Windows (the bundled w64devkit works, or any GCC on PATH).

1. Make your own `src/assets_bmppack.c` from your copy of the game's BMPPACK resource. It just needs to define the things declared in `include/assets_bmppack.h`:

   ```c
   const AirxPackRec g_packRecs[];  /* {name dword, w, h, offset into blob} */
   const u8          g_packBlob[];  /* raw RGB565 sprite payloads */
   const int         g_packCount;
   ```

2. Run `build.bat`. It checks the `CC` environment variable first, then `..\tools\w64devkit\bin\cc.exe`, then falls back to `gcc` from PATH. The exes end up in `build\`.

3. Run the game with the asset folders:

   ```
   build\airx_boot.exe [binDir] [musicDir]
   ```

   If you don't pass them it defaults to `..\..\analysis\assets\bin` and `..\..\original\music`, which is how it was laid out when I was working on it. It needs the usual `BIN_*.bin` data packs and the `music\*.mus` files.

If the asset folders aren't there, `build.bat` just skips the boot smoke test and tells you so.

## Controls

- Menus: arrows to move around, Enter or Space to pick, Esc/Backspace to go back.
- Gameplay: arrows steer and carve. `P` or `Pause` pauses, `Q` opens save, `R` opens load, Backspace does a quick save/resume, Esc opens the quit confirmation.
- Display: F10 cycles the render size (640x480, 800x600, 1024x768, 1280x960, 1600x1200). F11 or Alt+Enter toggles borderless fullscreen.

## Environment variables

- `AIRX_BOOT_SMOKE` - headless boot check. Keeps the window hidden, skips settings writes, skips DirectSound init and caps the menu loop so it terminates by itself.
- `AIRX_2D` - optional 2D fallback instead of the 3D scene, mostly there for debugging.
