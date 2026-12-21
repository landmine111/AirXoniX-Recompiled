# AirXoniX — WebAssembly build

Browser port of the C reconstruction, living in its own `web/` folder so the Windows build in the repo root stays untouched.

It's the same game logic/rendering/audio code compiled with Emscripten, plus small browser replacements for the Win32/DSound layer:

- `src/shim/window.c` — HTML canvas presentation (RGB565 -> RGBA via a 64K lookup table, `putImageData`), keyboard mapping to Windows VK codes, auto/native resolution handling, F10 resolution cycling, F11 / Alt+Enter fullscreen, and frame yielding through Asyncify.
- `src/sound.c` — the original software mixer is unchanged (ring buffer, gain table, music/SFX/loops); a browser backend pulls mixed 22050 Hz stereo PCM through a ScriptProcessorNode and converts it to WebAudio floats. The AudioContext starts on the first click/keypress, as browsers require.
- `src/boot.c` — asset paths point at the preloaded `/assets` folder; the CPUID/registry probing is replaced with a small fixed info block.
- `include/windows.h`, `include/mmsystem.h` — tiny compatibility headers for the Win32 types/macros the sources use.
- `web/index.html` — the page shell: canvas fills the browser window (the engine's aspect-fit layout centres the original 4:3 game view and anchors the HUD to the window corners, same as the Windows build), smooth GPU/browser scaling, loading screen and a small controls hint.

## Run it

The prebuilt output is in `dist/` (`index.html`, `airxonix.js`, `airxonix.wasm`, `airxonix.data`). It has to be served over HTTP (not opened as `file://`) because of the wasm/data fetches.

```bat
serve.bat
```

or manually:

```
python -m http.server -d dist 8080
```

Then open <http://localhost:8080>. To put it on a website, upload everything in `dist/` as-is to any static host.

## Controls

- Arrow keys: move in menus and steer/carve in gameplay
- Enter / Space: confirm; Esc / Backspace: back
- `P` or `Pause`: pause; `Q`: save screen; `R`: load screen; Backspace: quick save/resume; Esc: quit confirmation
- F10: cycle render mode — **Auto** (native/adaptive, the default) → 640x480 → 800x600 → 1024x768 → 1280x960 → 1600x1200 → Auto. The fixed modes are shown letterboxed as 4:3 inside the window.
- F11 or Alt+Enter: toggle browser fullscreen
- The game needs a keyboard; there are no touch controls.

Click the page or press a key once to unlock audio.

## Resolution

By default the game is in **Auto** mode:

- The canvas fills the browser window and the framebuffer targets the native size of the viewport: `window.innerWidth/innerHeight * devicePixelRatio` (capped at 2.5M pixels for very large/4K screens).
- It starts at full native pixels. If frames run below ~27 fps it steps the internal 3D resolution down (by 0.86x, down to 0.4x) until it holds roughly 30 fps; when there is headroom (> 42 fps) it steps back up toward native. The canvas is scaled by the browser with smooth filtering, not nearest-neighbour, so it doesn't go chunky.
- On a small window (e.g. 640x480 or 800x600 CSS pixels at DPR 1) Auto stays at 1:1 native pixels — no scaling at all.
- Resizing the window or entering fullscreen recomputes the target size automatically. F10 switches out of Auto into the fixed modes if you want to force a specific resolution.

## Rebuild

You need the Emscripten SDK (`emcc` on `PATH`, or `EMSDK` pointing at the emsdk folder).

```bat
build_wasm.bat
```

or with bash / WSL:

```
./build_wasm.sh
```

Both compile the sources with `-sASYNCIFY=1` and preload `assets/` into the virtual filesystem at `/assets`; output goes to `dist/`. The `dist/` files are self-contained and can be copied/deployed directly.

## Notes / limits

- Tested headlessly in Edge (Chromium): menu, select, prelude, gameplay, movement, pause, quit confirm, audio output, auto resolution scaling, window resize, F10 resolution cycling and fullscreen all work. In headless Edge at a 1440x1080 window Auto starts at 1440x1080 and settles around 916x687 at ~28 fps; resizing to 800x600 it climbs back to native 800x600. Real browsers with GPU canvas compositing may hold higher resolutions.
- `ScriptProcessorNode` is deprecated in browsers (the console shows a warning) but still widely supported; it keeps the original single-threaded software mixer without needing SharedArrayBuffer/COOP/COEP headers.
- Settings/score files (`setup.bin`, `hscore.bin`, `gameinf.bin`) are written into the in-memory filesystem, so they reset when the page reloads.
- Chromium may log an AudioContext autoplay warning before the first user gesture; audio starts once you click or press a key.
- `assets/` here is a copy of the runtime data files (`bin/` + `music/`) so the web folder builds independently of the repo root; the Windows sources in the repo root were not modified.
- Screenshots from the headless test run are in `screenshots/`.
