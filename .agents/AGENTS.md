# Project: Otherworld Legends

## Project Tech Stack
- **Language / Standard**: C++20
- **Hooking**: MinHook (`src/Modules/MinHook/`)
- **UI / Rendering**: ImGui (`src/Modules/ImGui/`) hooked into DirectX 11 / DirectX 12 `Present` + Win32 `WndProc`
- **Runtime Introspection**: Il2CppResolver (`src/Modules/Il2CppResolver/`)
- **Pattern Scanning**: Custom AOB scanner (`src/Cores/Scanner.*`)
- **Build System**: CMake + MinGW-w64 (Linux -> Windows cross-compile) or MSVC (Windows)

## Commands
- **Build release DLL + injector**: `bash scripts/build`
- **Build debug DLL (`Otherworld-Legends-Dirty.dll`)**: `bash scripts/build dirty`
- **Build all targets (`injector.exe`, `Otherworld-Legends.dll`, `Otherworld-Legends-Dirty.dll`)**: `bash scripts/build all`
- **Inject on Linux (Steam / Proton)**: `bash scripts/run.sh`
- **Inject on Windows**: Run `injector.exe` (targets `Otherworld Legends.exe` and defaults to `Otherworld-Legends.dll` in the same directory; waits if the game is not open yet, or injects immediately if already running)

## Project Map
- `src/Cores/` — DLL entrypoint (`dll.cpp`), process injector (`injector.cpp`), AOB memory scanner (`Scanner.*`)
- `src/Modules/Hooks/` — Hook macros (`Hooks.hpp`), feature registration (`Hooks.cpp`), centralized offsets (`Offsets.hpp`), engine AOB signatures (`Signatures.hpp`)
- `src/Modules/Il2CppResolver/` — Dynamic IL2CPP runtime resolution (`IL2CPP_Resolver.hpp`, `API/Class.hpp` supporting `Outer/Nested` class paths)
- `src/Modules/Menu/` — DX11/DX12 `Present` hook, `WndProc` input routing, ImGui tabs, `config.txt` load/save (`Menu.hpp`, `Menu.cpp`)
- `src/Features/<Domain>/` — Feature modules synced 1:1 with ImGui tabs (`Player`, `Economy`, `Tools`, `AntiCheat`)
- `config.json` — Baseline game version (`version`, consumed by `CMakeLists.txt` as `PROJECT_VERSION`) and structural field signature rules

## Code Conventions & Boundaries
- **Modular Architecture**: 1 feature = 1 `.hpp`/`.cpp` pair inside `src/Features/<Domain>/`. No god files.
- **UI/Feature Sync**: `src/Features/<Domain>/` directories MUST map 1:1 with the ImGui tab names in `src/Modules/Menu/Menu.cpp` (e.g., `Player`, `Economy`, `Tools`).
- **HybridCLR Architecture**: Game logic classes (`Hero`, `Body`, `Character`, `Archive/PlayerArchive`, `EncryptValue`, etc.) are IL-interpreted via HybridCLR (`GameLogic.dll`) at runtime, not AOT-compiled in `GameAssembly.dll`. Prefer per-tick field patching from `Present` for game logic; reserve `HOOK_SIGNATURE` / `HOOK_METHOD` for AOT Unity engine or native methods.
- **Centralized Offsets**: Keep all field offsets in `src/Modules/Hooks/Offsets.hpp` and matching rules in `config.json` (used by `src/Features/Tools/SignatureDumper.cpp`). Place C# runtime/CLR internals (`System.String`, `Dictionary`) under `Offsets::CLR`. Never scatter raw magic offsets across feature files or call `IL2CPP::Class::Utils::GetFieldOffset` inside tick loops.
- **Nested Types & Early Injection**: Use `"Outer/Nested"` syntax with `IL2CPP::Class::Find` for nested C# classes (e.g., `"Archive/PlayerArchive"`). When caching resolved `Il2CppClass*` pointers, support throttled lazy re-resolution if `nullptr` at `Initialize()` time, because HybridCLR hot-update assemblies may load after DLL attach.
- **Tick Loop Performance & Memory**: `OnTick()` runs every frame in `Present`. Never write memory unconditionally (`*ptr = value`); always check first (`if (*ptr != value) { *ptr = value; }`) to avoid unnecessary page dirtying. Cache expensive pointer/dictionary lookups with reallocation invalidation, and avoid `VirtualQuery` in per-frame ticks.
- **Config & Toggles**: Store persistent feature toggles and parameters in `Menu::ConfigData` and serialize them via `config.txt` next to the DLL.
- **Initialization**: Every feature must expose `Initialize()` and `Uninitialize()` and register them in `src/Modules/Hooks/Hooks.cpp`.
- **Portability & Privacy**: Never commit local machine/host filesystem paths, Steam library paths, or user-specific directories into rules, skills, or source files.
- **Verification**: Always run `bash scripts/build all` after C++ edits and verify all targets compile cleanly.

## Project Skills
- When updating offsets, signatures, or features for a new game patch, read and follow `.agents/skills/game-update-workflow/SKILL.md`.
