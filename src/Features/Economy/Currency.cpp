/*
 * Currency.cpp — Otherworld Legends
 *
 * Currency manipulation for Soul Stones, Sapphires (Blue Stones), Rubies (Red Stones),
 * and lobby consumable currencies stored in Archive/PlayerArchive static fields
 * using EncryptValue wrappers.
 */

#include "Currency.hpp"
#include "../../Modules/Hooks/Offsets.hpp"
#include "../../Modules/Il2CppResolver/IL2CPP_Resolver.hpp"  // IWYU pragma: keep
#include <windows.h>
#include <cstdint>
#include <cstring>
#include <vector>

namespace Features
{
  namespace Currency
  {
    static void* s_PlayerArchiveClass             = nullptr;
    static void* s_EncryptValueClass              = nullptr;

    static constexpr int32_t kTargetCurrencyValue = 99999;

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

    static void PatchResourceArchiveUnit(void* staticFields, int unitOffset, int32_t newValue)
    {
      void* unit = *(void**) ((uintptr_t) staticFields + unitOffset);
      if (!IsValidPtr(unit))
        return;

      void* resourceDic = *(void**) ((uintptr_t) staticFields + Offsets::PlayerArchive_resourceDic);
      if (!IsValidPtr(resourceDic))
        return;

      void* archiveId = *(void**) ((uintptr_t) unit + Offsets::ResourceArchiveUnit_archiveId);
      int   tag       = *(int*) ((uintptr_t) unit + Offsets::ResourceArchiveUnit_resourceTag);
      if (!IsValidPtr(archiveId))
        return;

      int            idLen   = *(int*) ((uintptr_t) archiveId + Offsets::CLR::String_length);
      const wchar_t* idChars = (const wchar_t*) ((uintptr_t) archiveId + Offsets::CLR::String_chars);
      if (idLen <= 0 || idLen > 256)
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
          if (!EqualsIl2CppString(keyStr, idChars, idLen))
            continue;

          void* ev = *(void**) (innerEntry + Offsets::CLR::Entry_value);
          if (IsValidEncryptValue(ev, s_EncryptValueClass))
            SetEncryptValue(ev, newValue);
          return;
        }
        break;
      }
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

      PatchResourceArchiveUnit(staticFields, Offsets::PlayerArchive_skinPiecesCount, kTargetCurrencyValue);
      PatchResourceArchiveUnit(staticFields, Offsets::PlayerArchive_seasonCoinCount, kTargetCurrencyValue);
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

    void Initialize() { EnsureClassesResolved(); }
    void Uninitialize() { }
  }  // namespace Currency
}  // namespace Features
