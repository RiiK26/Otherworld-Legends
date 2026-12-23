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
- `src/Modules/Hooks/` — Hook macros (`Hooks.hpp`), feature registration & central main-thread dispatcher `Hooks::QueueMainThread` (`Hooks.cpp`), centralized offsets (`Offsets.hpp`), engine AOB signatures (`Signatures.hpp`)
- `src/Modules/Il2CppResolver/` — Dynamic IL2CPP runtime resolution (`IL2CPP_Resolver.hpp`, `API/Class.hpp` supporting multi-segment namespaces, `Outer/Nested` class paths, and `GetObjectClass`/`GetArrayElementSize`/`GetElementClass` helpers)
- `src/Modules/Menu/` — DX11/DX12 `Present` hook, `WndProc` input routing, ImGui tabs, `config.txt` load/save (`Menu.hpp`, `Menu.cpp`)
- `src/Features/<Domain>/` — Feature modules synced 1:1 with ImGui tabs:
  - `Player/` — `GodMode.{hpp,cpp}` (damage-block invincibility, damage/speed, full skill + dodge/dash cooldown bypass via `Body` `MultiFloat`s and `body.skillList[1]->FixedCountdown`), `SetExp.{hpp,cpp}` (Adventure Level EXP via `AdventureLevelArchive`), `AsuraPower.{hpp,cpp}` (Power of Asura points via `Archive/PlayerArchive.AsuraPowerPointMax` capped at `50000` + all 9 schemes via `ArchiveUtility`)
  - `Economy/` — `Currency.{hpp,cpp}` (per-currency balance editor for `EncryptValue` fields and `_resourceDic`), `LuckyDecomposer.{hpp,cpp}` (guaranteed 1.4x max Soul Stone payout via `DecompositionMachine.percentArray` with backup/restore), `DailyTasks.{hpp,cpp}` (one-click Daily Commissions via `ECSV.Components.DailyBoxComponent` / `DailyBoxArchive` and Daily Tasks via `DailyActivityComponent`), `FreeStore.{hpp,cpp}` (zeroes lobby in-game currency shop costs, hero upgrades via `LevelAbilityEx`/`NagaPowerEx`/`MythicDivinityConfig`, and Asura/Ban reset & scheme costs with backup/restore; strictly skips `RealMoney`/IAP and Moye shop entries)
  - `Unlock/` — `Walkman.{hpp,cpp}` (repairs Walkman & unlocks `AlbumConfig/AlbumName` tapes), `BossSkills.{hpp,cpp}` (unlocks Khan/`ExSkillNPC` boss skills from `DataManager.SharedSkillConfigData`), `Achievements.{hpp,cpp}` (completes `AchievementManager.GetItems()` with a single `SaveData()` flush + `FixBugRecheck()`), `Statues.{hpp,cpp}` (unlocks Achievement Room Boss/Monster Lv3/Special statues + `FloorSkinConfigData` room scenes)
  - `AntiCheat/` — `AntiCheat.{hpp,cpp}` (clears `Archive/PlayerArchive.isCheated`)
  - `Tools/` — `SignatureDumper.{hpp,cpp}` (runtime offset validation & `Offsets.hpp` generator)
- `config.json` — Baseline game version (`version`, consumed by `CMakeLists.txt` as `PROJECT_VERSION`) and structural field signature rules

## Code Conventions & Boundaries
- **Modular Architecture**: 1 feature = 1 `.hpp`/`.cpp` pair inside `src/Features/<Domain>/`. No god files.
- **UI/Feature Sync**: `src/Features/<Domain>/` directories MUST map 1:1 with the ImGui tab names in `src/Modules/Menu/Menu.cpp` (e.g., `Player`, `Economy`, `Unlock`, `Tools`).
- **HybridCLR Architecture & Main-Thread Invocation**:
  - Game logic (`Hero`, `Body`, `Character`, `Skill`, `Archive/PlayerArchive`, `AdventureLevelArchive`, `AsuraPowerUI`, `DecompositionMachine`, `ProductData`, `DataManager`, `LevelAbilityEx`, `NagaPowerEx`, `MythicDivinityConfig`, `AchievementManager`, `DailyActivityComponent`, `ECSV.Components.DailyBoxComponent`, `EncryptValue`, etc.) runs IL-interpreted via HybridCLR (`GameLogic.dll`), not AOT-compiled in `GameAssembly.dll`.
  - Prefer check-before-write field patching for simple state (`GodMode`, `LuckyDecomposer`, `AntiCheat`), and reserve `HOOK_SIGNATURE` / `HOOK_METHOD` / `IL2CPP::ResolveUnityMethod` for AOT Unity engine or native methods.
  - Never call a HybridCLR method pointer obtained from `GetMethodPointer` directly or call managed methods from the `Present` render thread. Always resolve `il2cppMethodInfo*` via `GetMethodInfo`, queue work on the Unity main thread (`Hooks::QueueMainThread` for one-shot actions, or a dedicated AOT `UnityEngine.Time` hook forwarding `const void* method`), invoke via `IL2CPP::Class::Utils::RuntimeInvoke`, and cache readouts in `std::atomic` for ImGui.
  - **Active `UnityEngine.Time` hook assignments** (MinHook allows only one hook per target — never double-hook): `Currency` -> `get_deltaTime`, `SetExp` -> `get_time`, `Hooks::QueueMainThread` (`AsuraPower`, `DailyTasks`, `Walkman`, `BossSkills`, `Achievements`, `Statues`) -> `get_unscaledDeltaTime`, `FreeStore` -> `get_unscaledTime`. Prefer `Hooks::QueueMainThread` for new one-shot main-thread actions instead of adding new `Time` hooks.
