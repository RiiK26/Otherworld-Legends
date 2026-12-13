/*
 * Currency.cpp — Otherworld Legends
 *
 * Currency manipulation for Soul Stones, Sapphires (Blue Stones), Rubies (Red Stones),
 * Weapon Enhancer Tickets, Resurrection Cards, Fertilizer, Trial Tickets, and
 * _resourceDic-backed currencies (Universal Hero Fragments, Skin Fragments, Pet Food,
 * Pet Toys, Mirage Pass Keys, Purification Solution, Gacha Coins, Season Coins).
 */

#include "Currency.hpp"
#include "../../Modules/Hooks/Hooks.hpp"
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
    static void*                    s_PlayerArchiveClass     = nullptr;
    static void*                    s_EncryptValueClass      = nullptr;
    static Unity::il2cppClass*      s_ArchiveUtilityClass    = nullptr;
    static Unity::il2cppMethodInfo* s_SetResourceCountMethod = nullptr;

    static std::atomic<bool> s_PendingResourceApply{false};
    static bool              s_MainThreadHookInstalled = false;

    static constexpr int32_t kTargetCurrencyValue      = 99999;

    struct ResourceCurrencyEntry
    {
      int            tag;
      const char*    key;
      const wchar_t* wideKey;
      int            wideLen;
    };

    static constexpr ResourceCurrencyEntry kResourceCurrencies[] = {
      {Offsets::ResourceTag::ExchangeablePieces,  "HP_HeroCommonPiece",                 L"HP_HeroCommonPiece",     18},
      {Offsets::ResourceTag::ExchangeablePieces,  "SkinPiecesCount",                    L"SkinPiecesCount",        15},
      {Offsets::ResourceTag::PetParadise,         "PP_FoodCount",                       L"PP_FoodCount",           12},
      {Offsets::ResourceTag::PetParadise,         "PP_ToyCount",                        L"PP_ToyCount",            11},
      {Offsets::ResourceTag::BattlePass,          "BattlePassLevelKey",                 L"BattlePassLevelKey",     18},
      {Offsets::ResourceTag::GameData,            "ESRIdentifyTicketCount",             L"ESRIdentifyTicketCount", 22},
      {Offsets::ResourceTag::ActivityIntegration, "GachaMachine202510_GachaCoinAmount",
       L"GachaMachine202510_GachaCoinAmount",                                                                      34},
      {Offsets::ResourceTag::LimitedTimeMall,     "SeasonCoin",                         L"SeasonCoin",             10},
    };

    typedef float(__fastcall* GetDeltaTime_t)(const void* method);
    static GetDeltaTime_t oGetDeltaTime = nullptr;

    // Helper: Safely check if a pointer is readable
    static bool IsValidPtr(const void* p) { return p && (uintptr_t) p >= 0x10000; }

    static void EnsureClassesResolved()
    {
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

      int32_t key = *(int32_t*) ((uintptr_t) encryptObj + Offsets::EncryptValue_key);
      if (key == 0)
        key = 250;

      *(int32_t*) ((uintptr_t) encryptObj + Offsets::EncryptValue_value)     = newValue;
      *(int32_t*) ((uintptr_t) encryptObj + Offsets::EncryptValue_encrypted) = newValue ^ key;
      *(int32_t*) ((uintptr_t) encryptObj + Offsets::EncryptValue_key)       = key;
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

    static void
    PatchResourceDicEntryInMemory(void* resourceDic, int tag, const wchar_t* wideKey, int wideLen, int32_t newValue)
    {
      if (!IsValidPtr(resourceDic) || !IsValidPtr(wideKey) || wideLen <= 0)
        return;

      void* outerEntries = *(void**) ((uintptr_t) resourceDic + Offsets::CLR::Dictionary_entries);
      if (!IsValidPtr(outerEntries))
        return;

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

        int innerLen = *(int*) ((uintptr_t) innerEntries + Offsets::CLR::Entries_length);
        for (int j = 0; j < innerLen; ++j) {
          uintptr_t innerEntry =
            (uintptr_t) innerEntries + Offsets::CLR::Entries_data + (j * Offsets::CLR::Entry_stride);
          if (*(int*) (innerEntry + Offsets::CLR::Entry_hashCode) < 0)
            continue;

          void* keyStr = *(void**) (innerEntry + Offsets::CLR::Entry_key);
          if (!EqualsIl2CppString(keyStr, wideKey, wideLen))
            continue;

          void* ev = *(void**) (innerEntry + Offsets::CLR::Entry_value);
          if (IsValidEncryptValue(ev, s_EncryptValueClass))
            SetEncryptValue(ev, newValue);
          return;
        }
        break;
      }
    }

    static void ApplyResourceDicViaManaged(void* staticFields)
    {
      if (!IsValidPtr(staticFields) || !s_SetResourceCountMethod)
        return;

      void* resourceDic = *(void**) ((uintptr_t) staticFields + Offsets::PlayerArchive_resourceDic);
      if (!IsValidPtr(resourceDic))
        return;

      *(bool*) ((uintptr_t) staticFields + Offsets::PlayerArchive_isCheated) = false;

      for (const auto& entry : kResourceCurrencies) {
        Unity::System_String* keyStr = IL2CPP::String::New(entry.key);
        if (!keyStr)
          continue;

        int32_t              tagVal    = entry.tag;
        int32_t              countVal  = kTargetCurrencyValue;
        void*                params[4] = {resourceDic, &tagVal, keyStr, &countVal};
        Unity::il2cppObject* exc       = nullptr;
        IL2CPP::Class::Utils::RuntimeInvoke(s_SetResourceCountMethod, nullptr, params, &exc);
      }

      *(bool*) ((uintptr_t) staticFields + Offsets::PlayerArchive_isCheated) = false;
    }

    static float __fastcall hkGetDeltaTime(const void* method)
    {
      if (s_PendingResourceApply.exchange(false, std::memory_order_acq_rel)) {
        EnsureClassesResolved();
        if (s_PlayerArchiveClass) {
          void* staticFields = *(void**) ((uintptr_t) s_PlayerArchiveClass + Offsets::Class_staticFields);
          if (IsValidPtr(staticFields)) {
            ApplyResourceDicViaManaged(staticFields);
          }
        }
      }
      return oGetDeltaTime ? oGetDeltaTime(method) : 0.0f;
    }

    static void PatchPlayerArchiveFields(void* staticFields)
    {
      *(bool*) ((uintptr_t) staticFields + Offsets::PlayerArchive_isCheated) = false;

      constexpr int kCurrencyOffsets[]                                       = {
        Offsets::PlayerArchive_exSoulStone,       Offsets::PlayerArchive_exBlueStone,
        Offsets::PlayerArchive_exRedStone,        Offsets::PlayerArchive_exWeaponUpgradeTicket,
        Offsets::PlayerArchive_exRebornCard,      Offsets::PlayerArchive_fertilizer,
        Offsets::PlayerArchive_exProbationTicket,
      };

      for (int offset : kCurrencyOffsets) {
        void* fieldPtr = *(void**) ((uintptr_t) staticFields + offset);
        if (IsValidEncryptValue(fieldPtr, s_EncryptValueClass)) {
          SetEncryptValue(fieldPtr, kTargetCurrencyValue);
        }
      }

      void* resourceDic = *(void**) ((uintptr_t) staticFields + Offsets::PlayerArchive_resourceDic);
      if (IsValidPtr(resourceDic)) {
        for (const auto& entry : kResourceCurrencies) {
          PatchResourceDicEntryInMemory(resourceDic, entry.tag, entry.wideKey, entry.wideLen, kTargetCurrencyValue);
        }
      }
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

    static void FallbackScanAndPatch()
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

      constexpr int kCurrencyOffsets[] = {
        Offsets::PlayerArchive_exSoulStone,       Offsets::PlayerArchive_exBlueStone,
        Offsets::PlayerArchive_exRedStone,        Offsets::PlayerArchive_exWeaponUpgradeTicket,
        Offsets::PlayerArchive_exRebornCard,      Offsets::PlayerArchive_fertilizer,
        Offsets::PlayerArchive_exProbationTicket,
      };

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
              for (int offset : kCurrencyOffsets) {
                if (p + offset + sizeof(void*) > regionEnd)
                  break;
                void* fieldPtr = *(void**) (p + offset);
                if (IsPtrInRegions(regions, (uintptr_t) fieldPtr) && IsValidEncryptValue(fieldPtr, s_EncryptValueClass))
                  SetEncryptValue(fieldPtr, kTargetCurrencyValue);
              }
            }
          }
        }
      }
    }

    void ApplyInfiniteLobbyCurrency()
    {
      EnsureClassesResolved();
      if (!s_EncryptValueClass)
        return;

      if (s_PlayerArchiveClass) {
        void* staticFields = *(void**) ((uintptr_t) s_PlayerArchiveClass + Offsets::Class_staticFields);
        if (IsValidPtr(staticFields)) {
          void* soulStone = *(void**) ((uintptr_t) staticFields + Offsets::PlayerArchive_exSoulStone);
          if (IsValidPtr(soulStone)) {
            PatchPlayerArchiveFields(staticFields);
            if (s_MainThreadHookInstalled) {
              s_PendingResourceApply.store(true, std::memory_order_release);
            }
            return;
          }
        }
      }

      FallbackScanAndPatch();
    }

    void OnTick()
    {
      // No continuous ticking needed for Lobby Currency if we use a button
    }

    void Initialize()
    {
      EnsureClassesResolved();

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
      s_PendingResourceApply.store(false, std::memory_order_release);
      s_MainThreadHookInstalled = false;
    }
  }  // namespace Currency
}  // namespace Features
