/*
 * Currency.cpp — Otherworld Legends
 *
 * Per-currency manipulation for Soul Stones, Sapphires (Blue Stones), Rubies (Red Stones),
 * Weapon Enhancer Tickets, Resurrection Cards, Fertilizer, Trial Tickets, and
 * _resourceDic-backed currencies (Universal Hero Fragments, Skin Fragments, Pet Food,
 * Pet Toys, Mirage Pass Keys, Purification Solution, Gacha Coins, Season Coins).
 */

#include "Currency.hpp"
#include "../../Modules/Hooks/Hooks.hpp"                     // IWYU pragma: keep
#include "../../Modules/Hooks/Offsets.hpp"
#include "../../Modules/Il2CppResolver/IL2CPP_Resolver.hpp"  // IWYU pragma: keep
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <vector>

namespace Features
{
  namespace Currency
  {
    static constexpr size_t kCurrencyCount = static_cast<size_t>(CurrencyType::Count);

    struct CurrencySpec
    {
      bool           isResourceDic;
      int            fieldOffset;
      int            resourceTag;
      const char*    key;
      const wchar_t* wideKey;
      int            wideLen;
    };

    static constexpr CurrencySpec kCurrencySpecs[kCurrencyCount] = {
      {false, Offsets::PlayerArchive_exSoulStone,           0,                                         nullptr,                              nullptr,                   0 },
      {false, Offsets::PlayerArchive_exBlueStone,           0,                                         nullptr,                              nullptr,                   0 },
      {false, Offsets::PlayerArchive_exRedStone,            0,                                         nullptr,                              nullptr,                   0 },
      {false, Offsets::PlayerArchive_exWeaponUpgradeTicket, 0,                                         nullptr,                              nullptr,                   0 },
      {false, Offsets::PlayerArchive_exRebornCard,          0,                                         nullptr,                              nullptr,                   0 },
      {false, Offsets::PlayerArchive_fertilizer,            0,                                         nullptr,                              nullptr,                   0 },
      {false, Offsets::PlayerArchive_exProbationTicket,     0,                                         nullptr,                              nullptr,                   0 },
      {true,  0,                                            Offsets::ResourceTag::ExchangeablePieces,  "HP_HeroCommonPiece",                 L"HP_HeroCommonPiece",     18},
      {true,  0,                                            Offsets::ResourceTag::ExchangeablePieces,  "SkinPiecesCount",                    L"SkinPiecesCount",        15},
      {true,  0,                                            Offsets::ResourceTag::PetParadise,         "PP_FoodCount",                       L"PP_FoodCount",           12},
      {true,  0,                                            Offsets::ResourceTag::PetParadise,         "PP_ToyCount",                        L"PP_ToyCount",            11},
      {true,  0,                                            Offsets::ResourceTag::BattlePass,          "BattlePassLevelKey",                 L"BattlePassLevelKey",     18},
      {true,  0,                                            Offsets::ResourceTag::GameData,            "ESRIdentifyTicketCount",             L"ESRIdentifyTicketCount", 22},
      {true,  0,                                            Offsets::ResourceTag::ActivityIntegration, "GachaMachine202510_GachaCoinAmount",
       L"GachaMachine202510_GachaCoinAmount",                                                                                                                           34},
      {true,  0,                                            Offsets::ResourceTag::LimitedTimeMall,     "SeasonCoin",                         L"SeasonCoin",             10},
    };

    static_assert(sizeof(kCurrencySpecs) / sizeof(kCurrencySpecs[0]) == kCurrencyCount);

    static void*                    s_PlayerArchiveClass     = nullptr;
    static void*                    s_EncryptValueClass      = nullptr;
    static Unity::il2cppClass*      s_ArchiveUtilityClass    = nullptr;
    static Unity::il2cppMethodInfo* s_SetResourceCountMethod = nullptr;

    static std::atomic<bool>    s_HasPendingResource{false};
    static std::atomic<int32_t> s_PendingResourceAmounts[kCurrencyCount] = {-1, -1, -1, -1, -1, -1, -1, -1,
                                                                            -1, -1, -1, -1, -1, -1, -1};
    static bool                 s_MainThreadHookInstalled                = false;

    struct ResourceCacheSlot
    {
      void* outerEntries = nullptr;
      void* innerDic     = nullptr;
      void* innerEntries = nullptr;
      int   innerCount   = -1;
      void* encryptObj   = nullptr;
      bool  cachedMiss   = false;
    };

