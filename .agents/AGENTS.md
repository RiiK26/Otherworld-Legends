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
- `src/Modules/Il2CppResolver/` — Dynamic IL2CPP runtime resolution (`IL2CPP_Resolver.hpp`, `API/Class.hpp` supporting multi-segment namespaces and `Outer/Nested` class paths)
- `src/Modules/Menu/` — DX11/DX12 `Present` hook, `WndProc` input routing, ImGui tabs, `config.txt` load/save (`Menu.hpp`, `Menu.cpp`)
- `src/Features/<Domain>/` — Feature modules synced 1:1 with ImGui tabs:
  - `Player/` — `GodMode.{hpp,cpp}` (damage-block invincibility, damage/speed, full skill + dodge/dash cooldown bypass via `Body` `MultiFloat`s and `body.skillList[1]->FixedCountdown`), `SetExp.{hpp,cpp}` (Adventure Level EXP via `AdventureLevelArchive`)
  - `Economy/` — `Currency.{hpp,cpp}` (per-currency balance editor for `EncryptValue` fields and `_resourceDic`), `LuckyDecomposer.{hpp,cpp}` (guaranteed 1.4x max Soul Stone payout via `DecompositionMachine.percentArray` with backup/restore), `DailyTasks.{hpp,cpp}` (one-click Daily Commissions via `ECSV.Components.DailyBoxComponent` / `DailyBoxArchive` and Daily Tasks via `DailyActivityComponent`)
  - `AntiCheat/` — `AntiCheat.{hpp,cpp}` (clears `Archive/PlayerArchive.isCheated`)
  - `Tools/` — `SignatureDumper.{hpp,cpp}` (runtime offset validation & `Offsets.hpp` generator)
- `config.json` — Baseline game version (`version`, consumed by `CMakeLists.txt` as `PROJECT_VERSION`) and structural field signature rules

## Code Conventions & Boundaries
- **Modular Architecture**: 1 feature = 1 `.hpp`/`.cpp` pair inside `src/Features/<Domain>/`. No god files.
- **UI/Feature Sync**: `src/Features/<Domain>/` directories MUST map 1:1 with the ImGui tab names in `src/Modules/Menu/Menu.cpp` (e.g., `Player`, `Economy`, `Tools`).
- **HybridCLR Architecture & Main-Thread Invocation**:
  - Game logic (`Hero`, `Body`, `Character`, `Skill`, `Archive/PlayerArchive`, `AdventureLevelArchive`, `DecompositionMachine`, `DailyActivityComponent`, `ECSV.Components.DailyBoxComponent`, `EncryptValue`, etc.) runs IL-interpreted via HybridCLR (`GameLogic.dll`), not AOT-compiled in `GameAssembly.dll`.
  - Prefer check-before-write field patching for simple state (`GodMode`, `LuckyDecomposer`, `AntiCheat`), and reserve `HOOK_SIGNATURE` / `HOOK_METHOD` / `IL2CPP::ResolveUnityMethod` for AOT Unity engine or native methods.
  - Never call a HybridCLR method pointer obtained from `GetMethodPointer` directly or call managed methods from the `Present` render thread. Always resolve `il2cppMethodInfo*` via `GetMethodInfo`, queue inputs atomically from UI, invoke on the Unity main thread via `IL2CPP::Class::Utils::RuntimeInvoke` inside an AOT `UnityEngine.Time` hook (`const void* method` forwarded to original), and cache readouts in `std::atomic` for ImGui.
  - **Active `UnityEngine.Time` hook assignments** (MinHook allows only one hook per target — never double-hook): `Currency` -> `get_deltaTime`, `SetExp` -> `get_time`, `DailyTasks` -> `get_unscaledDeltaTime`. Any new main-thread feature must use a distinct `UnityEngine.Time` getter or share a central dispatch hook.
- **In-Game Level Distinctions**:
  - `AdventureLevelArchive` backs lobby **Chronicles of Adventures** (max level `30`). When adding EXP in `SetExp`, invoke `AddExp` (`ToAddExp`) without calling `SyncViewArchiveByRealArchive()` immediately so opening Chronicles of Adventures animates and unlocks level rewards properly.
  - In-match portrait digit in `PlayerMainUI` is `RuntimeDifficultLevel` (difficulty), and `BackpackPropertiesCanvasUI` shows per-hero `HeroArchive` level—neither reads `AdventureLevelArchive`.
- **Centralized Offsets**: Keep all field offsets in `src/Modules/Hooks/Offsets.hpp`, matching rules in `config.json`, and `SignatureDumper.cpp` in sync. Place CLR runtime internals (`FirstStaticField`, `String_*`, `Array_*`, `List_*`, `Dictionary_*`) under `Offsets::CLR`. Never scatter raw magic offsets across features or call `GetFieldOffset` inside tick loops.
- **Namespaces, Nested Types & Early Injection**: `IL2CPP::Class::Find` splits on the last `.` for namespaces (e.g., `"ECSV.Components.DailyBoxComponent"`) and `/` for nested types (e.g., `"Archive/PlayerArchive"`, `"AnyTable/AdventureLevelCfgUtils"`, `"DailyBoxMissionConfig/DailyBoxMissionType"`). Cache resolved class/method pointers with throttled lazy re-resolution when `nullptr` because HybridCLR loads hot-update assemblies after DLL attach.
- **Tick Loop & Hook Performance**:
  - Return early in `OnTick()` when toggles are inactive and no state needs restoration (`GodMode`, `LuckyDecomposer`). Prefer `Character_isBlockDamage` over overwriting `currentHealth`/`currentShield` to avoid fighting engine clamps.
  - For `Nullable<float>` fields (`MultiFloat_fixedValue`, `Skill_fixedCountdown`), write the `float` value (`+4`) before setting `hasValue` (`+0`); use `0.01f` on `Skill_fixedCountdown` (`body.skillList[1]`, Dodge/Dash) to avoid `0/0` `NaN` in `Ive.Countdown`.
  - Never write memory unconditionally; always check first (`if (*ptr != value)`). Cache static tables (`GetFixNeedExp` in `SetExp`), `_resourceDic` slots (`Currency`), and array pointers (`s_PatchedArray` in `LuckyDecomposer`), and restore modified game state on toggle-off and `Uninitialize()`.
  - Guard main-thread `Time` hooks with a relaxed atomic load before `exchange`, gate UI stat refreshes behind `Menu::Config.bMenuOpen`, and throttle using elapsed Unity float time rather than call-count modulo.
- **Config & Toggles**: Store persistent feature toggles and parameters in `Menu::ConfigData` and serialize them via `config.txt` next to the DLL.
- **Initialization**: Every feature must expose `Initialize()` and `Uninitialize()` and register them in `src/Modules/Hooks/Hooks.cpp`.
- **Portability & Privacy**: Never commit local machine/host filesystem paths, Steam library paths, or user-specific directories into rules, skills, or source files.
- **Verification**: Always run `bash scripts/build all` after C++ edits (re-runs CMake so `file(GLOB ...)` picks up added or renamed `src/Features/*/*.cpp` files) and verify all targets compile cleanly.

## Project Skills
- When updating offsets, signatures, or features for a new game patch, read and follow `.agents/skills/game-update-workflow/SKILL.md`.
