---
name: game-update-workflow
description: Step-by-step workflow for updating Otherworld-Legends offsets, signatures, HybridCLR class/field mappings, and features after a game update or project refactor.
---

# Game & Project Update Workflow

Use this skill whenever *Otherworld Legends* receives a game patch or when a feature stops working after an update while others still work.

## 1. Understand the Target Architecture

- **AOT vs HybridCLR split**:
  - Native/engine code (`UnityEngine.*`, IL2CPP runtime) lives in `GameAssembly.dll` + `Otherworld Legends_Data/il2cpp_data/Metadata/global-metadata.dat`.
  - Game logic (`Hero`, `Body`, `Character`, `Weapon`, `Skill`, `Archive/PlayerArchive`, `AsuraPowerUI`, `DecompositionMachine`, `ProductData`, `DataManager`, `LevelAbilityEx`, `NagaPowerEx`, `MythicDivinityConfig`, `AchievementManager`, `DailyActivityComponent`, `ECSV.Components.DailyBoxComponent`, `EncryptValue`, etc.) lives in the HybridCLR hot-update assembly (`GameLogic.dll`), which is loaded dynamically at runtime.
  - Because hot-update methods are IL-interpreted, native AOB hooking (`HOOK_SIGNATURE`) only works on AOT/Unity methods; game logic features either patch fields via `Offsets.hpp`, read `m_pStaticFields` (`Offsets::Class_staticFields`), or invoke managed methods on Unity's main thread via `IL2CPP::Class::Utils::RuntimeInvoke` inside distinct AOT `UnityEngine.Time` hooks (`Currency` -> `get_deltaTime`, `SetExp` -> `get_time`, `Hooks::QueueMainThread` -> `get_unscaledDeltaTime`, `FreeStore` -> `get_unscaledTime`).
  - Check `AdventureLevelCfgUtils.GetMaxLevel()` against `kMaxSupportedLevel` in `src/Features/Player/SetExp.cpp`, and `AsuraPowerUI`'s point cap (`50000`) / scheme count (`6` extra = `9` total) against `src/Features/Player/AsuraPower.cpp` whenever a patch raises progression limits.
- **Common reasons a feature breaks after a game patch**:
  1. **Field offsets shifted** because fields were added/removed/reordered in a class (e.g., `PlayerArchive`, `Character`, `Body`).
  2. **Field encryption or wrapper changed** (e.g., `EncryptValue` field order `_showValue` / `mValue` / `encryptKey` or XOR logic).
  3. **Class nesting or storage changed** (e.g., nested types like `Archive/PlayerArchive`, or instance vs `static` fields).
  4. **Timing / early injection**: DLL attached before HybridCLR finished loading `GameLogic.dll`, leaving `s_*Class == nullptr`.

## 2. Check Game Version & Project State

1. Ask the user for or locate the game installation directory dynamically at runtime (do **not** write local host paths into repo files).
2. Check the game's version files inside `<GAME_DIR>/Otherworld Legends_Data/StreamingAssets/` (`hotfixVersion`, `bundleVersionData.txt`) as a hint, **but do not blindly trust them** — game asset version files are sometimes stale or unmaintained by the game developers.
3. Compare against `version` in `config.json` (which `CMakeLists.txt` injects as `PROJECT_VERSION` for the ImGui window title and `.github/workflows/release.yml` uses to name the release zip). Treat `config.json` (`"version"`) as the authoritative project/release version.

## 3. Inspect Updated Types & Offsets

Choose the fastest path based on what broke:

### Path A: Structural Signature Regeneration (Offsets Shifted Only)
1. Check `config.json` (`structural_signatures`) and `src/Features/Tools/SignatureDumper.cpp`.
2. Build (`bash scripts/build`) and inject into the running game (`bash scripts/run.sh` or `injector.exe`).
3. Open the ImGui **Tools** tab and run **Dump Offset Signatures** / **Generate Offsets.hpp** to generate `Offsets_New.hpp` at runtime via `IL2CPP::Class::GetFields`.
4. Review generated offsets before copying into `src/Modules/Hooks/Offsets.hpp` — if new fields of the *same type* were inserted earlier in the class, update each rule's `index` in `config.json`.

