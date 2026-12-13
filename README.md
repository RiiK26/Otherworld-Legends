# Otherworld Legends (PC Build — Steam)

Internal C++20 mod menu and auto-injector for *Otherworld Legends* (PC Steam build, DirectX 11 / DirectX 12, IL2CPP + HybridCLR).

## Features

- **Player**
  - **God Mode (Master)**
    - **Infinite HP**: Locks HP/Shield, blocks incoming damage, and enables tyrant/stiff resistance.
    - **High Damage**: Configurable weapon & displayed attack damage.
    - **Movement Speed**: Configurable movement speed multiplier.
  - **No Cooldown skills**: Removes skill cooldowns (main, secondary/EX, weapon skills).
- **Economy**
  - **Per-Currency Editor**: View live balances and apply custom **Set** or **+Add** amounts per currency (Soul Stones, Sapphires, Rubies, Weapon Enhancer Tickets, Resurrection Cards, Fertilizer, Trial Tickets, Universal Hero Fragments, Skin Fragments, Pet Food, Pet Toys, Mirage Pass Keys, Purification Solution, Gacha Coins, and Season Coins). Use inside the lobby; static stones/consumables persist after spending something and relogging.
- **Anti-Cheat**
  - Continuously suppresses `Archive/PlayerArchive.isCheated` in memory.
- **Tools**
  - **Dump Offset Signatures / Generate Offsets.hpp**: Runtime structural signature dumper using `config.json` rules for updating offsets after game patches.

## Usage (Release Zip)

1. Extract the release zip into a single folder. Keep `injector.exe` and `Otherworld-Legends.dll` together in the same folder.

2. **Windows**:
   - Run `injector.exe` (either **before** opening the game or **after** `Otherworld Legends.exe` is already running):
     - If the game is not open yet, `injector.exe` waits for `Otherworld Legends.exe` and its Unity/IL2CPP modules to load, then injects automatically.
     - If the game is already running, it injects immediately.
   - Optional CLI usage:
     - `injector.exe` — targets `Otherworld Legends.exe` using `Otherworld-Legends.dll` in the same folder
     - `injector.exe <path\to\dll>` — targets `Otherworld Legends.exe` with a custom DLL path
     - `injector.exe "<ProcessName.exe>" "<path\to\dll>"` — custom process and DLL path

3. **Linux (Steam / Proton)**:
   - Run
   ```bash
   ./run.sh #from the extracted release folder or

   ./scripts/run.sh #from a source code checkout
   ```
   either **before** launching *Otherworld Legends* via Steam or **after** the game is already running:
     If the game has not started yet, `run.sh` waits for Steam/Proton to launch `Otherworld Legends.exe` and then hands off to `injector.exe`.

## Controls & Configuration

- **`INSERT`**: Show / hide the menu overlay
- **`END`**: Unload the DLL cleanly
- **Config persistence**: Clicking **Save Config** writes settings to `config.txt` next to `Otherworld-Legends.dll`.

## Building from Source

### Prerequisites
- CMake `3.20+`
- **Linux cross-compile**: `mingw-w64` (`x86_64-w64-mingw32-gcc` / `g++` / `windres`)
- **Windows**: MSVC / Visual Studio Build Tools

### Build Commands
```bash
# Release DLL + injector.exe
./scripts/build

# Debug DLL (Otherworld-Legends-Dirty.dll) + injector.exe
./scripts/build dirty

# Build all targets
./scripts/build all
```
Built binaries are output to `build/release/`.

## Disclaimer

> [!WARNING]
> This software is created for **educational, and reverse-engineering purposes only**.
> Using modifications in online multiplayer environments violates the game's End User License Agreement (EULA) and Terms of Service (ToS), and may lead to account penalties or permanent suspensions.
> The authors and maintainers assume no liability or responsibility for any misuse or adverse consequences resulting from using this software.

## License

This Project Licensed under [MIT License](license)