    static ResourceCacheSlot s_ResourceCache[kCurrencyCount] = {};

    typedef float(__fastcall* GetDeltaTime_t)(const void* method);
    static GetDeltaTime_t oGetDeltaTime = nullptr;

    // Helper: Safely check if a pointer is readable
    static bool IsValidPtr(const void* p) { return p && (uintptr_t) p >= 0x10000; }

    static int32_t ClampAmount(int64_t value)
    {
      if (value < 0)
        return 0;
      if (value > kMaxCurrencyValue)
        return kMaxCurrencyValue;
      return static_cast<int32_t>(value);
    }

    static void EnsureClassesResolved(bool throttled)
    {
      if (s_EncryptValueClass && s_PlayerArchiveClass && s_ArchiveUtilityClass && s_SetResourceCountMethod)
        return;

      if (throttled) {
        static int s_RetryCounter = 0;
        if ((++s_RetryCounter % 60) != 1)
          return;
      }

      if (!s_EncryptValueClass)
        s_EncryptValueClass = IL2CPP::Class::Find("EncryptValue");

      if (!s_PlayerArchiveClass) {
        s_PlayerArchiveClass = IL2CPP::Class::Find("Archive/PlayerArchive");
        if (!s_PlayerArchiveClass)
          s_PlayerArchiveClass = IL2CPP::Class::Find("Archive.PlayerArchive");
        if (!s_PlayerArchiveClass)
          s_PlayerArchiveClass = IL2CPP::Class::Find("PlayerArchive");
      }

      if (!s_ArchiveUtilityClass)
        s_ArchiveUtilityClass = IL2CPP::Class::Find("ArchiveUtility");

      if (s_ArchiveUtilityClass && !s_SetResourceCountMethod)
        s_SetResourceCountMethod = IL2CPP::Class::Utils::GetMethodInfo(s_ArchiveUtilityClass, "SetResourceCount", 4);
    }

    static bool IsValidEncryptValue(void* ev, void* expectedClass)
    {
      if (!IsValidPtr(ev) || !expectedClass)
        return false;
      if (*(void**) ev != expectedClass)
        return false;

      int32_t val = *(int32_t*) ((uintptr_t) ev + Offsets::EncryptValue_value);
      int32_t enc = *(int32_t*) ((uintptr_t) ev + Offsets::EncryptValue_encrypted);
      int32_t key = *(int32_t*) ((uintptr_t) ev + Offsets::EncryptValue_key);
      return val == (enc ^ key);
    }

    static void SetEncryptValue(void* encryptObj, int32_t newValue)
    {
      if (!IsValidPtr(encryptObj))
        return;

      int32_t val = *(int32_t*) ((uintptr_t) encryptObj + Offsets::EncryptValue_value);
      int32_t enc = *(int32_t*) ((uintptr_t) encryptObj + Offsets::EncryptValue_encrypted);
      int32_t key = *(int32_t*) ((uintptr_t) encryptObj + Offsets::EncryptValue_key);
      if (key != 0 && val == newValue && enc == (newValue ^ key))
        return;

      if (key == 0)
        key = 250;

      *(int32_t*) ((uintptr_t) encryptObj + Offsets::EncryptValue_value)     = newValue;
      *(int32_t*) ((uintptr_t) encryptObj + Offsets::EncryptValue_encrypted) = newValue ^ key;
      *(int32_t*) ((uintptr_t) encryptObj + Offsets::EncryptValue_key)       = key;
    }

    static inline void ClearCheatedFlag(void* staticFields)
    {
      bool* ptr = (bool*) ((uintptr_t) staticFields + Offsets::PlayerArchive_isCheated);
      if (*ptr != false)
        *ptr = false;
    }

    static bool EqualsIl2CppString(void* strObj, const wchar_t* target, int targetLen)
    {
      if (!IsValidPtr(strObj) || !target)
        return false;

      int            len   = *(int*) ((uintptr_t) strObj + Offsets::CLR::String_length);
      const wchar_t* chars = (const wchar_t*) ((uintptr_t) strObj + Offsets::CLR::String_chars);
      if (len != targetLen)
        return false;

      return memcmp(chars, target, static_cast<size_t>(len) * sizeof(wchar_t)) == 0;
    }

