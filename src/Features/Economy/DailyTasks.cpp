/*
 * DailyTasks.cpp — Otherworld Legends
 *
 * One-click completion for:
 *   1. Daily Commissions (ECSV.Components.DailyBoxComponent / DailyBoxArchive):
 *      Checks active commission mission types via DailyBoxMissionPoolContainsMissionType
 *      and invokes AddMissionProgress (auto-clamped to each mission's MaxProgress) +
 *      CheckDailyBlueBoxComplete on Unity's main thread.
 *   2. Daily Tasks / Activity (DailyActivityComponent):
 *      Iterates get_dailyEventsArray(), fills remaining counts via AddEventComplete,
 *      and persists via SaveEventCompleteCount on Unity's main thread.
 */

#include "DailyTasks.hpp"
#include "../../Modules/Hooks/Hooks.hpp"                     // IWYU pragma: keep
#include "../../Modules/Hooks/Offsets.hpp"
#include "../../Modules/Il2CppResolver/IL2CPP_Resolver.hpp"  // IWYU pragma: keep

#include <atomic>
#include <cstdint>

namespace Features::Economy::DailyTasks
{
  namespace
  {
    constexpr uint32_t kFlagCommissions                 = 1u << 0;
    constexpr uint32_t kFlagDailyTasks                  = 1u << 1;

    Unity::il2cppClass*      s_DailyBoxComponentClass   = nullptr;
    Unity::il2cppClass*      s_DailyBoxArchiveClass     = nullptr;
    Unity::il2cppClass*      s_MissionTypeEnumClass     = nullptr;
    Unity::il2cppClass*      s_SystemEnumClass          = nullptr;
    Unity::il2cppMethodInfo* s_EnumGetValuesMethod      = nullptr;
    Unity::il2cppMethodInfo* s_PoolContainsMethod       = nullptr;
    Unity::il2cppMethodInfo* s_AddMissionProgressMethod = nullptr;
    Unity::il2cppMethodInfo* s_CheckBlueBoxMethod       = nullptr;

    Unity::il2cppClass*      s_DailyActivityClass       = nullptr;
    Unity::il2cppMethodInfo* s_GetActivitySingleton     = nullptr;
    Unity::il2cppMethodInfo* s_GetDailyEventsArray      = nullptr;
    Unity::il2cppMethodInfo* s_GetEventCompleteCount    = nullptr;
    Unity::il2cppMethodInfo* s_GetEventMaxCompleteTimes = nullptr;
    Unity::il2cppMethodInfo* s_AddEventComplete         = nullptr;
    Unity::il2cppMethodInfo* s_SaveEventCompleteCount   = nullptr;

    std::atomic<uint32_t> s_PendingFlags{0};

    using GetUnscaledDeltaTime_t          = float(__fastcall*)(const void* method);
    GetUnscaledDeltaTime_t oGetUnscaledDT = nullptr;

    bool IsValidPtr(const void* p) { return p && reinterpret_cast<uintptr_t>(p) >= 0x10000; }

    void EnsureResolved()
    {
      if (!s_DailyBoxComponentClass)
        s_DailyBoxComponentClass = IL2CPP::Class::Find("ECSV.Components.DailyBoxComponent");
      if (!s_DailyBoxArchiveClass)
        s_DailyBoxArchiveClass = IL2CPP::Class::Find("DailyBoxArchive");
      if (!s_MissionTypeEnumClass)
        s_MissionTypeEnumClass = IL2CPP::Class::Find("DailyBoxMissionConfig/DailyBoxMissionType");
      if (!s_SystemEnumClass)
        s_SystemEnumClass = IL2CPP::Class::Find("System.Enum");

      if (s_SystemEnumClass && !s_EnumGetValuesMethod)
        s_EnumGetValuesMethod = IL2CPP::Class::Utils::GetMethodInfo(s_SystemEnumClass, "GetValues", 1);
      if (s_DailyBoxArchiveClass && !s_PoolContainsMethod) {
        s_PoolContainsMethod =
          IL2CPP::Class::Utils::GetMethodInfo(s_DailyBoxArchiveClass, "DailyBoxMissionPoolContainsMissionType", 1);
      }
      if (s_DailyBoxComponentClass && !s_AddMissionProgressMethod) {
        s_AddMissionProgressMethod =
          IL2CPP::Class::Utils::GetMethodInfo(s_DailyBoxComponentClass, "AddMissionProgress", 2);
      }
      if (s_DailyBoxComponentClass && !s_CheckBlueBoxMethod) {
        s_CheckBlueBoxMethod =
          IL2CPP::Class::Utils::GetMethodInfo(s_DailyBoxComponentClass, "CheckDailyBlueBoxComplete", 0);
      }

      if (!s_DailyActivityClass)
        s_DailyActivityClass = IL2CPP::Class::Find("DailyActivityComponent");

      if (s_DailyActivityClass) {
        if (!s_GetActivitySingleton)
          s_GetActivitySingleton = IL2CPP::Class::Utils::GetMethodInfo(s_DailyActivityClass, "get_singleton", 0);
        if (!s_GetDailyEventsArray)
          s_GetDailyEventsArray = IL2CPP::Class::Utils::GetMethodInfo(s_DailyActivityClass, "get_dailyEventsArray", 0);
        if (!s_GetEventCompleteCount) {
          s_GetEventCompleteCount =
            IL2CPP::Class::Utils::GetMethodInfo(s_DailyActivityClass, "GetEventCompleteCount", 1);
        }
        if (!s_GetEventMaxCompleteTimes) {
          s_GetEventMaxCompleteTimes =
            IL2CPP::Class::Utils::GetMethodInfo(s_DailyActivityClass, "GetEventMaxCompleteTimes", 1);
        }
        if (!s_AddEventComplete)
          s_AddEventComplete = IL2CPP::Class::Utils::GetMethodInfo(s_DailyActivityClass, "AddEventComplete", 2);
        if (!s_SaveEventCompleteCount) {
          s_SaveEventCompleteCount =
            IL2CPP::Class::Utils::GetMethodInfo(s_DailyActivityClass, "SaveEventCompleteCount", 0);
        }
      }
    }

