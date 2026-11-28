![Phantasy Star Nova Recomp - Switch 2](banner.jpg)

# Phantasy Star Nova Recomp - Switch 2 (by phak)

A Switch 2 port (`psn-nx2-phak`) of [aggc01/phantasy-star-nova-recomp](https://github.com/aggc01/phantasy-star-nova-recomp), itself a fork of [Project Nativ](https://github.com/TheLostPantheon/nativ), specialized for Nintendo Switch 2 homebrew (`kaiHEN` / `libounce` / `OunceVK`).

The PS Vita release of *Phantasy Star Nova* (`PCSG00351`) is statically recompiled from ARMv7 to AArch64 C and runs natively on Switch 2 using an SDL3 GPU (`OunceVK`) rendering backend, libnx/libounce threading and audio (`audren`), and FFmpeg H.264/AAC movie playback.

> You bring your own copy of the game and PS Vita firmware. No game files or Sony firmware ship in this repository.

## Tested Configuration

| Item | Tested Setup |
| --- | --- |
| Console / OS | Nintendo Switch 2, Horizon OS `23.0.1` |
| Homebrew Environment | `kaiHEN` (title takeover) |
| Display Mode | Handheld and Docked (both run smoothly at native Vita resolution) |
| Game / Language | Japanese (`PCSG00351`, update `1.05`) tested only |
| Performance | Solid **60 FPS** at native Vita resolution (`960×544`, `render_scale = 1`) |

> **Resolution note:** `1080p` (`render_scale = 2`) could not be optimized to a locked 60 FPS on the current GPU path, so native Vita resolution (`960×544`, `render_scale = 1`) at **60 FPS** is the best available configuration for now.

## Prerequisites

### Toolchain & Libraries
- **devkitPro** with Switch 2 support (`devkitA64`, `libounce`, `portlibs/switch2` with `libouncevk-gl.a`, and `portlibs/switch` with `libavcodec`, `libswresample`, `libavutil`, `libdav1d`, `libbz2`, `zlib`, `freetype`).
- **CMake** + **Ninja** (on Windows with MSYS2, e.g. `C:/msys64/mingw64/bin`).
- **Python 3.12+** (64-bit) with packages in `requirements.txt`.
- **devkitPro SDL3 fork** (`switch-sdl-3.4` branch of `devkitPro/SDL`), patched with [`switch2/patch_sdl_switch_vulkan.py`](switch2/patch_sdl_switch_vulkan.py).

### Game & Firmware Files (User-Supplied)
- *Phantasy Star Nova* JP (`PCSG00351`) **1.00** base + **1.05** update (PKG or decrypted `app`/`patch` folders) + license (`work.bin` / `.rif`).
- PS Vita System Software **3.74** (`PSVUPDAT.PUP`).

---

## Setup & Build

### 1. Recompile the game and generate `.img` assets

Create the Python environment, extract firmware 3.74 modules, and analyze/recompile `PCSG00351`:

```bash
python -m venv .venv
./.venv/Scripts/python.exe -m pip install -r requirements.txt   # Linux/macOS: ./.venv/bin/python
mkdir -p dump

./.venv/Scripts/python.exe pipeline/vitarecomp.py firmware /path/to/PSVUPDAT.PUP
./.venv/Scripts/python.exe pipeline/vitarecomp.py add /path/to/base-game.pkg --license /path/to/work.bin --no-build
./.venv/Scripts/python.exe pipeline/vitarecomp.py add /path/to/update-1.05.pkg --no-build
```

> `--no-build` skips the desktop PC build and generates `dump/decrypted/PCSG00351/recomp/` (lifted C sources, `img/`, and `fs/app0/`).

### 2. Patch & build SDL3 for Switch 2

Clone `devkitPro/SDL` (`switch-sdl-3.4`) alongside this repository as `../SDL-switch34` (or set `SW2_SDL=/path/to/SDL-switch34`), apply the Vulkan + audio + non-EGL window patches, and build `libSDL3.a`:

```bash
git clone -b switch-sdl-3.4 https://github.com/devkitPro/SDL.git ../SDL-switch34
python switch2/patch_sdl_switch_vulkan.py ../SDL-switch34

export DEVKITPRO=/opt/devkitpro   # Windows Git Bash: C:/msys64/opt/devkitpro
cmake -S ../SDL-switch34 -B ../SDL-switch34/build-switch2 -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/switch2/switch2.cmake" \
  -DDEVKITPRO="$DEVKITPRO" -DNINTENDO_SWITCH=ON -DCMAKE_BUILD_TYPE=Release \
  -DSDL_SHARED=OFF -DSDL_STATIC=ON -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF -DSDL_INSTALL_TESTS=OFF
cmake --build ../SDL-switch34/build-switch2 -j 8
```

Verify the CMake configure summary reports `GPU drivers: vulkan` and `Video drivers: ... switch`.

### 3. Build `game_switch2.nro`

From `dump/decrypted/PCSG00351/recomp` (in Git Bash on Windows, or shell on Linux/macOS):

```bash
cd dump/decrypted/PCSG00351/recomp
WD=$(pwd)   # Windows Git Bash: WD=$(cygpath -m "$PWD")
MODS=$(ls mod_*.c | grep -v _part | sed 's/\.c$//' | sed "s|^|$WD/|" | tr '\n' ' ')
PK="$WD/../../../../packs/PCSG00351/hooks.c"

export PATH=$DEVKITPRO/devkitA64/bin:$PATH
TARGET=switch2 DEVKITPRO="$DEVKITPRO" JOBS=8 \
  RECOMP_MODULE_BASES="$MODS" RECOMP_PACK_SOURCES="$PK" \
  python ../../../../runtime/build.py game game_switch2.elf
```

This produces `game_switch2.elf`, `game_switch2.nacp`, and **`game_switch2.nro`**.

### 4. SD Card Setup

Copy the built `.nro`, config templates, module images, and game data to your Switch 2 SD card under `sdmc:/switch/psn-nx2/`:

```text
sdmc:/switch/psn-nx2/
├── game_switch2.nro
├── env.txt                 # from switch2/env.txt
├── settings.ini            # from switch2/settings.ini
├── img/                    # game.img + libc/libgxm_es4/libgpu_es4/libscemp4/libsceavplayer .img
└── fs/
    └── app0/               # CPK archives from dump/decrypted/PCSG00351/recomp/fs/app0/
```

Launch `game_switch2.nro` through hbmenu under `kaiHEN` title takeover.

### Optional: English Localization (Untested on Switch 2)

The upstream repository includes an automated English localization pipeline (`packs/PCSG00351/english/`). This was **not** used or tested in this Switch 2 build, so expect rough edges if you enable it:

1. Place your own copy of `glenthregular.ttf` (Glenth Regular) into `packs/PCSG00351/english/fonts/glenthregular.ttf` before step 1, or run `./.venv/Scripts/python.exe pipeline/vitarecomp.py localize PCSG00351` afterward.
2. Copy the generated `dump/decrypted/PCSG00351/lang/` folder to `sdmc:/switch/psn-nx2/fs/lang/` on your SD card (alongside `fs/app0/`). You can also switch between English and Japanese in the **Game -> Language** menu.

## Controls

- **Minus + Plus** (or **Home**): Open/close the `psn-nx2-phak` in-game menu
- **L1 + Left Stick + A/B**: Simulate Vita front touchscreen cursor
- **Right Stick / Face Buttons / Triggers**: Mapped 1:1 to Vita controls

made with <3 - pko + google hydrogen!