    static void*
    FindResourceDicEncryptValue(size_t idx, void* resourceDic, int tag, const wchar_t* wideKey, int wideLen)
    {
      if (!IsValidPtr(resourceDic) || !IsValidPtr(wideKey) || wideLen <= 0 || idx >= kCurrencyCount)
        return nullptr;

      void* outerEntries = *(void**) ((uintptr_t) resourceDic + Offsets::CLR::Dictionary_entries);
      if (!IsValidPtr(outerEntries))
        return nullptr;

      ResourceCacheSlot& slot = s_ResourceCache[idx];
      if (slot.outerEntries == outerEntries && IsValidPtr(slot.innerDic)) {
        void* curInnerEntries = *(void**) ((uintptr_t) slot.innerDic + Offsets::CLR::Dictionary_entries);
        int   curInnerCount   = *(int*) ((uintptr_t) slot.innerDic + Offsets::CLR::Dictionary_count);
        if (curInnerEntries == slot.innerEntries && curInnerCount == slot.innerCount) {
          if (slot.encryptObj) {
            if (IsValidPtr(slot.encryptObj) && *(void**) slot.encryptObj == s_EncryptValueClass)
              return slot.encryptObj;
          }
          else if (slot.cachedMiss) {
            return nullptr;
          }
        }
      }

      int outerLen = *(int*) ((uintptr_t) outerEntries + Offsets::CLR::Entries_length);
      for (int i = 0; i < outerLen; ++i) {
        uintptr_t entry = (uintptr_t) outerEntries + Offsets::CLR::Entries_data + (i * Offsets::CLR::Entry_stride);
        if (*(int*) (entry + Offsets::CLR::Entry_hashCode) < 0)
          continue;

        if (*(int*) (entry + Offsets::CLR::Entry_key) != tag)
          continue;

        void* innerDic = *(void**) (entry + Offsets::CLR::Entry_value);
        if (!IsValidPtr(innerDic))
          break;

        void* innerEntries = *(void**) ((uintptr_t) innerDic + Offsets::CLR::Dictionary_entries);
        if (!IsValidPtr(innerEntries))
          break;

        int innerCount = *(int*) ((uintptr_t) innerDic + Offsets::CLR::Dictionary_count);
        int innerLen   = *(int*) ((uintptr_t) innerEntries + Offsets::CLR::Entries_length);
        for (int j = 0; j < innerLen; ++j) {
          uintptr_t innerEntry =
            (uintptr_t) innerEntries + Offsets::CLR::Entries_data + (j * Offsets::CLR::Entry_stride);
          if (*(int*) (innerEntry + Offsets::CLR::Entry_hashCode) < 0)
            continue;

          void* keyStr = *(void**) (innerEntry + Offsets::CLR::Entry_key);
          if (!EqualsIl2CppString(keyStr, wideKey, wideLen))
            continue;

          void* ev          = *(void**) (innerEntry + Offsets::CLR::Entry_value);
          void* validEv     = IsValidEncryptValue(ev, s_EncryptValueClass) ? ev : nullptr;
          slot.outerEntries = outerEntries;
          slot.innerDic     = innerDic;
          slot.innerEntries = innerEntries;
          slot.innerCount   = innerCount;
          slot.encryptObj   = validEv;
          slot.cachedMiss   = (validEv == nullptr);
          return validEv;
        }

        slot.outerEntries = outerEntries;
        slot.innerDic     = innerDic;
        slot.innerEntries = innerEntries;
        slot.innerCount   = innerCount;
        slot.encryptObj   = nullptr;
        slot.cachedMiss   = true;
        break;
      }

      return nullptr;
    }

    static void* GetPlayerArchiveStaticFields(bool throttled)
    {
      if (!s_PlayerArchiveClass || !s_EncryptValueClass)
        EnsureClassesResolved(throttled);
      if (!s_PlayerArchiveClass || !s_EncryptValueClass)
        return nullptr;

      void* staticFields = *(void**) ((uintptr_t) s_PlayerArchiveClass + Offsets::Class_staticFields);
      if (!IsValidPtr(staticFields))
        return nullptr;

      void* soulStone = *(void**) ((uintptr_t) staticFields + Offsets::PlayerArchive_exSoulStone);
      if (!IsValidPtr(soulStone))
        return nullptr;

      return staticFields;
    }