    int32_t InvokeIntStatic(Unity::il2cppMethodInfo* method, void** params = nullptr)
    {
      if (!method)
        return -1;
      Unity::il2cppObject* exc = nullptr;
      Unity::il2cppObject* res = IL2CPP::Class::Utils::RuntimeInvoke(method, nullptr, params, &exc);
      if (exc || !IsValidPtr(res))
        return -1;
      return *reinterpret_cast<const int32_t*>(reinterpret_cast<uintptr_t>(res) + sizeof(Unity::il2cppObject));
    }

    bool InvokeBoolStatic(Unity::il2cppMethodInfo* method, void** params = nullptr)
    {
      if (!method)
        return false;
      Unity::il2cppObject* exc = nullptr;
      Unity::il2cppObject* res = IL2CPP::Class::Utils::RuntimeInvoke(method, nullptr, params, &exc);
      if (exc || !IsValidPtr(res))
        return false;
      return *reinterpret_cast<const bool*>(reinterpret_cast<uintptr_t>(res) + sizeof(Unity::il2cppObject));
    }

    void RunCompleteCommissions()
    {
      if (!s_PoolContainsMethod || !s_AddMissionProgressMethod)
        return;

      int32_t fallbackValues[26];
      for (int32_t i = 0; i < 26; ++i)
        fallbackValues[i] = i;

      const int32_t* missionTypes = fallbackValues;
      int32_t        count        = 26;

      if (s_EnumGetValuesMethod && s_MissionTypeEnumClass) {
        if (Unity::il2cppObject* sysType = IL2CPP::Class::GetSystemType(s_MissionTypeEnumClass)) {
          void*                args[1] = {sysType};
          Unity::il2cppObject* exc     = nullptr;
          Unity::il2cppObject* arrObj = IL2CPP::Class::Utils::RuntimeInvoke(s_EnumGetValuesMethod, nullptr, args, &exc);
          if (!exc && IsValidPtr(arrObj)) {
            int32_t arrLen =
              *reinterpret_cast<const int32_t*>(reinterpret_cast<uintptr_t>(arrObj) + Offsets::CLR::Array_length);
            if (arrLen > 0 && arrLen <= 256) {
              missionTypes =
                reinterpret_cast<const int32_t*>(reinterpret_cast<uintptr_t>(arrObj) + Offsets::CLR::Array_data);
              count = arrLen;
            }
          }
        }
      }

      int32_t kCompleteAmount = 999999;
      for (int32_t i = 0; i < count; ++i) {
        int32_t missionType  = missionTypes[i];
        void*   checkArgs[1] = {&missionType};
        if (!InvokeBoolStatic(s_PoolContainsMethod, checkArgs))
          continue;

        void*                addArgs[2] = {&missionType, &kCompleteAmount};
        Unity::il2cppObject* exc        = nullptr;
        IL2CPP::Class::Utils::RuntimeInvoke(s_AddMissionProgressMethod, nullptr, addArgs, &exc);
      }

      if (s_CheckBlueBoxMethod) {
        Unity::il2cppObject* exc = nullptr;
        IL2CPP::Class::Utils::RuntimeInvoke(s_CheckBlueBoxMethod, nullptr, nullptr, &exc);
      }
    }

