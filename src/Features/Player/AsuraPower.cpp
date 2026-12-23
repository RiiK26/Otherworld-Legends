/*
 * AsuraPower.cpp — Otherworld Legends
 *
 * Manages Power of Asura points (Archive/PlayerArchive.AsuraPowerPointMax, max 50,000)
 * and extra loadout schemes (ArchiveUtility.SetAsuraPowerConfigUnlockSchemeCount, 9 total).
 *
 * Reads _exAsuraPowerPointMax directly for zero-overhead ImGui display, and queues all
 * writes on Unity's main thread via Hooks::QueueMainThread so Archive/PlayerArchive
 * persists directly to CryptoPrefs without adding a new UnityEngine.Time hook.
 */

#include "AsuraPower.hpp"
#include "../../Modules/Hooks/Hooks.hpp"                     // IWYU pragma: keep
#include "../../Modules/Hooks/Offsets.hpp"
#include "../../Modules/Il2CppResolver/IL2CPP_Resolver.hpp"  // IWYU pragma: keep

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>

namespace Features::Player::AsuraPower
{
  namespace
  {
    constexpr int32_t kMaxExtraSchemes                         = 6;  // 3 default + 6 unlockable = 9 schemes
    constexpr int32_t kTotalSchemes                            = 9;
    constexpr int32_t kPropertyCount                           = 6;  // HP, Shield, MoveSpd, Dmg, Crit, AtkSpd

    Unity::il2cppClass* s_PlayerArchiveClass                   = nullptr;
    Unity::il2cppClass* s_EncryptValueClass                    = nullptr;
    Unity::il2cppClass* s_ArchiveUtilityClass                  = nullptr;
    Unity::il2cppClass* s_AsuraPowerUIClass                    = nullptr;
    Unity::il2cppClass* s_UnityObjectClass                     = nullptr;

    Unity::il2cppMethodInfo* s_SetAsuraPointMaxMethod          = nullptr;
    Unity::il2cppMethodInfo* s_SetAsuraSoulStoneMethod         = nullptr;
    Unity::il2cppMethodInfo* s_GetAsuraPointInvestMethod       = nullptr;
    Unity::il2cppMethodInfo* s_GetUnlockSchemeCountMethod      = nullptr;
    Unity::il2cppMethodInfo* s_SetUnlockSchemeCountMethod      = nullptr;
    Unity::il2cppMethodInfo* s_ResetBottomBarMethod            = nullptr;
    Unity::il2cppMethodInfo* s_RefreshTagStateMethod           = nullptr;

    int s_OffExSoulStone                                       = -1;
    int s_OffExAsuraPowerPointMax                              = -1;
    int s_OffIsCheated                                         = -1;
    int s_OffUnityCachedPtr                                    = -1;

    std::chrono::steady_clock::time_point s_LastResolveAttempt = {};

    std::atomic<int32_t> s_PendingSetPoints{-1};
    std::atomic<bool>    s_PendingUnlockSchemes{false};

    bool IsValidPtr(const void* p) { return p && reinterpret_cast<uintptr_t>(p) >= 0x10000; }

    bool IsUnityObjectAlive(const void* obj)
    {
      if (!IsValidPtr(obj))
        return false;
      if (s_OffUnityCachedPtr < 0)
        return true;
      void* nativePtr = *reinterpret_cast<void* const*>(reinterpret_cast<uintptr_t>(obj) + s_OffUnityCachedPtr);
      return IsValidPtr(nativePtr);
    }

    bool IsValidEncryptValue(void* ev, void* expectedClass)
    {
      if (!IsValidPtr(ev) || !expectedClass)
        return false;
      if (*reinterpret_cast<void**>(ev) != expectedClass)
        return false;

      const auto    base = reinterpret_cast<uintptr_t>(ev);
      const int32_t val  = *reinterpret_cast<const int32_t*>(base + Offsets::EncryptValue_value);
      const int32_t enc  = *reinterpret_cast<const int32_t*>(base + Offsets::EncryptValue_encrypted);
      const int32_t key  = *reinterpret_cast<const int32_t*>(base + Offsets::EncryptValue_key);
      return val == (enc ^ key);
    }

