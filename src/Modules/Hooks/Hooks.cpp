#include "Hooks.hpp"

#include "../../Features/Player/GodMode.hpp"
#include "../../Features/Player/SetExp.hpp"
#include "../../Features/Player/AsuraPower.hpp"
#include "../../Features/Economy/Currency.hpp"
#include "../../Features/Economy/LuckyDecomposer.hpp"
#include "../../Features/Economy/DailyTasks.hpp"
#include "../../Features/Economy/FreeStore.hpp"
#include "../../Features/Unlock/Walkman.hpp"
#include "../../Features/Unlock/BossSkills.hpp"
#include "../../Features/Unlock/Achievements.hpp"
#include "../../Features/Unlock/Statues.hpp"
#include "../../Features/AntiCheat/AntiCheat.hpp"

#include "MinHook.h"

#include <algorithm>
#include <atomic>
#include <mutex>
#include <vector>

bool Hooks::bHooksFailed = false;

namespace
{
  using MainThreadTask_t                              = void (*)();
  using GetUnscaledDeltaTime_t                        = float(__fastcall*)(const void* method);

  GetUnscaledDeltaTime_t        oGetUnscaledDeltaTime = nullptr;
  void*                         s_DispatchTarget      = nullptr;
  std::mutex                    s_TaskMutex;
  std::vector<MainThreadTask_t> s_PendingTasks;
  std::atomic<bool>             s_HasPendingTasks{false};
  bool                          s_RunningTasks = false;

  float __fastcall hkDispatchUnscaledDeltaTime(const void* method)
  {
    if (s_HasPendingTasks.load(std::memory_order_relaxed) && !s_RunningTasks) {
      std::vector<MainThreadTask_t> batch;
      {
        std::lock_guard<std::mutex> lock(s_TaskMutex);
        batch.swap(s_PendingTasks);
        s_HasPendingTasks.store(false, std::memory_order_release);
      }

      if (!batch.empty()) {
        s_RunningTasks = true;
        for (MainThreadTask_t task : batch) {
          if (task)
            task();
        }
        s_RunningTasks = false;
      }
    }

    return oGetUnscaledDeltaTime ? oGetUnscaledDeltaTime(method) : 0.0f;
  }
}  // namespace

void Hooks::QueueMainThread(void (*task)())
{
  if (!task)
    return;

  std::lock_guard<std::mutex> lock(s_TaskMutex);
  if (std::find(s_PendingTasks.begin(), s_PendingTasks.end(), task) == s_PendingTasks.end())
    s_PendingTasks.push_back(task);
  s_HasPendingTasks.store(true, std::memory_order_release);
}

void Hooks::Initialize()
{
  int mhStatus = MH_Initialize();
  if (mhStatus != MH_OK && mhStatus != MH_ERROR_ALREADY_INITIALIZED) {
    Hooks::bHooksFailed = true;
  }

  // Central main-thread task dispatcher (UnityEngine.Time::get_unscaledDeltaTime)
  if (void* target = IL2CPP::ResolveUnityMethod("UnityEngine.Time", "get_unscaledDeltaTime", 0)) {
    if (
      MH_CreateHook(
        target, reinterpret_cast<LPVOID>(&hkDispatchUnscaledDeltaTime),
        reinterpret_cast<LPVOID*>(&oGetUnscaledDeltaTime)
      )
      == MH_OK
    ) {
      MH_EnableHook(target);
      s_DispatchTarget = target;
    }
  }

  // Initialize modular features
  Features::GodMode::Initialize();
  Features::Player::SetExp::Initialize();
  Features::Player::AsuraPower::Initialize();
  Features::Currency::Initialize();
  Features::Economy::LuckyDecomposer::Initialize();
  Features::Economy::DailyTasks::Initialize();
  Features::Economy::FreeStore::Initialize();
  Features::Unlock::Walkman::Initialize();
  Features::Unlock::BossSkills::Initialize();
  Features::Unlock::Achievements::Initialize();
  Features::Unlock::Statues::Initialize();
  Features::AntiCheat::Initialize();
}

void Hooks::Uninitialize()
{
  if (s_DispatchTarget) {
    MH_DisableHook(s_DispatchTarget);
    MH_RemoveHook(s_DispatchTarget);
    s_DispatchTarget = nullptr;
  }

  {
    std::lock_guard<std::mutex> lock(s_TaskMutex);
    s_PendingTasks.clear();
    s_HasPendingTasks.store(false, std::memory_order_release);
  }

  Features::GodMode::Uninitialize();
  Features::Player::SetExp::Uninitialize();
  Features::Player::AsuraPower::Uninitialize();
  Features::Currency::Uninitialize();
  Features::Economy::LuckyDecomposer::Uninitialize();
  Features::Economy::DailyTasks::Uninitialize();
  Features::Economy::FreeStore::Uninitialize();
  Features::Unlock::Walkman::Uninitialize();
  Features::Unlock::BossSkills::Uninitialize();
  Features::Unlock::Achievements::Uninitialize();
  Features::Unlock::Statues::Uninitialize();
  Features::AntiCheat::Uninitialize();

  // Disable/uninitialize MinHook here
  MH_DisableHook(MH_ALL_HOOKS);
  MH_Uninitialize();
}