    static float __fastcall hkGetDeltaTime(const void* method)
    {
      if (
        s_HasPendingResource.load(std::memory_order_relaxed)
        && s_HasPendingResource.exchange(false, std::memory_order_acq_rel)
      ) {
        EnsureClassesResolved(false);
        void* staticFields = GetPlayerArchiveStaticFields(false);
        if (staticFields && s_SetResourceCountMethod) {
          void* resourceDic = *(void**) ((uintptr_t) staticFields + Offsets::PlayerArchive_resourceDic);
          if (IsValidPtr(resourceDic)) {
            ClearCheatedFlag(staticFields);

            for (size_t i = 0; i < kCurrencyCount; ++i) {
              int32_t pending = s_PendingResourceAmounts[i].exchange(-1, std::memory_order_acq_rel);
              if (pending < 0 || !kCurrencySpecs[i].isResourceDic)
                continue;

              Unity::System_String* keyStr = IL2CPP::String::New(kCurrencySpecs[i].key);
              if (!keyStr)
                continue;

              int32_t              tagVal    = kCurrencySpecs[i].resourceTag;
              int32_t              countVal  = pending;
              void*                params[4] = {resourceDic, &tagVal, keyStr, &countVal};
              Unity::il2cppObject* exc       = nullptr;
              IL2CPP::Class::Utils::RuntimeInvoke(s_SetResourceCountMethod, nullptr, params, &exc);
              s_ResourceCache[i] = {};
            }

            ClearCheatedFlag(staticFields);
          }
        }
      }

      return oGetDeltaTime ? oGetDeltaTime(method) : 0.0f;
    }

    struct MemRegion
    {
      uintptr_t start;
      uintptr_t end;
    };

    static bool IsPtrInRegions(const std::vector<MemRegion>& regions, uintptr_t ptr)
    {
      if (ptr < 0x10000)
        return false;
      for (const auto& r : regions) {
        if (ptr >= r.start && ptr < r.end)
          return true;
      }
      return false;
    }

    static void FallbackPatchSingleField(int fieldOffset, int32_t amount)
    {
      if (!s_EncryptValueClass)
        return;

      SYSTEM_INFO sysInfo;
      GetSystemInfo(&sysInfo);
      uint8_t*               addr    = (uint8_t*) sysInfo.lpMinimumApplicationAddress;
      uint8_t*               maxAddr = (uint8_t*) 0x7FFFFFFFFFFF;
      std::vector<MemRegion> regions;
      regions.reserve(4096);

      while (addr < maxAddr) {
        MEMORY_BASIC_INFORMATION mbi;
        if (!VirtualQuery(addr, &mbi, sizeof(mbi))) {
          addr += 0x1000;
          continue;
        }

        if (mbi.State == MEM_COMMIT && (mbi.Protect == PAGE_READWRITE || mbi.Protect == PAGE_EXECUTE_READWRITE)) {
          regions.push_back({(uintptr_t) mbi.BaseAddress, (uintptr_t) mbi.BaseAddress + mbi.RegionSize});
        }

        addr = (uint8_t*) mbi.BaseAddress + mbi.RegionSize;
      }

      for (auto it = regions.rbegin(); it != regions.rend(); ++it) {
        uintptr_t regionStart = it->start;
        uintptr_t regionEnd   = it->end;

        if (regionEnd - regionStart < 0x90)
          continue;

        for (uintptr_t p = regionEnd - 0x30; p >= regionStart; p -= 8) {
          void* pSoul = *(void**) (p + Offsets::PlayerArchive_exSoulStone);
          void* pBlue = *(void**) (p + Offsets::PlayerArchive_exBlueStone);
          void* pRed  = *(void**) (p + Offsets::PlayerArchive_exRedStone);

          if (
            IsPtrInRegions(regions, (uintptr_t) pSoul) && IsPtrInRegions(regions, (uintptr_t) pBlue)
            && IsPtrInRegions(regions, (uintptr_t) pRed)
          ) {
            if (
              IsValidEncryptValue(pSoul, s_EncryptValueClass) && IsValidEncryptValue(pBlue, s_EncryptValueClass)
              && IsValidEncryptValue(pRed, s_EncryptValueClass)
            ) {
              *(bool*) ((uintptr_t) p + Offsets::PlayerArchive_isCheated) = false;
              if (p + fieldOffset + sizeof(void*) <= regionEnd) {
                void* fieldPtr = *(void**) (p + fieldOffset);
                if (IsPtrInRegions(regions, (uintptr_t) fieldPtr) && IsValidEncryptValue(fieldPtr, s_EncryptValueClass))
                  SetEncryptValue(fieldPtr, amount);
              }
              return;
            }
          }
        }
      }
    }

