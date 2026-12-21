# AirXoniX-Recompiled

C reconstruction of AirXoniX with an emphasis on 1:1 game logic, data formats and audio behaviour, plus a native Win32 software renderer and DirectSound backend so it builds cleanly with GCC/MinGW instead of the original D3DX7 toolchain.

> **Source-only repository.** Original game files, extracted assets, reference builds, the analysis dumps and the generated sprite-pack blob (`src/assets_bmppack.c`) are intentionally not included. You need your own copy of the game to build a runnable binary.

## Features

- Full game flow: animated main menu wheel, options and controls binding, high scores, information pages, pack/level select, save/load, prelude and intro, gameplay, death sequence, level clear/win and game over.
- Software 3D renderer (perspective-correct RGB565 rasterizer with wrapping tiled textures, mip-mapped bilinear/trilinear filtering, depth buffer, colorkey and additive blending) replacing the original D3D7 renderer.
- Native-resolution 16bpp framebuffer; free window resize, F10 render-size cycle and F11 / Alt+Enter borderless fullscreen. Non-4:3 windows keep the original 4:3 composition centred and aspect-fit instead of stretching or cropping it.
- Port of the original audio engine: 51 SFX, software ring mixer, music stepper/fades and runtime-loaded DirectSound playback.
- Headless boot-smoke mode (`AIRX_BOOT_SMOKE=1`) for unattended validation.

## Layout

```
include/                  headers (types + shim declarations)
src/                      C reconstruction sources
src/shim/                 Win32/D3DX7/DirectSound/CRT replacement shims
tools/maspack_view.c      pack inspector utility
build.bat                 local MinGW build script
.github/workflows/build.yml   GitHub Actions compile workflow
```

## GitHub Actions

`.github/workflows/build.yml` builds the project on every push and pull request (and can be run manually from the Actions tab) using MinGW-w64 GCC on Ubuntu.

Because `src/assets_bmppack.c` is generated from the original game's art and is not tracked here, the workflow creates an empty placeholder sprite pack before compiling. That validates that all C sources compile and links `build/airx_boot.exe` and `build/maspack_view.exe`, which are uploaded as workflow artifacts. **CI artifacts are compile-check only and are not playable** - they contain no game assets.

## Building locally (runnable)

Requirements: 64-bit MinGW-w64 GCC on Windows (for example the bundled w64devkit, or any GCC on `PATH`).

1. Generate `src/assets_bmppack.c` from your own copy of the game's `BMPPACK` resource. It must define the three symbols declared in `include/assets_bmppack.h`:

   ```c
   const AirxPackRec g_packRecs[];  /* {name dword, w, h, payload offset} */
   const u8          g_packBlob[];  /* concatenated raw RGB565 sprite payloads */
   const int         g_packCount;
   ```

2. Run `build.bat`. It uses the `CC` environment variable if set, otherwise a toolchain at `..\tools\w64devkit\bin\cc.exe`, otherwise `gcc` from `PATH`. Outputs go to `build\maspack_view.exe` and `build\airx_boot.exe`.

3. At runtime the executable takes the asset directories as arguments:

   ```
   build\airx_boot.exe [binDir] [musicDir]
   ```

   Defaults are `..\..\analysis\assets\bin` and `..\..\original\music` (the layout used during development). The game needs the original data packs (`BIN_*.bin`, including `BIN_SOUNDINF.bin`, `BIN_WAVEPACK.bin`, `BIN_DIFFICULTY.bin` etc.) and the `music\*.mus` tracks.

`build.bat` skips the boot smoke test automatically when the asset directories are not present.

## Controls

- **Menus:** arrow keys to navigate, Enter / Space to confirm, Esc / Backspace to go back.
- **Gameplay:** arrow keys steer and carve; `P` or `Pause` pauses; `Q` opens the save screen; `R` opens the load screen; Backspace quick-saves/resumes; Esc opens the quit-confirmation menu.
- **Display:** F10 cycles the render resolution (640x480, 800x600, 1024x768, 1280x960, 1600x1200); F11 or Alt+Enter toggles borderless fullscreen.

## Environment variables

| Variable | Purpose |
|---|---|
| `AIRX_BOOT_SMOKE` | Headless build check: hides the window, suppresses settings writes, skips DirectSound init and bounds the menu loop. |
| `AIRX_2D` | Optional 2D fallback rendering path instead of the 3D scene (debugging aid). |
