/*
 * BossSkills.cpp — Otherworld Legends
 *
 * Unlocks all Khan / Ken (ExSkillNPC / ExSkillConfigUI) boss skills in
 * Archive/PlayerArchive.ResourceDic under ResourceTag::SharedSkill by iterating
 * DataManager.SharedSkillConfigData keys, eliminating boss-part grinding.
 */

#include "BossSkills.hpp"
#include "../../Modules/Hooks/Hooks.hpp"                     // IWYU pragma: keep
#include "../../Modules/Hooks/Offsets.hpp"
#include "../../Modules/Il2CppResolver/IL2CPP_Resolver.hpp"  // IWYU pragma: keep

#include <algorithm>
#include <cstdint>

namespace Features::Unlock::BossSkills
{
  namespace
  {
    Unity::il2cppClass* s_PlayerArchiveClass          = nullptr;
    Unity::il2cppClass* s_ArchiveUtilityClass         = nullptr;
    Unity::il2cppClass* s_DataManagerClass            = nullptr;
    Unity::il2cppClass* s_AchievementManagerClass     = nullptr;

    Unity::il2cppMethodInfo* s_GetResourceDicMethod   = nullptr;
    Unity::il2cppMethodInfo* s_IsResourceExistMethod  = nullptr;
    Unity::il2cppMethodInfo* s_SetResourceCountMethod = nullptr;
    Unity::il2cppMethodInfo* s_UnlockBossSkillMethod  = nullptr;

    int s_CachedEntryStride                           = -1;
    int s_CachedEntryKeyOff                           = -1;

    bool IsValidPtr(const void* p) { return p && reinterpret_cast<uintptr_t>(p) >= 0x10000; }

    void EnsureResolved()
    {
      if (!s_PlayerArchiveClass)
        s_PlayerArchiveClass = IL2CPP::Class::Find("Archive/PlayerArchive");
      if (!s_ArchiveUtilityClass)
        s_ArchiveUtilityClass = IL2CPP::Class::Find("ArchiveUtility");
      if (!s_DataManagerClass)
        s_DataManagerClass = IL2CPP::Class::Find("DataManager");
      if (!s_AchievementManagerClass)
        s_AchievementManagerClass = IL2CPP::Class::Find("AchievementManager");

      if (s_PlayerArchiveClass && !s_GetResourceDicMethod)
        s_GetResourceDicMethod = IL2CPP::Class::Utils::GetMethodInfo(s_PlayerArchiveClass, "get_ResourceDic", 0);

      if (s_ArchiveUtilityClass) {
        if (!s_IsResourceExistMethod)
          s_IsResourceExistMethod = IL2CPP::Class::Utils::GetMethodInfo(s_ArchiveUtilityClass, "IsResourceExist", 3);
        if (!s_SetResourceCountMethod)
          s_SetResourceCountMethod = IL2CPP::Class::Utils::GetMethodInfo(s_ArchiveUtilityClass, "SetResourceCount", 4);
      }

      if (s_AchievementManagerClass && !s_UnlockBossSkillMethod)
        s_UnlockBossSkillMethod = IL2CPP::Class::Utils::GetMethodInfo(s_AchievementManagerClass, "UnlockBossSkill", 0);
    }

    bool ResolveEntriesLayout(void* entriesArr)
    {
      if (s_CachedEntryStride > 0 && s_CachedEntryKeyOff >= 0)
        return true;

      Unity::il2cppClass* arrClass   = IL2CPP::Class::Utils::GetObjectClass(entriesArr);
      Unity::il2cppClass* entryClass = arrClass ? IL2CPP::Class::Utils::GetElementClass(arrClass) : nullptr;
      const int           stride     = arrClass ? IL2CPP::Class::Utils::GetArrayElementSize(arrClass) : -1;
      if (stride <= 0 || !entryClass)
        return false;

      int rawHash = IL2CPP::Class::Utils::GetFieldOffset(entryClass, "hashCode");
      if (rawHash < 0)
        rawHash = IL2CPP::Class::Utils::GetFieldOffset(entryClass, "_hashCode");

      int rawKey = IL2CPP::Class::Utils::GetFieldOffset(entryClass, "key");
      if (rawKey < 0)
        rawKey = IL2CPP::Class::Utils::GetFieldOffset(entryClass, "_key");

      if (rawHash < 0 || rawKey < rawHash)
        return false;

      const int keyOff = rawKey - rawHash;
      if (keyOff < 0 || keyOff + static_cast<int>(sizeof(void*)) > stride)
        return false;

      s_CachedEntryStride = stride;
      s_CachedEntryKeyOff = keyOff;
      return true;
    }