    void EnsureReadResolved(bool throttled)
    {
      if (s_PlayerArchiveClass && s_EncryptValueClass && s_OffExAsuraPowerPointMax >= 0)
        return;

      if (throttled) {
        auto now = std::chrono::steady_clock::now();
        if (now - s_LastResolveAttempt < std::chrono::seconds(1))
          return;
        s_LastResolveAttempt = now;
      }

      if (!s_EncryptValueClass)
        s_EncryptValueClass = IL2CPP::Class::Find("EncryptValue");

      if (!s_PlayerArchiveClass)
        s_PlayerArchiveClass = IL2CPP::Class::Find("Archive/PlayerArchive");

      if (s_PlayerArchiveClass) {
        if (s_OffExSoulStone < 0) {
          const int off    = IL2CPP::Class::Utils::GetFieldOffset(s_PlayerArchiveClass, "_exSoulStoneCount");
          s_OffExSoulStone = (off >= 0) ? off : Offsets::PlayerArchive_exSoulStone;
        }
        if (s_OffExAsuraPowerPointMax < 0) {
          const int off = IL2CPP::Class::Utils::GetFieldOffset(s_PlayerArchiveClass, "_exAsuraPowerPointMax");
          s_OffExAsuraPowerPointMax = (off >= 0) ? off : Offsets::PlayerArchive_exAsuraPowerPointMax;
        }
        if (s_OffIsCheated < 0) {
          const int off  = IL2CPP::Class::Utils::GetFieldOffset(s_PlayerArchiveClass, "isCheated");
          s_OffIsCheated = (off >= 0) ? off : Offsets::PlayerArchive_isCheated;
        }
      }
    }

    void EnsureWriteResolved()
    {
      EnsureReadResolved(false);

      if (!s_ArchiveUtilityClass)
        s_ArchiveUtilityClass = IL2CPP::Class::Find("ArchiveUtility");
      if (!s_AsuraPowerUIClass)
        s_AsuraPowerUIClass = IL2CPP::Class::Find("AsuraPowerUI");
      if (!s_UnityObjectClass)
        s_UnityObjectClass = IL2CPP::Class::Find("UnityEngine.Object");

      if (s_PlayerArchiveClass) {
        if (!s_SetAsuraPointMaxMethod) {
          s_SetAsuraPointMaxMethod =
            IL2CPP::Class::Utils::GetMethodInfo(s_PlayerArchiveClass, "set_AsuraPowerPointMax", 1);
        }
        if (!s_SetAsuraSoulStoneMethod) {
          s_SetAsuraSoulStoneMethod =
            IL2CPP::Class::Utils::GetMethodInfo(s_PlayerArchiveClass, "set_AsuraPowerPointSoulStoneCount", 1);
        }
      }

      if (s_ArchiveUtilityClass) {
        if (!s_GetAsuraPointInvestMethod) {
          s_GetAsuraPointInvestMethod =
            IL2CPP::Class::Utils::GetMethodInfo(s_ArchiveUtilityClass, "GetAsuraPowerPointInvest", 2);
        }
        if (!s_GetUnlockSchemeCountMethod) {
          s_GetUnlockSchemeCountMethod =
            IL2CPP::Class::Utils::GetMethodInfo(s_ArchiveUtilityClass, "GetAsuraPowerConfigUnlockSchemeCount", 0);
        }
        if (!s_SetUnlockSchemeCountMethod) {
          s_SetUnlockSchemeCountMethod =
            IL2CPP::Class::Utils::GetMethodInfo(s_ArchiveUtilityClass, "SetAsuraPowerConfigUnlockSchemeCount", 1);
        }
      }

      if (s_AsuraPowerUIClass) {
        if (!s_ResetBottomBarMethod)
          s_ResetBottomBarMethod = IL2CPP::Class::Utils::GetMethodInfo(s_AsuraPowerUIClass, "ResetBottomBar", 0);
        if (!s_RefreshTagStateMethod)
          s_RefreshTagStateMethod = IL2CPP::Class::Utils::GetMethodInfo(s_AsuraPowerUIClass, "RefreshTagState", 0);
      }

      if (s_UnityObjectClass && s_OffUnityCachedPtr < 0)
        s_OffUnityCachedPtr = IL2CPP::Class::Utils::GetFieldOffset(s_UnityObjectClass, "m_CachedPtr");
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

    void ClearCheatedFlag()
    {
      if (!s_PlayerArchiveClass || s_OffIsCheated < 0)
        return;

      void* staticFields =
        *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(s_PlayerArchiveClass) + Offsets::Class_staticFields);
      if (!IsValidPtr(staticFields))
        return;

      bool* cheatedPtr = reinterpret_cast<bool*>(reinterpret_cast<uintptr_t>(staticFields) + s_OffIsCheated);
      if (*cheatedPtr)
        *cheatedPtr = false;
    }

