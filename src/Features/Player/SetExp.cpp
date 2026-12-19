#include "SetExp.hpp"
#include "../../Modules/Hooks/Hooks.hpp"                     // IWYU pragma: keep
#include "../../Modules/Il2CppResolver/IL2CPP_Resolver.hpp"  // IWYU pragma: keep
#include "../../Modules/Menu/Menu.hpp"

#include <atomic>
#include <chrono>
#include <cstdint>

namespace Features::Player::SetExp
{
  namespace
  {
    constexpr int kMaxSupportedLevel = 30;  // current max level, update it whenever max level increased

    Unity::il2cppClass*      s_AdventureLevelArchiveClass  = nullptr;
    Unity::il2cppClass*      s_AdventureLevelCfgUtilsClass = nullptr;
    Unity::il2cppMethodInfo* s_GetCurrentLevelMethod       = nullptr;
    Unity::il2cppMethodInfo* s_GetCurrentExpMethod         = nullptr;
    Unity::il2cppMethodInfo* s_GetToAddExpMethod           = nullptr;
    Unity::il2cppMethodInfo* s_GetFixNeedExpMethod         = nullptr;
    Unity::il2cppMethodInfo* s_GetMaxLevelMethod           = nullptr;
    Unity::il2cppMethodInfo* s_AddExpMethod                = nullptr;
    Unity::il2cppMethodInfo* s_InvokeChangeEventMethod     = nullptr;

    std::chrono::steady_clock::time_point s_LastResolveAttempt{};

    std::atomic<int>  s_PendingAddExp{0};
    std::atomic<bool> s_HasPendingAddExp{false};

    std::atomic<int> s_CachedLevel{-1};
    std::atomic<int> s_CachedMaxLevel{30};
    std::atomic<int> s_CachedExp{-1};
    std::atomic<int> s_CachedPendingExp{0};
    std::atomic<int> s_CachedExpToNext{-1};
    std::atomic<int> s_CachedExpToMax{-1};

    int   s_NeedExpTable[kMaxSupportedLevel + 1]{};
    bool  s_NeedExpTableReady = false;
    int   s_LastLv            = -1;
    int   s_LastExp           = -1;
    int   s_LastToAddExp      = -1;
    float s_LastRefreshTime   = -1.0f;

    using GetTime_t           = float(__fastcall*)(const void* method);
    GetTime_t oGetTime        = nullptr;

    bool EnsureResolved(bool throttled)
    {
      if (
        s_AdventureLevelArchiveClass && s_GetCurrentLevelMethod && s_GetCurrentExpMethod && s_GetToAddExpMethod
        && s_GetFixNeedExpMethod && s_AddExpMethod && s_InvokeChangeEventMethod
      ) {
        return true;
      }

      if (throttled) {
        auto now = std::chrono::steady_clock::now();
        if (now - s_LastResolveAttempt < std::chrono::seconds(2))
          return s_AdventureLevelArchiveClass != nullptr;
        s_LastResolveAttempt = now;
      }

      if (!s_AdventureLevelArchiveClass)
        s_AdventureLevelArchiveClass = IL2CPP::Class::Find("AdventureLevelArchive");
      if (!s_AdventureLevelCfgUtilsClass)
        s_AdventureLevelCfgUtilsClass = IL2CPP::Class::Find("AnyTable/AdventureLevelCfgUtils");

      if (!s_AdventureLevelArchiveClass)
        return false;

      if (!s_GetCurrentLevelMethod)
        s_GetCurrentLevelMethod =
          IL2CPP::Class::Utils::GetMethodInfo(s_AdventureLevelArchiveClass, "get_CurrentLevel", 0);
      if (!s_GetCurrentExpMethod)
        s_GetCurrentExpMethod = IL2CPP::Class::Utils::GetMethodInfo(s_AdventureLevelArchiveClass, "get_CurrentExp", 0);
      if (!s_GetToAddExpMethod)
        s_GetToAddExpMethod = IL2CPP::Class::Utils::GetMethodInfo(s_AdventureLevelArchiveClass, "get_ToAddExp", 0);
      if (!s_GetFixNeedExpMethod)
        s_GetFixNeedExpMethod = IL2CPP::Class::Utils::GetMethodInfo(s_AdventureLevelArchiveClass, "GetFixNeedExp", 1);
      if (!s_AddExpMethod)
        s_AddExpMethod = IL2CPP::Class::Utils::GetMethodInfo(s_AdventureLevelArchiveClass, "AddExp", 1);
      if (!s_InvokeChangeEventMethod) {
        s_InvokeChangeEventMethod =
          IL2CPP::Class::Utils::GetMethodInfo(s_AdventureLevelArchiveClass, "SafeInvokeViewArchiveChangeEvent", 0);
      }
      if (s_AdventureLevelCfgUtilsClass && !s_GetMaxLevelMethod)
        s_GetMaxLevelMethod = IL2CPP::Class::Utils::GetMethodInfo(s_AdventureLevelCfgUtilsClass, "GetMaxLevel", 0);

      return true;
    }