    void RunCompleteDailyTasks()
    {
      if (
        !s_GetActivitySingleton || !s_GetDailyEventsArray || !s_GetEventCompleteCount || !s_GetEventMaxCompleteTimes
        || !s_AddEventComplete
      ) {
        return;
      }

      Unity::il2cppObject* exc = nullptr;
      Unity::il2cppObject* singleton =
        IL2CPP::Class::Utils::RuntimeInvoke(s_GetActivitySingleton, nullptr, nullptr, &exc);
      if (exc || !IsValidPtr(singleton))
        return;

      exc = nullptr;
      Unity::il2cppObject* eventsArr =
        IL2CPP::Class::Utils::RuntimeInvoke(s_GetDailyEventsArray, nullptr, nullptr, &exc);
      if (exc || !IsValidPtr(eventsArr))
        return;

      int32_t len =
        *reinterpret_cast<const int32_t*>(reinterpret_cast<uintptr_t>(eventsArr) + Offsets::CLR::Array_length);
      if (len <= 0 || len > 128)
        return;

      const int32_t* events =
        reinterpret_cast<const int32_t*>(reinterpret_cast<uintptr_t>(eventsArr) + Offsets::CLR::Array_data);

      bool anyUpdated = false;
      for (int32_t i = 0; i < len; ++i) {
        int32_t ev       = events[i];
        void*   evArg[1] = {&ev};
        int32_t maxCnt   = InvokeIntStatic(s_GetEventMaxCompleteTimes, evArg);
        int32_t curCnt   = InvokeIntStatic(s_GetEventCompleteCount, evArg);
        if (maxCnt <= 0 || curCnt < 0 || curCnt >= maxCnt)
          continue;

        int32_t              remain     = maxCnt - curCnt;
        void*                addArgs[2] = {&ev, &remain};
        Unity::il2cppObject* addExc     = nullptr;
        IL2CPP::Class::Utils::RuntimeInvoke(s_AddEventComplete, singleton, addArgs, &addExc);
        if (!addExc)
          anyUpdated = true;
      }

      if (anyUpdated && s_SaveEventCompleteCount) {
        Unity::il2cppObject* saveExc = nullptr;
        IL2CPP::Class::Utils::RuntimeInvoke(s_SaveEventCompleteCount, nullptr, nullptr, &saveExc);
      }
    }

    float __fastcall hkGetUnscaledDeltaTime(const void* method)
    {
      if (s_PendingFlags.load(std::memory_order_relaxed) != 0) {
        uint32_t flags = s_PendingFlags.exchange(0, std::memory_order_acq_rel);
        if (flags != 0) {
          EnsureResolved();
          if (flags & kFlagCommissions)
            RunCompleteCommissions();
          if (flags & kFlagDailyTasks)
            RunCompleteDailyTasks();
        }
      }

      return oGetUnscaledDT ? oGetUnscaledDT(method) : 0.0f;
    }
  }  // namespace

  void Initialize()
  {
    s_DailyBoxComponentClass   = nullptr;
    s_DailyBoxArchiveClass     = nullptr;
    s_MissionTypeEnumClass     = nullptr;
    s_SystemEnumClass          = nullptr;
    s_EnumGetValuesMethod      = nullptr;
    s_PoolContainsMethod       = nullptr;
    s_AddMissionProgressMethod = nullptr;
    s_CheckBlueBoxMethod       = nullptr;
    s_DailyActivityClass       = nullptr;
    s_GetActivitySingleton     = nullptr;
    s_GetDailyEventsArray      = nullptr;
    s_GetEventCompleteCount    = nullptr;
    s_GetEventMaxCompleteTimes = nullptr;
    s_AddEventComplete         = nullptr;
    s_SaveEventCompleteCount   = nullptr;
    s_PendingFlags.store(0, std::memory_order_relaxed);

    EnsureResolved();

    if (void* target = IL2CPP::ResolveUnityMethod("UnityEngine.Time", "get_unscaledDeltaTime", 0)) {
      if (
        MH_CreateHook(
          target, reinterpret_cast<LPVOID>(hkGetUnscaledDeltaTime), reinterpret_cast<LPVOID*>(&oGetUnscaledDT)
        )
        == MH_OK
      ) {
        MH_EnableHook(target);
      }
    }
  }

  void Uninitialize()
  {
    s_PendingFlags.store(0, std::memory_order_relaxed);
    s_DailyBoxComponentClass   = nullptr;
    s_DailyBoxArchiveClass     = nullptr;
    s_MissionTypeEnumClass     = nullptr;
    s_SystemEnumClass          = nullptr;
    s_EnumGetValuesMethod      = nullptr;
    s_PoolContainsMethod       = nullptr;
    s_AddMissionProgressMethod = nullptr;
    s_CheckBlueBoxMethod       = nullptr;
    s_DailyActivityClass       = nullptr;
    s_GetActivitySingleton     = nullptr;
    s_GetDailyEventsArray      = nullptr;
    s_GetEventCompleteCount    = nullptr;
    s_GetEventMaxCompleteTimes = nullptr;
    s_AddEventComplete         = nullptr;
    s_SaveEventCompleteCount   = nullptr;
  }

  void CompleteCommissions() { s_PendingFlags.fetch_or(kFlagCommissions, std::memory_order_release); }

  void CompleteDailyTasks() { s_PendingFlags.fetch_or(kFlagDailyTasks, std::memory_order_release); }
}  // namespace Features::Economy::DailyTasks
