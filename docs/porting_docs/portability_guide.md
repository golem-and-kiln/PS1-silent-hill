# Silent Hill (PlayStation 1) — 100% Portability & User Data Architecture

This guide explains how *Silent Hill* and its emulation toolchain are structured within the **Jank Mods** ecosystem to ensure **100% self-contained portability** with zero host pollution on both Windows and Linux.

---

## 1. Zero Host Pollution Principle

Standard PlayStation 1 emulators (e.g. DuckStation, Mednafen, ePSXe, SwanStation, RetroArch) default to storing memory cards, bios files, configuration settings, and screenshots across OS user directories:
- Windows: `%APPDATA%`, `%LOCALAPPDATA%`, `%USERPROFILE%\Documents`, `%USERPROFILE%\Saved Games`.
- Linux: `~/.config/`, `~/.local/share/`, `~/.wine/`, `~/Documents/`.

In this modded workspace:
- **Zero Host Pollution**: No files are written to host OS profile directories.
- **Dedicated `User Data` Hierarchy**: All memory cards, emulator configurations, crash dumps, and screenshots live strictly inside `modded game/User Data/`.
- **Relocatable Anywhere**: The entire `Silent Hill` directory can be moved to any drive letter on Windows (e.g. `C:`, `D:`, `R:`) or mounted at any Linux path without losing save files or breaking relative paths.

---

## 2. Directory Hierarchy (`modded game/User Data`)

```
Silent Hill/modded game/
└── User Data/
    ├── Configs/              # Emulator configurations and input profiles
    │   ├── duckstation.ini   # DuckStation configuration
    │   ├── mednafen.cfg      # Mednafen configuration
    │   └── retroarch.cfg     # RetroArch / SwanStation configuration
    ├── Logs/                 # Decompilation build logs & emulator debug traces
    │   ├── build.log         # Ninja / Make compilation output
    │   └── emulator.log      # Emulator runtime diagnostics
    ├── Save/                 # PlayStation 1 Memory Cards & Save States
    │   ├── card1.mcr         # Primary 15-block PS1 Memory Card
    │   ├── card2.mcr         # Secondary PS1 Memory Card
    │   └── states/           # Emulator quicksave slots (.st0 - .st9)
    ├── Screenshots/          # In-game captures
    └── wineprefix/           # Isolated Wine prefix (Linux / Proton launches)
```

---

## 3. Runtime Data Isolation & Redirection

The Python launch wrapper (`utilities/launch_psx.py`) and Windows/Linux launch scripts enforce data isolation via:

### 1. Environment Variable Scoping
When launching an emulator, the environment variables for user directories are strictly overridden for the child process:
```cmd
set "XDG_CONFIG_HOME=%USER_DATA%\Configs"
set "XDG_DATA_HOME=%USER_DATA%"
set "APPDATA=%USER_DATA%\Configs"
set "LOCALAPPDATA=%USER_DATA%\Configs"
set "USERPROFILE=%USER_DATA%"
set "WINEPREFIX=%USER_DATA%\wineprefix"
```

### 2. Emulator-Specific Memory Card Redirection
When launching emulators that support CLI arguments, explicit memory card paths are passed:
- **DuckStation**: `-batch -settings "%USER_DATA%\Configs\settings.ini"`
- **Mednafen**: `-psx.memcard1 "%USER_DATA%\Save\card1.mcr"`
- **RetroArch**: `--appendconfig "%USER_DATA%\Configs\retroarch.cfg"`

### 3. Build & Decompilation Isolation
When building modded binaries via `utilities/build-mod.cmd`:
- Python virtual environments and temporary object files remain inside `utilities/silent-hill-decomp/build/`.
- Output binaries and build logs are streamed to `modded game/User Data/Logs/build.log`.
- Rebuilt CD images (`SLUS-00707.bin` / `.cue`) are automatically output into `modded game/` and mirrored to `mods/`.

---

## 4. Cross-Platform Linux / Wine Isolation

For users launching the game under Linux:
- `run-modded.sh` binds `WINEPREFIX="${GAME_DIR}/modded game/User Data/wineprefix"`.
- Prevents Wine or Proton from generating files in the user's home folder (`~/.wine`).
- Eliminates Windows-to-Linux path bleeding.

---

## 5. Native Windows PC Port Isolation (`SilentHillPC.exe`)

For the native Windows x64 executable:
- **Configurations (`User Data/Configs/config.cfg`)**: Hardlinked directly to `modded game/config.cfg` and mirrored in `mods/`. Config modifications persist cleanly without creating registry keys or `%APPDATA%` files.
- **Saves (`User Data/Save/`)**: PsyCross memory card storage (`0.MCD`, `8.MCD`) is redirected to `User Data/Save/`. NTFS junctions from `modded game/save` and `modded game/gamedata/save` guarantee backward compatibility with zero host pollution.
- **Logs (`User Data/Logs/`)**: Timestamped runtime logs (`SilentHill_YYYYMMDD_HHMMSS.log`) are generated directly in `User Data/Logs/` via `SH_LogPath()`.
- **Display & Resolution**: Configured with `fullscreen = 2` (borderless windowed fullscreen) and `width = 0`, `height = 0` (auto-detected native monitor resolution). The game queries `SDL_GetDesktopDisplayMode` on launch and allocates the OpenGL internal render target to match the primary monitor's native resolution 1:1.
- **Boot Flow**: `skip_intros = 1` bypasses the graphic warning screen, Konami logo, and KCET logo, immediately loading all required assets and transitioning into the opening FMV cutscene (`FILE_XA_C1_20670`), which seamlessly advances to the main menu upon completion or skip.