    int InvokeIntMethod(Unity::il2cppMethodInfo* method, void** params = nullptr)
    {
      if (!method)
        return -1;
      Unity::il2cppObject* exc = nullptr;
      Unity::il2cppObject* res = IL2CPP::Class::Utils::RuntimeInvoke(method, nullptr, params, &exc);
      if (exc || !res)
        return -1;
      return *reinterpret_cast<const int32_t*>(reinterpret_cast<uintptr_t>(res) + sizeof(Unity::il2cppObject));
    }

    void InvokeVoidIntMethod(Unity::il2cppMethodInfo* method, int value)
    {
      if (!method)
        return;
      void*                params[1] = {&value};
      Unity::il2cppObject* exc       = nullptr;
      IL2CPP::Class::Utils::RuntimeInvoke(method, nullptr, params, &exc);
    }

    void InvokeVoidMethod(Unity::il2cppMethodInfo* method)
    {
      if (!method)
        return;
      Unity::il2cppObject* exc = nullptr;
      IL2CPP::Class::Utils::RuntimeInvoke(method, nullptr, nullptr, &exc);
    }

    void EnsureNeedExpTableLoaded(int maxLv)
    {
      if (s_NeedExpTableReady || !s_GetFixNeedExpMethod)
        return;

      if (maxLv > kMaxSupportedLevel)
        maxLv = kMaxSupportedLevel;

      for (int stepLv = 1; stepLv <= maxLv; ++stepLv) {
        void* stepArgs[1] = {&stepLv};
        int   need        = InvokeIntMethod(s_GetFixNeedExpMethod, stepArgs);
        if (need < 0)
          return;
        s_NeedExpTable[stepLv] = need;
      }
      s_NeedExpTableReady = true;
    }

    void RefreshCachedStats()
    {
      int maxLv = s_CachedMaxLevel.load(std::memory_order_relaxed);
      if (!s_NeedExpTableReady && s_GetMaxLevelMethod) {
        int resolvedMax = InvokeIntMethod(s_GetMaxLevelMethod);
        if (resolvedMax > 0 && resolvedMax <= kMaxSupportedLevel) {
          maxLv = resolvedMax;
          s_CachedMaxLevel.store(maxLv, std::memory_order_relaxed);
        }
      }

      EnsureNeedExpTableLoaded(maxLv);

      int lv       = InvokeIntMethod(s_GetCurrentLevelMethod);
      int exp      = InvokeIntMethod(s_GetCurrentExpMethod);
      int toAddExp = InvokeIntMethod(s_GetToAddExpMethod);
      if (toAddExp < 0)
        toAddExp = 0;

      if (lv == s_LastLv && exp == s_LastExp && toAddExp == s_LastToAddExp)
        return;

      s_LastLv       = lv;
      s_LastExp      = exp;
      s_LastToAddExp = toAddExp;

      if (lv >= 0)
        s_CachedLevel.store(lv, std::memory_order_relaxed);
      if (exp >= 0)
        s_CachedExp.store(exp, std::memory_order_relaxed);
      s_CachedPendingExp.store(toAddExp, std::memory_order_relaxed);

      if (lv < 0 || exp < 0 || !s_NeedExpTableReady)
        return;

      if (lv >= maxLv) {
        s_CachedExpToNext.store(0, std::memory_order_relaxed);
        s_CachedExpToMax.store(0, std::memory_order_relaxed);
        return;
      }

      int nextNeed     = (lv + 1 <= maxLv) ? s_NeedExpTable[lv + 1] : 0;
      int remainToNext = (nextNeed > exp) ? (nextNeed - exp) : 0;
      s_CachedExpToNext.store(remainToNext, std::memory_order_relaxed);

      int remainToMax = -(exp + toAddExp);
      for (int stepLv = lv + 1; stepLv <= maxLv; ++stepLv) {
        remainToMax += s_NeedExpTable[stepLv];
      }
      if (remainToMax < 0)
        remainToMax = 0;
      s_CachedExpToMax.store(remainToMax, std::memory_order_relaxed);
    }