- **In-Game Level Distinctions**:
  - `AdventureLevelArchive` backs lobby **Chronicles of Adventures** (max level `30`). When adding EXP in `SetExp`, invoke `AddExp` (`ToAddExp`) without calling `SyncViewArchiveByRealArchive()` immediately so opening Chronicles of Adventures animates and unlocks level rewards properly.
  - In-match portrait digit in `PlayerMainUI` is `RuntimeDifficultLevel` (difficulty), and `BackpackPropertiesCanvasUI` shows per-hero `HeroArchive` level—neither reads `AdventureLevelArchive`.
- **Centralized Offsets & Dynamic Struct Layouts**:
  - Keep tick-patched field offsets in `src/Modules/Hooks/Offsets.hpp`, matching rules in `config.json`, and `SignatureDumper.cpp` in sync. Place CLR runtime internals (`FirstStaticField`, `String_*`, `Array_*`, `List_*`, `Dictionary_*`) under `Offsets::CLR` and `ResourceTag` enums under `Offsets::ResourceTag`. Never scatter raw magic offsets or call `GetFieldOffset` inside tick loops.
  - For generic `Dictionary<K, StructV>` or value-type arrays (`FreeStore`, `BossSkills`, `Statues`), resolve exact strides and field offsets once at initialization via `GetObjectClass` / `GetArrayElementSize` / `GetElementClass` / `GetFieldOffset` (subtracting the boxed struct header calibrated from `Entry.hashCode`) instead of assuming `Entry_stride = 0x18`.
- **Namespaces, Nested Types & Early Injection**: `IL2CPP::Class::Find` splits on the last `.` for namespaces (e.g., `"ECSV.Components.DailyBoxComponent"`, `"Achievement.AchievementItem"`) and `/` for nested types (e.g., `"Archive/PlayerArchive"`, `"ProductData/ProductPrice"`, `"AlbumConfig/AlbumName"`, `"StatueConfig/StatueName"`). Cache resolved class/method pointers with throttled lazy re-resolution when `nullptr` because HybridCLR loads hot-update assemblies after DLL attach.
- **Tick Loop, Hook & Save Performance**:
  - Return early in `OnTick()` / `Time` hooks when toggles are inactive and no state needs restoration (`GodMode`, `LuckyDecomposer`, `FreeStore`). Prefer `Character_isBlockDamage` over overwriting `currentHealth`/`currentShield`.
  - For `Nullable<float>` fields (`MultiFloat_fixedValue`, `Skill_fixedCountdown`), write the `float` value (`+4`) before setting `hasValue` (`+0`); use `0.01f` on `Skill_fixedCountdown` (`body.skillList[1]`, Dodge/Dash) to avoid `0/0` `NaN` in `Ive.Countdown`.
  - Never write memory unconditionally; always check first (`if (*ptr != value)`). Cache static tables (`GetFixNeedExp` in `SetExp`), `_resourceDic` slots (`Currency`), and array/root pointers (`LuckyDecomposer`, `FreeStore`), and restore modified game state on toggle-off and `Uninitialize()` (verifying dynamic Unity `MonoBehaviour` singletons still match and have a valid `m_CachedPtr` before patching/restoring).
  - Batch bulk save operations in memory and flush once (`AchievementManager.SaveData()` in `Achievements`, `SaveResourceData(tag)` per tag in `Statues`) instead of triggering `CryptoPrefs.Save()` per item.
  - Guard main-thread `Time` hooks with a relaxed atomic load before locking/exchanging, gate UI stat refreshes behind `Menu::Config.bMenuOpen`, and throttle using elapsed Unity float time rather than call-count modulo.
- **Scope Boundary (In-Game Currencies Only)**: Keep `FreeStore` strictly scoped to in-game currencies (`ProductPriceType.SoulStone`/`BlueStone`/`RedStone` with `!iapProductID.HasValue`) and never touch `ProductPriceType.RealMoney` or paid IAP/DLC entitlements.
- **Config & Toggles**: Store persistent feature toggles and parameters in `Menu::ConfigData` and serialize them via `config.txt` next to the DLL.
- **Initialization**: Every feature must expose `Initialize()` and `Uninitialize()` and register them in `src/Modules/Hooks/Hooks.cpp`.
- **Portability & Privacy**: Never commit local machine/host filesystem paths, Steam library paths, or user-specific directories into rules, skills, or source files.
- **Verification**: Always run `bash scripts/build all` after C++ edits (re-runs CMake so `file(GLOB ...)` picks up added or renamed `src/Features/*/*.cpp` files) and verify all targets compile cleanly.

## Project Skills
- When updating offsets, signatures, or features for a new game patch, read and follow `.agents/skills/game-update-workflow/SKILL.md`.