    int32_t GetCurrency(CurrencyType type)
    {
      const size_t idx = static_cast<size_t>(type);
      if (idx >= kCurrencyCount)
        return -1;

      void* staticFields = GetPlayerArchiveStaticFields(true);
      if (!staticFields)
        return -1;

      const auto& spec = kCurrencySpecs[idx];
      if (!spec.isResourceDic) {
        void* fieldPtr = *(void**) ((uintptr_t) staticFields + spec.fieldOffset);
        if (!IsValidEncryptValue(fieldPtr, s_EncryptValueClass))
          return -1;
        return *(int32_t*) ((uintptr_t) fieldPtr + Offsets::EncryptValue_value);
      }

      void* resourceDic = *(void**) ((uintptr_t) staticFields + Offsets::PlayerArchive_resourceDic);
      if (!IsValidPtr(resourceDic))
        return -1;

      void* ev = FindResourceDicEncryptValue(idx, resourceDic, spec.resourceTag, spec.wideKey, spec.wideLen);
      if (!ev)
        return 0;

      return *(int32_t*) ((uintptr_t) ev + Offsets::EncryptValue_value);
    }

    void SetCurrency(CurrencyType type, int32_t amount)
    {
      const size_t idx = static_cast<size_t>(type);
      if (idx >= kCurrencyCount)
        return;

      amount             = ClampAmount(amount);
      const auto& spec   = kCurrencySpecs[idx];

      void* staticFields = GetPlayerArchiveStaticFields(false);
      if (!staticFields) {
        if (!spec.isResourceDic)
          FallbackPatchSingleField(spec.fieldOffset, amount);
        return;
      }

      ClearCheatedFlag(staticFields);

      if (!spec.isResourceDic) {
        void* fieldPtr = *(void**) ((uintptr_t) staticFields + spec.fieldOffset);
        if (IsValidEncryptValue(fieldPtr, s_EncryptValueClass))
          SetEncryptValue(fieldPtr, amount);
        return;
      }

      void* resourceDic = *(void**) ((uintptr_t) staticFields + Offsets::PlayerArchive_resourceDic);
      if (IsValidPtr(resourceDic)) {
        void* ev = FindResourceDicEncryptValue(idx, resourceDic, spec.resourceTag, spec.wideKey, spec.wideLen);
        if (ev)
          SetEncryptValue(ev, amount);
      }

      if (s_MainThreadHookInstalled) {
        s_PendingResourceAmounts[idx].store(amount, std::memory_order_release);
        s_HasPendingResource.store(true, std::memory_order_release);
      }
    }

    void AddCurrency(CurrencyType type, int32_t delta)
    {
      int32_t current = GetCurrency(type);
      if (current < 0)
        return;

      SetCurrency(type, ClampAmount(static_cast<int64_t>(current) + static_cast<int64_t>(delta)));
    }

    void OnTick()
    {
      // No continuous ticking needed for Lobby Currency; updates are triggered per user action
    }

    void Initialize()
    {
      s_HasPendingResource.store(false, std::memory_order_release);
      for (size_t i = 0; i < kCurrencyCount; ++i) {
        s_PendingResourceAmounts[i].store(-1, std::memory_order_release);
        s_ResourceCache[i] = {};
      }

      EnsureClassesResolved(false);

      void* target = IL2CPP::ResolveUnityMethod("UnityEngine.Time", "get_deltaTime", 0);
      if (target) {
        if (
          MH_CreateHook(target, reinterpret_cast<LPVOID>(hkGetDeltaTime), reinterpret_cast<LPVOID*>(&oGetDeltaTime))
            == MH_OK
          && MH_EnableHook(target) == MH_OK
        ) {
          s_MainThreadHookInstalled = true;
        }
      }
    }

    void Uninitialize()
    {
      s_HasPendingResource.store(false, std::memory_order_release);
      for (size_t i = 0; i < kCurrencyCount; ++i) {
        s_PendingResourceAmounts[i].store(-1, std::memory_order_release);
        s_ResourceCache[i] = {};
      }
      s_MainThreadHookInstalled = false;
    }
  }  // namespace Currency
}  // namespace Features