    float __fastcall hkGetTime(const void* method)
    {
      float currentTime = oGetTime ? oGetTime(method) : 0.0f;
      bool  dirty       = false;

      if (
        s_HasPendingAddExp.load(std::memory_order_relaxed)
        && s_HasPendingAddExp.exchange(false, std::memory_order_acq_rel)
      ) {
        int pending = s_PendingAddExp.exchange(0, std::memory_order_acq_rel);
        if (pending > 0 && EnsureResolved(false) && s_AddExpMethod) {
          // Only add to ToAddExp so Chronicles of Adventures animates the progress bar & unlocks rewards cleanly.
          InvokeVoidIntMethod(s_AddExpMethod, pending);
          InvokeVoidMethod(s_InvokeChangeEventMethod);
          dirty = true;
        }
      }

      if (dirty) {
        if (EnsureResolved(false)) {
          RefreshCachedStats();
          s_LastRefreshTime = currentTime;
        }
      }
      else if (Menu::Config.bMenuOpen || s_CachedLevel.load(std::memory_order_relaxed) < 0) {
        if (s_LastRefreshTime < 0.0f || currentTime < s_LastRefreshTime || (currentTime - s_LastRefreshTime) >= 0.5f) {
          s_LastRefreshTime = currentTime;
          if (EnsureResolved(true))
            RefreshCachedStats();
        }
      }

      return currentTime;
    }
  }  // namespace

  void Initialize()
  {
    s_AdventureLevelArchiveClass  = nullptr;
    s_AdventureLevelCfgUtilsClass = nullptr;
    s_GetCurrentLevelMethod       = nullptr;
    s_GetCurrentExpMethod         = nullptr;
    s_GetToAddExpMethod           = nullptr;
    s_GetFixNeedExpMethod         = nullptr;
    s_GetMaxLevelMethod           = nullptr;
    s_AddExpMethod                = nullptr;
    s_InvokeChangeEventMethod     = nullptr;

    s_NeedExpTableReady           = false;
    s_LastLv                      = -1;
    s_LastExp                     = -1;
    s_LastToAddExp                = -1;
    s_LastRefreshTime             = -1.0f;

    s_PendingAddExp.store(0, std::memory_order_relaxed);
    s_HasPendingAddExp.store(false, std::memory_order_relaxed);

    s_CachedLevel.store(-1, std::memory_order_relaxed);
    s_CachedMaxLevel.store(30, std::memory_order_relaxed);
    s_CachedExp.store(-1, std::memory_order_relaxed);
    s_CachedPendingExp.store(0, std::memory_order_relaxed);
    s_CachedExpToNext.store(-1, std::memory_order_relaxed);
    s_CachedExpToMax.store(-1, std::memory_order_relaxed);

    EnsureResolved(false);

    if (void* target = IL2CPP::ResolveUnityMethod("UnityEngine.Time", "get_time", 0)) {
      if (MH_CreateHook(target, reinterpret_cast<LPVOID>(hkGetTime), reinterpret_cast<LPVOID*>(&oGetTime)) == MH_OK) {
        MH_EnableHook(target);
      }
    }
  }

  void Uninitialize()
  {
    s_HasPendingAddExp.store(false, std::memory_order_relaxed);
    s_PendingAddExp.store(0, std::memory_order_relaxed);
    s_AdventureLevelArchiveClass  = nullptr;
    s_AdventureLevelCfgUtilsClass = nullptr;
    s_GetCurrentLevelMethod       = nullptr;
    s_GetCurrentExpMethod         = nullptr;
    s_GetToAddExpMethod           = nullptr;
    s_GetFixNeedExpMethod         = nullptr;
    s_GetMaxLevelMethod           = nullptr;
    s_AddExpMethod                = nullptr;
    s_InvokeChangeEventMethod     = nullptr;
    s_NeedExpTableReady           = false;
  }

  int GetLevel() { return s_CachedLevel.load(std::memory_order_relaxed); }

  int GetMaxLevel() { return s_CachedMaxLevel.load(std::memory_order_relaxed); }

  int GetExp() { return s_CachedExp.load(std::memory_order_relaxed); }

  int GetPendingExp() { return s_CachedPendingExp.load(std::memory_order_relaxed); }

  int GetExpToNextLevel() { return s_CachedExpToNext.load(std::memory_order_relaxed); }

  int GetExpToMaxLevel() { return s_CachedExpToMax.load(std::memory_order_relaxed); }

  void AddExp(int amount)
  {
    if (amount <= 0)
      return;
    s_PendingAddExp.fetch_add(amount, std::memory_order_acq_rel);
    s_HasPendingAddExp.store(true, std::memory_order_release);
  }

}  // namespace Features::Player::SetExp