    int32_t ComputeMaxInvestedAcrossSchemes()
    {
      if (!s_GetAsuraPointInvestMethod)
        return 0;

      int32_t maxInvested = 0;
      for (int32_t page = 1; page <= kTotalSchemes; ++page) {
        int32_t pageSum = 0;
        for (int32_t propIdx = 0; propIdx < kPropertyCount; ++propIdx) {
          int32_t idx       = propIdx;
          int32_t p         = page;
          void*   params[2] = {&idx, &p};
          int32_t invested  = InvokeIntStatic(s_GetAsuraPointInvestMethod, params);
          if (invested > 0)
            pageSum += invested;
        }
        if (pageSum > maxInvested)
          maxInvested = pageSum;
      }
      return maxInvested;
    }

    void RunMainThreadTasks()
    {
      const int32_t targetPoints      = s_PendingSetPoints.exchange(-1, std::memory_order_acq_rel);
      const bool    wantUnlockSchemes = s_PendingUnlockSchemes.exchange(false, std::memory_order_acq_rel);

      if (targetPoints < 0 && !wantUnlockSchemes)
        return;

      EnsureWriteResolved();
      ClearCheatedFlag();

      if (targetPoints >= 0 && s_SetAsuraPointMaxMethod) {
        const int32_t minSafe             = std::min(ComputeMaxInvestedAcrossSchemes(), kMaxPoints);
        int32_t       finalVal            = std::clamp(targetPoints, minSafe, kMaxPoints);

        void*                setParams[1] = {&finalVal};
        Unity::il2cppObject* exc          = nullptr;
        IL2CPP::Class::Utils::RuntimeInvoke(s_SetAsuraPointMaxMethod, nullptr, setParams, &exc);

        if (!exc && finalVal >= kMaxPoints) {
          if (s_SetAsuraSoulStoneMethod) {
            int32_t              zero           = 0;
            void*                stoneParams[1] = {&zero};
            Unity::il2cppObject* stoneExc       = nullptr;
            IL2CPP::Class::Utils::RuntimeInvoke(s_SetAsuraSoulStoneMethod, nullptr, stoneParams, &stoneExc);
          }

          if (s_AsuraPowerUIClass && s_ResetBottomBarMethod) {
            void* ui = IL2CPP::Class::Utils::GetStaticField(s_AsuraPowerUIClass, "singleton");
            if (IsUnityObjectAlive(ui)) {
              Unity::il2cppObject* uiExc = nullptr;
              IL2CPP::Class::Utils::RuntimeInvoke(s_ResetBottomBarMethod, ui, nullptr, &uiExc);
            }
          }
        }
      }

      if (wantUnlockSchemes && s_SetUnlockSchemeCountMethod) {
        const int32_t curSchemes = s_GetUnlockSchemeCountMethod ? InvokeIntStatic(s_GetUnlockSchemeCountMethod) : -1;
        if (curSchemes < kMaxExtraSchemes) {
          int32_t              maxExtra     = kMaxExtraSchemes;
          void*                setParams[1] = {&maxExtra};
          Unity::il2cppObject* exc          = nullptr;
          IL2CPP::Class::Utils::RuntimeInvoke(s_SetUnlockSchemeCountMethod, nullptr, setParams, &exc);
        }

        if (s_AsuraPowerUIClass && s_RefreshTagStateMethod) {
          void* ui = IL2CPP::Class::Utils::GetStaticField(s_AsuraPowerUIClass, "singleton");
          if (IsUnityObjectAlive(ui)) {
            Unity::il2cppObject* uiExc = nullptr;
            IL2CPP::Class::Utils::RuntimeInvoke(s_RefreshTagStateMethod, ui, nullptr, &uiExc);
          }
        }
      }

      ClearCheatedFlag();
    }
  }  // namespace