    void RunUnlockAll()
    {
      EnsureResolved();
      if (!s_GetResourceDicMethod || !s_SetResourceCountMethod || !s_DataManagerClass)
        return;

      void* configDic = IL2CPP::Class::Utils::GetStaticField(s_DataManagerClass, "SharedSkillConfigData");
      if (!IsValidPtr(configDic))
        return;

      const auto dicBase = reinterpret_cast<uintptr_t>(configDic);
      void*      entries = *reinterpret_cast<void**>(dicBase + Offsets::CLR::Dictionary_entries);
      const int  count   = *reinterpret_cast<const int*>(dicBase + Offsets::CLR::Dictionary_count);
      if (!IsValidPtr(entries) || count <= 0 || count > 1024)
        return;

      if (!ResolveEntriesLayout(entries))
        return;

      Unity::il2cppObject* dicExc = nullptr;
      Unity::il2cppObject* resourceDic =
        IL2CPP::Class::Utils::RuntimeInvoke(s_GetResourceDicMethod, nullptr, nullptr, &dicExc);
      if (dicExc || !IsValidPtr(resourceDic))
        return;

      const auto entriesBase = reinterpret_cast<uintptr_t>(entries);
      const int  arrLen      = *reinterpret_cast<const int*>(entriesBase + Offsets::CLR::Entries_length);
      const int  limit       = std::min(count, arrLen);
      const auto dataStart   = entriesBase + Offsets::CLR::Entries_data;

      int32_t tag            = Offsets::ResourceTag::SharedSkill;
      int32_t unlockCount    = 1;
      bool    unlockedAny    = false;

      for (int i = 0; i < limit; ++i) {
        const uintptr_t entryAddr = dataStart + static_cast<uintptr_t>(i) * static_cast<uintptr_t>(s_CachedEntryStride);
        const int32_t   hashCode  = *reinterpret_cast<const int32_t*>(entryAddr + Offsets::CLR::Entry_hashCode);
        if (hashCode < 0)
          continue;

        void* skillId = *reinterpret_cast<void**>(entryAddr + static_cast<uintptr_t>(s_CachedEntryKeyOff));
        if (!IsValidPtr(skillId))
          continue;

        if (s_IsResourceExistMethod) {
          void*                chkParams[3] = {resourceDic, &tag, skillId};
          Unity::il2cppObject* chkExc       = nullptr;
          Unity::il2cppObject* chkRes =
            IL2CPP::Class::Utils::RuntimeInvoke(s_IsResourceExistMethod, nullptr, chkParams, &chkExc);
          if (
            !chkExc && IsValidPtr(chkRes)
            && *reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(chkRes) + sizeof(Unity::il2cppObject)) != 0
          ) {
            continue;
          }
        }

        void*                setParams[4] = {resourceDic, &tag, skillId, &unlockCount};
        Unity::il2cppObject* setExc       = nullptr;
        IL2CPP::Class::Utils::RuntimeInvoke(s_SetResourceCountMethod, nullptr, setParams, &setExc);
        if (!setExc)
          unlockedAny = true;
      }

      if (unlockedAny && s_UnlockBossSkillMethod) {
        Unity::il2cppObject* achExc = nullptr;
        IL2CPP::Class::Utils::RuntimeInvoke(s_UnlockBossSkillMethod, nullptr, nullptr, &achExc);
      }
    }
  }  // namespace

  void Initialize()
  {
    s_PlayerArchiveClass      = nullptr;
    s_ArchiveUtilityClass     = nullptr;
    s_DataManagerClass        = nullptr;
    s_AchievementManagerClass = nullptr;
    s_GetResourceDicMethod    = nullptr;
    s_IsResourceExistMethod   = nullptr;
    s_SetResourceCountMethod  = nullptr;
    s_UnlockBossSkillMethod   = nullptr;
    s_CachedEntryStride       = -1;
    s_CachedEntryKeyOff       = -1;
  }

  void Uninitialize() { Initialize(); }

  void UnlockAll() { Hooks::QueueMainThread(&RunUnlockAll); }
}  // namespace Features::Unlock::BossSkills