### Path B: Deep Inspection (Changed Logic, Nested Classes, or Missing Fields)
When a feature still fails or a class is not found by `SignatureDumper`:
1. **Verify class name & nesting**:
   - Top-level classes use `"ClassName"` or `"Namespace.ClassName"`.
   - Nested C# classes use `"Outer/Nested"` (supported by `IL2CPP::Class::Find` in `src/Modules/Il2CppResolver/API/Class.hpp`). Never use `"Outer.Nested"` for nested types because `Find` treats `.` as a namespace separator.
2. **Inspect the runtime `GameLogic.dll` assembly**:
   - Inspect loaded `Il2CppClass` / `GameLogic.dll` metadata from the running `Otherworld Legends.exe` process (via Cheat Engine, ILSpy, or `monodis` on a temporary scratch dump in the agent scratch directory — never commit binary dumps into the repo).
   - Check:
     - **Field modifiers**: Are fields `static` (stored in `klass->m_pStaticFields` at `Offsets::Class_staticFields = 0xB8`) or instance fields?
     - **Field order & offsets**: Reconcile `config.json` rules (`type` + `index`) and `Offsets.hpp` constants.
     - **Method IL** (e.g., `EncryptValue.SetValue`, `EncryptValue.GetValue`, `EncryptValue.IsLegal`, `PlayerArchive.set_SoulStoneCount`): Verify the exact encryption formula, anti-cheat triggers (`isCheated`), and whether UI/save dictionaries (`_resourceDic`, `ResourceArchiveUnit`) are involved.
3. **Verify working features too**:
   - Even when a feature like `GodMode.cpp` still works, cross-check `Character`, `Hero`, `Body`, `Weapon`, `Skill`, `MultiFloat`, `DecompositionMachine`, and `Offsets::ResourceTag` values in `Offsets.hpp` and `config.json`, plus managed types/methods used by `SetExp`, `AsuraPower`, `DailyTasks`, `FreeStore`, and `Unlock/*` (`AdventureLevelArchive`, `AsuraPowerUI`, `ArchiveUtility`, `ECSV.Components.DailyBoxComponent`, `DailyBoxArchive`, `DailyActivityComponent`, `ProductData`, `DataManager`, `LevelAbilityEx`, `NagaPowerEx`, `MythicDivinityConfig`, `CommonCostUI`, `AchievementManager`, `StatueConfig`, `FloorSkinConfig`), so `SignatureDumper` and main-thread hooks stay accurate.

## 4. Update Code & Configuration

1. **`config.json`**:
   - Update `"version"` to match the new game version.
   - Update or add entries in `"structural_signatures"`.
2. **`src/Modules/Hooks/Offsets.hpp`**:
   - Update the version header comment and keep all offsets centralized here (with CLR layouts under `Offsets::CLR`).
3. **`src/Features/Tools/SignatureDumper.cpp`**:
   - Keep `ProcessField(...)` calls in sync with `Offsets.hpp` and `config.json`.
4. **Feature files (`src/Features/<Domain>/*.cpp`)**:
   - Keep 1:1 mapping with ImGui tabs in `src/Modules/Menu/Menu.cpp`.
   - Ensure any cached `Il2CppClass*` has throttled lazy re-resolution when `nullptr` so early injection (while the game is still loading) recovers once HybridCLR loads `GameLogic.dll`.
   - Keep `AntiCheat.cpp` suppressing `Archive/PlayerArchive.isCheated` safely on tick (read-before-write).
5. **Injector & Initialization (`src/Cores/injector.cpp`, `src/Cores/dll.cpp`)**:
   - Ensure `injector.cpp` targets `Otherworld Legends.exe`, waits cleanly for process launch + `GameAssembly.dll` + `UnityPlayer.dll` + main window when started before the game, and injects immediately when already running.

## 5. Build & Verification Checklist

- [ ] Run `bash scripts/build all` and confirm `injector.exe`, `Otherworld-Legends.dll`, and `Otherworld-Legends-Dirty.dll` all compile with exit code `0`.
- [ ] Run `git status` and `git diff` to verify no temporary dumps, `runtime_signatures.json`, `Offsets_New.hpp`, or local host paths are committed.
- [ ] Test both injection flows in-game (if running): launching injector while game is closed, and injecting after game is running, plus verifying modified features in-game.