  void Initialize()
  {
    s_PlayerArchiveClass         = nullptr;
    s_EncryptValueClass          = nullptr;
    s_ArchiveUtilityClass        = nullptr;
    s_AsuraPowerUIClass          = nullptr;
    s_UnityObjectClass           = nullptr;

    s_SetAsuraPointMaxMethod     = nullptr;
    s_SetAsuraSoulStoneMethod    = nullptr;
    s_GetAsuraPointInvestMethod  = nullptr;
    s_GetUnlockSchemeCountMethod = nullptr;
    s_SetUnlockSchemeCountMethod = nullptr;
    s_ResetBottomBarMethod       = nullptr;
    s_RefreshTagStateMethod      = nullptr;

    s_OffExSoulStone             = -1;
    s_OffExAsuraPowerPointMax    = -1;
    s_OffIsCheated               = -1;
    s_OffUnityCachedPtr          = -1;
    s_LastResolveAttempt         = {};

    s_PendingSetPoints.store(-1, std::memory_order_relaxed);
    s_PendingUnlockSchemes.store(false, std::memory_order_relaxed);
  }

  void Uninitialize()
  {
    s_PendingSetPoints.store(-1, std::memory_order_relaxed);
    s_PendingUnlockSchemes.store(false, std::memory_order_relaxed);
  }

  int32_t GetPoints()
  {
    EnsureReadResolved(true);
    if (!s_PlayerArchiveClass || !s_EncryptValueClass || s_OffExSoulStone < 0 || s_OffExAsuraPowerPointMax < 0)
      return -1;

    void* staticFields =
      *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(s_PlayerArchiveClass) + Offsets::Class_staticFields);
    if (!IsValidPtr(staticFields))
      return -1;

    void* soulStone = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(staticFields) + s_OffExSoulStone);
    if (!IsValidPtr(soulStone))
      return -1;

    void* asuraEv = *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(staticFields) + s_OffExAsuraPowerPointMax);
    if (!IsValidEncryptValue(asuraEv, s_EncryptValueClass))
      return -1;

    return *reinterpret_cast<const int32_t*>(reinterpret_cast<uintptr_t>(asuraEv) + Offsets::EncryptValue_value);
  }

  void SetPoints(int32_t points)
  {
    const int32_t clamped = std::clamp(points, 0, kMaxPoints);
    s_PendingSetPoints.store(clamped, std::memory_order_release);
    Hooks::QueueMainThread(&RunMainThreadTasks);
  }

  void AddPoints(int32_t delta)
  {
    const int32_t current = GetPoints();
    if (current < 0)
      return;

    const int64_t next = std::clamp(
      static_cast<int64_t>(current) + static_cast<int64_t>(delta), int64_t{0}, static_cast<int64_t>(kMaxPoints)
    );
    SetPoints(static_cast<int32_t>(next));
  }

  void MaxPoints() { SetPoints(kMaxPoints); }

  void UnlockAllSchemes()
  {
    s_PendingUnlockSchemes.store(true, std::memory_order_release);
    Hooks::QueueMainThread(&RunMainThreadTasks);
  }
}  // namespace Features::Player::AsuraPower
