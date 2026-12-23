/*
 * Statues.cpp — Otherworld Legends
 *
 * Unlocks all Achievement Room statues (Boss, Monster, and Special/Anniversary)
 * in Archive/PlayerArchive.ResourceDic under ResourceTag::AchievementRoomStatue,
 * raises Monster statue kill counts under ResourceTag::IllustratedMonster to
 * Level 3 max (without triggering popup spam), clears MonsterIllustratedBookArchive's
 * cache so DecorationFlash updates live on the next frame, and persists with a
 * single SaveResourceData() flush per tag.
 */

#include "Statues.hpp"
#include "../../Modules/Hooks/Hooks.hpp"                     // IWYU pragma: keep
#include "../../Modules/Hooks/Offsets.hpp"
#include "../../Modules/Il2CppResolver/IL2CPP_Resolver.hpp"  // IWYU pragma: keep

#include <algorithm>
#include <cstdint>
#include <unordered_set>

namespace Features::Unlock::Statues
{
  namespace
  {
    constexpr int32_t kEncryptKey                      = 317;
    constexpr int32_t kFallbackMonsterLv3Kill          = 500;

    Unity::il2cppClass* s_PlayerArchiveClass           = nullptr;
    Unity::il2cppClass* s_ArchiveUtilityClass          = nullptr;
    Unity::il2cppClass* s_EncryptValueClass            = nullptr;
    Unity::il2cppClass* s_DataManagerClass             = nullptr;
    Unity::il2cppClass* s_StatueConfigClass            = nullptr;
    Unity::il2cppClass* s_StatueNameEnumClass          = nullptr;
    Unity::il2cppClass* s_StatueConfigUtilClass        = nullptr;
    Unity::il2cppClass* s_MonsterBookArchiveClass      = nullptr;
    Unity::il2cppClass* s_SystemEnumClass              = nullptr;

    Unity::il2cppMethodInfo* s_GetResourceDicMethod    = nullptr;
    Unity::il2cppMethodInfo* s_SaveResourceDataMethod  = nullptr;
    Unity::il2cppMethodInfo* s_IsResourceExistMethod   = nullptr;
    Unity::il2cppMethodInfo* s_SetResourceCountMethod  = nullptr;
    Unity::il2cppMethodInfo* s_EnumGetValuesMethod     = nullptr;
    Unity::il2cppMethodInfo* s_EnumGetNamesMethod      = nullptr;
    Unity::il2cppMethodInfo* s_GetMonsterKillMethod    = nullptr;
    Unity::il2cppMethodInfo* s_GetMonsterLv3KillMethod = nullptr;
    Unity::il2cppMethodInfo* s_ClearMonsterCacheMethod = nullptr;

    int s_StatueDictStride                             = -1;
    int s_StatueDictIdOff                              = -1;
    int s_StatueDictRewardTypeOff                      = -1;
    int s_FloorDictStride                              = -1;
    int s_FloorDictKeyOff                              = -1;

    bool IsValidPtr(const void* p) { return p && reinterpret_cast<uintptr_t>(p) >= 0x10000; }

    void EnsureResolved()
    {
      if (!s_PlayerArchiveClass)
        s_PlayerArchiveClass = IL2CPP::Class::Find("Archive/PlayerArchive");
      if (!s_ArchiveUtilityClass)
        s_ArchiveUtilityClass = IL2CPP::Class::Find("ArchiveUtility");
      if (!s_EncryptValueClass)
        s_EncryptValueClass = IL2CPP::Class::Find("EncryptValue");
      if (!s_DataManagerClass)
        s_DataManagerClass = IL2CPP::Class::Find("DataManager");
      if (!s_StatueConfigClass)
        s_StatueConfigClass = IL2CPP::Class::Find("StatueConfig");
      if (!s_StatueNameEnumClass)
        s_StatueNameEnumClass = IL2CPP::Class::Find("StatueConfig/StatueName");
      if (!s_StatueConfigUtilClass)
        s_StatueConfigUtilClass = IL2CPP::Class::Find("StatueConfigUtil");
      if (!s_MonsterBookArchiveClass)
        s_MonsterBookArchiveClass = IL2CPP::Class::Find("MonsterIllustratedBookArchive");
      if (!s_SystemEnumClass)
        s_SystemEnumClass = IL2CPP::Class::Find("System.Enum");

      if (s_PlayerArchiveClass) {
        if (!s_GetResourceDicMethod)
          s_GetResourceDicMethod = IL2CPP::Class::Utils::GetMethodInfo(s_PlayerArchiveClass, "get_ResourceDic", 0);
        if (!s_SaveResourceDataMethod)
          s_SaveResourceDataMethod = IL2CPP::Class::Utils::GetMethodInfo(s_PlayerArchiveClass, "SaveResourceData", 1);
      }

      if (s_ArchiveUtilityClass) {
        if (!s_IsResourceExistMethod)
          s_IsResourceExistMethod = IL2CPP::Class::Utils::GetMethodInfo(s_ArchiveUtilityClass, "IsResourceExist", 3);
        if (!s_SetResourceCountMethod)
          s_SetResourceCountMethod = IL2CPP::Class::Utils::GetMethodInfo(s_ArchiveUtilityClass, "SetResourceCount", 4);
      }

      if (s_SystemEnumClass) {
        if (!s_EnumGetValuesMethod)
          s_EnumGetValuesMethod = IL2CPP::Class::Utils::GetMethodInfo(s_SystemEnumClass, "GetValues", 1);
        if (!s_EnumGetNamesMethod)
          s_EnumGetNamesMethod = IL2CPP::Class::Utils::GetMethodInfo(s_SystemEnumClass, "GetNames", 1);
      }

      if (s_StatueConfigUtilClass) {
        if (!s_GetMonsterKillMethod)
          s_GetMonsterKillMethod =
            IL2CPP::Class::Utils::GetMethodInfo(s_StatueConfigUtilClass, "GetMonsterStatueKillCount", 1);
        if (!s_GetMonsterLv3KillMethod)
          s_GetMonsterLv3KillMethod =
            IL2CPP::Class::Utils::GetMethodInfo(s_StatueConfigUtilClass, "GetMonsterStatueLevel3KillCount", 1);
      }

      if (s_MonsterBookArchiveClass && !s_ClearMonsterCacheMethod) {
        s_ClearMonsterCacheMethod =
          IL2CPP::Class::Utils::GetMethodInfo(s_MonsterBookArchiveClass, "ClearCacheDataByCloudSave", 0);
      }
    }

    Unity::il2cppObject* CreateEncryptValue(int32_t value)
    {
      if (!s_EncryptValueClass || !IL2CPP::Functions.m_pObjectNew)
        return nullptr;

      Unity::il2cppObject* obj =
        reinterpret_cast<Unity::il2cppObject*(IL2CPP_CALLING_CONVENTION) (void*)>(IL2CPP::Functions.m_pObjectNew)(
          s_EncryptValueClass
        );
      if (!IsValidPtr(obj))
        return nullptr;

      const auto base                                                     = reinterpret_cast<uintptr_t>(obj);
      *reinterpret_cast<int32_t*>(base + Offsets::EncryptValue_value)     = value;
      *reinterpret_cast<int32_t*>(base + Offsets::EncryptValue_key)       = kEncryptKey;
      *reinterpret_cast<int32_t*>(base + Offsets::EncryptValue_encrypted) = value ^ kEncryptKey;
      return obj;
    }

    void CollectMonsterStatueIds(std::unordered_set<int32_t>& outMonsterIds)
    {
      if (!s_DataManagerClass || !s_StatueConfigClass)
        return;

      void* statueDic = IL2CPP::Class::Utils::GetStaticField(s_DataManagerClass, "StatueConfigData");
      if (!IsValidPtr(statueDic))
        return;

      const auto dicBase = reinterpret_cast<uintptr_t>(statueDic);
      void*      entries = *reinterpret_cast<void**>(dicBase + Offsets::CLR::Dictionary_entries);
      const int  count   = *reinterpret_cast<const int*>(dicBase + Offsets::CLR::Dictionary_count);
      if (!IsValidPtr(entries) || count <= 0 || count > 2048)
        return;

      if (s_StatueDictStride <= 0) {
        Unity::il2cppClass* arrClass   = IL2CPP::Class::Utils::GetObjectClass(entries);
        Unity::il2cppClass* entryClass = arrClass ? IL2CPP::Class::Utils::GetElementClass(arrClass) : nullptr;
        const int           stride     = arrClass ? IL2CPP::Class::Utils::GetArrayElementSize(arrClass) : -1;
        if (stride <= 0 || !entryClass)
          return;

        int rawHash = IL2CPP::Class::Utils::GetFieldOffset(entryClass, "hashCode");
        if (rawHash < 0)
          rawHash = IL2CPP::Class::Utils::GetFieldOffset(entryClass, "_hashCode");
        int rawVal = IL2CPP::Class::Utils::GetFieldOffset(entryClass, "value");
        if (rawVal < 0)
          rawVal = IL2CPP::Class::Utils::GetFieldOffset(entryClass, "_value");
        const int rawId     = IL2CPP::Class::Utils::GetFieldOffset(s_StatueConfigClass, "<ID>k__BackingField");
        const int rawReward = IL2CPP::Class::Utils::GetFieldOffset(s_StatueConfigClass, "<RewardType>k__BackingField");

        if (rawHash < 0 || rawVal < rawHash || rawId < rawHash || rawReward < rawHash)
          return;

        const int valInEntry = rawVal - rawHash;
        const int idOff      = valInEntry + (rawId - rawHash);
        const int rewardOff  = valInEntry + (rawReward - rawHash);
        if (
          idOff < 0 || idOff + static_cast<int>(sizeof(int32_t)) > stride || rewardOff < 0
          || rewardOff + static_cast<int>(sizeof(int32_t)) > stride
        ) {
          return;
        }

        s_StatueDictStride        = stride;
        s_StatueDictIdOff         = idOff;
        s_StatueDictRewardTypeOff = rewardOff;
      }

      const auto entriesBase = reinterpret_cast<uintptr_t>(entries);
      const int  arrLen      = *reinterpret_cast<const int*>(entriesBase + Offsets::CLR::Entries_length);
      const int  limit       = std::min(count, arrLen);
      const auto dataStart   = entriesBase + Offsets::CLR::Entries_data;

      for (int i = 0; i < limit; ++i) {
        const uintptr_t entryAddr = dataStart + static_cast<uintptr_t>(i) * static_cast<uintptr_t>(s_StatueDictStride);
        const int32_t   hashCode  = *reinterpret_cast<const int32_t*>(entryAddr + Offsets::CLR::Entry_hashCode);
        if (hashCode < 0)
          continue;

        const int32_t rewardType = *reinterpret_cast<const int32_t*>(entryAddr + s_StatueDictRewardTypeOff);
        if (rewardType == 1) {
          const int32_t id = *reinterpret_cast<const int32_t*>(entryAddr + s_StatueDictIdOff);
          outMonsterIds.insert(id);
        }
      }
    }

    // Fast in-memory batch upsert into ResourceDic[tag] to avoid flushing CryptoPrefs on every statue.
    bool UpsertTagEntry(
      Unity::il2cppObject*      resourceDic,
      int32_t                   tag,
      void*                     idStr,
      int32_t                   value,
      Unity::il2cppObject*&     cachedInnerDic,
      Unity::il2cppMethodInfo*& cachedSetItem
    )
    {
      if (!cachedInnerDic) {
        Unity::il2cppClass* outerClass = IL2CPP::Class::Utils::GetObjectClass(resourceDic);
        auto* containsFn = outerClass ? IL2CPP::Class::Utils::GetMethodInfo(outerClass, "ContainsKey", 1) : nullptr;
        auto* getItemFn  = outerClass ? IL2CPP::Class::Utils::GetMethodInfo(outerClass, "get_Item", 1) : nullptr;

        bool hasTag      = false;
        if (containsFn) {
          void*                params[1] = {&tag};
          Unity::il2cppObject* exc       = nullptr;
          Unity::il2cppObject* res       = IL2CPP::Class::Utils::RuntimeInvoke(containsFn, resourceDic, params, &exc);
          hasTag =
            (!exc && IsValidPtr(res)
             && *reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(res) + sizeof(Unity::il2cppObject)) != 0);
        }

        if (!hasTag) {
          // Initialize the inner dictionary for this tag via official SetResourceCount once.
          void*                setParams[4] = {resourceDic, &tag, idStr, &value};
          Unity::il2cppObject* setExc       = nullptr;
          IL2CPP::Class::Utils::RuntimeInvoke(s_SetResourceCountMethod, nullptr, setParams, &setExc);
          if (getItemFn && !setExc) {
            void*                gParams[1] = {&tag};
            Unity::il2cppObject* gExc       = nullptr;
            Unity::il2cppObject* inner = IL2CPP::Class::Utils::RuntimeInvoke(getItemFn, resourceDic, gParams, &gExc);
            if (!gExc && IsValidPtr(inner)) {
              cachedInnerDic = inner;
              if (Unity::il2cppClass* innerClass = IL2CPP::Class::Utils::GetObjectClass(inner))
                cachedSetItem = IL2CPP::Class::Utils::GetMethodInfo(innerClass, "set_Item", 2);
            }
          }
          return !setExc;
        }

        if (getItemFn) {
          void*                gParams[1] = {&tag};
          Unity::il2cppObject* gExc       = nullptr;
          Unity::il2cppObject* inner      = IL2CPP::Class::Utils::RuntimeInvoke(getItemFn, resourceDic, gParams, &gExc);
          if (!gExc && IsValidPtr(inner)) {
            cachedInnerDic = inner;
            if (Unity::il2cppClass* innerClass = IL2CPP::Class::Utils::GetObjectClass(inner))
              cachedSetItem = IL2CPP::Class::Utils::GetMethodInfo(innerClass, "set_Item", 2);
          }
        }
      }

      if (IsValidPtr(cachedInnerDic) && cachedSetItem) {
        Unity::il2cppObject* enc = CreateEncryptValue(value);
        if (IsValidPtr(enc)) {
          void*                params[2] = {idStr, enc};
          Unity::il2cppObject* exc       = nullptr;
          IL2CPP::Class::Utils::RuntimeInvoke(cachedSetItem, cachedInnerDic, params, &exc);
          if (!exc)
            return true;
        }
      }

      // Fallback to official SetResourceCount
      void*                setParams[4] = {resourceDic, &tag, idStr, &value};
      Unity::il2cppObject* setExc       = nullptr;
      IL2CPP::Class::Utils::RuntimeInvoke(s_SetResourceCountMethod, nullptr, setParams, &setExc);
      return !setExc;
    }

    int32_t InvokeIntWithString(Unity::il2cppMethodInfo* method, void* strObj)
    {
      if (!method || !IsValidPtr(strObj))
        return 0;
      void*                params[1] = {strObj};
      Unity::il2cppObject* exc       = nullptr;
      Unity::il2cppObject* res       = IL2CPP::Class::Utils::RuntimeInvoke(method, nullptr, params, &exc);
      if (exc || !IsValidPtr(res))
        return 0;
      return *reinterpret_cast<const int32_t*>(reinterpret_cast<uintptr_t>(res) + sizeof(Unity::il2cppObject));
    }

    void RunUnlockAll()
    {
      EnsureResolved();
      if (
        !s_GetResourceDicMethod || !s_SetResourceCountMethod || !s_StatueNameEnumClass || !s_EnumGetValuesMethod
        || !s_EnumGetNamesMethod
      ) {
        return;
      }

      Unity::il2cppObject* dicExc = nullptr;
      Unity::il2cppObject* resourceDic =
        IL2CPP::Class::Utils::RuntimeInvoke(s_GetResourceDicMethod, nullptr, nullptr, &dicExc);
      if (dicExc || !IsValidPtr(resourceDic))
        return;

      Unity::il2cppObject* enumSysType = IL2CPP::Class::GetSystemType(s_StatueNameEnumClass);
      if (!IsValidPtr(enumSysType))
        return;

      void*                typeParam[1] = {enumSysType};
      Unity::il2cppObject* valExc       = nullptr;
      Unity::il2cppObject* valsArr =
        IL2CPP::Class::Utils::RuntimeInvoke(s_EnumGetValuesMethod, nullptr, typeParam, &valExc);
      Unity::il2cppObject* nameExc = nullptr;
      Unity::il2cppObject* namesArr =
        IL2CPP::Class::Utils::RuntimeInvoke(s_EnumGetNamesMethod, nullptr, typeParam, &nameExc);
      if (valExc || nameExc || !IsValidPtr(valsArr) || !IsValidPtr(namesArr))
        return;

      const auto valsBase  = reinterpret_cast<uintptr_t>(valsArr);
      const auto namesBase = reinterpret_cast<uintptr_t>(namesArr);
      const int  valLen    = *reinterpret_cast<const int*>(valsBase + Offsets::CLR::Array_length);
      const int  nameLen   = *reinterpret_cast<const int*>(namesBase + Offsets::CLR::Array_length);
      const int  count     = std::min(valLen, nameLen);
      if (count <= 0 || count > 2048)
        return;

      const auto* enumVals = reinterpret_cast<const int32_t*>(valsBase + Offsets::CLR::Array_data);
      auto**      names    = reinterpret_cast<void**>(namesBase + Offsets::CLR::Array_data);

      std::unordered_set<int32_t> monsterStatueIds;
      CollectMonsterStatueIds(monsterStatueIds);

      Unity::il2cppObject*     statueInnerDic  = nullptr;
      Unity::il2cppMethodInfo* statueSetItem   = nullptr;
      Unity::il2cppObject*     monsterInnerDic = nullptr;
      Unity::il2cppMethodInfo* monsterSetItem  = nullptr;

      int32_t statueTag                        = Offsets::ResourceTag::AchievementRoomStatue;
      int32_t monsterTag                       = Offsets::ResourceTag::IllustratedMonster;
      bool    changedStatues                   = false;
      bool    changedMonster                   = false;

      for (int i = 0; i < count; ++i) {
        void* nameStr = names[i];
        if (!IsValidPtr(nameStr))
          continue;

        bool alreadyUnlocked = false;
        if (s_IsResourceExistMethod) {
          void*                chkParams[3] = {resourceDic, &statueTag, nameStr};
          Unity::il2cppObject* chkExc       = nullptr;
          Unity::il2cppObject* chkRes =
            IL2CPP::Class::Utils::RuntimeInvoke(s_IsResourceExistMethod, nullptr, chkParams, &chkExc);
          alreadyUnlocked =
            (!chkExc && IsValidPtr(chkRes)
             && *reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(chkRes) + sizeof(Unity::il2cppObject))
                  != 0);
        }

        if (!alreadyUnlocked) {
          if (UpsertTagEntry(resourceDic, statueTag, nameStr, 1, statueInnerDic, statueSetItem))
            changedStatues = true;
        }

        if (monsterStatueIds.count(enumVals[i]) != 0) {
          const int32_t curKills = InvokeIntWithString(s_GetMonsterKillMethod, nameStr);
          int32_t       lv3Kills = InvokeIntWithString(s_GetMonsterLv3KillMethod, nameStr);
          if (lv3Kills <= 0)
            lv3Kills = kFallbackMonsterLv3Kill;

          if (curKills < lv3Kills) {
            // MonsterIllustratedBookUnitArchive.ToInt() = killCount * 10 + (isRead ? 1 : 0)
            const int32_t packed = lv3Kills * 10 + 1;
            if (UpsertTagEntry(resourceDic, monsterTag, nameStr, packed, monsterInnerDic, monsterSetItem))
              changedMonster = true;
          }
        }
      }

      if (changedStatues && s_SaveResourceDataMethod) {
        void*                saveParams[1] = {&statueTag};
        Unity::il2cppObject* saveExc       = nullptr;
        IL2CPP::Class::Utils::RuntimeInvoke(s_SaveResourceDataMethod, nullptr, saveParams, &saveExc);
      }

      if (changedMonster) {
        if (s_SaveResourceDataMethod) {
          void*                saveParams[1] = {&monsterTag};
          Unity::il2cppObject* saveExc       = nullptr;
          IL2CPP::Class::Utils::RuntimeInvoke(s_SaveResourceDataMethod, nullptr, saveParams, &saveExc);
        }
        if (s_ClearMonsterCacheMethod) {
          Unity::il2cppObject* clrExc = nullptr;
          IL2CPP::Class::Utils::RuntimeInvoke(s_ClearMonsterCacheMethod, nullptr, nullptr, &clrExc);
        }
      }
    }

    void RunUnlockAllRoomScenes()
    {
      EnsureResolved();
      if (!s_GetResourceDicMethod || !s_SetResourceCountMethod || !s_DataManagerClass)
        return;

      void* floorDic = IL2CPP::Class::Utils::GetStaticField(s_DataManagerClass, "FloorSkinConfigData");
      if (!IsValidPtr(floorDic))
        return;

      const auto dicBase = reinterpret_cast<uintptr_t>(floorDic);
      void*      entries = *reinterpret_cast<void**>(dicBase + Offsets::CLR::Dictionary_entries);
      const int  count   = *reinterpret_cast<const int*>(dicBase + Offsets::CLR::Dictionary_count);
      if (!IsValidPtr(entries) || count <= 0 || count > 1024)
        return;

      if (s_FloorDictStride <= 0 || s_FloorDictKeyOff < 0) {
        Unity::il2cppClass* arrClass   = IL2CPP::Class::Utils::GetObjectClass(entries);
        Unity::il2cppClass* entryClass = arrClass ? IL2CPP::Class::Utils::GetElementClass(arrClass) : nullptr;
        const int           stride     = arrClass ? IL2CPP::Class::Utils::GetArrayElementSize(arrClass) : -1;
        if (stride <= 0 || !entryClass)
          return;

        int rawHash = IL2CPP::Class::Utils::GetFieldOffset(entryClass, "hashCode");
        if (rawHash < 0)
          rawHash = IL2CPP::Class::Utils::GetFieldOffset(entryClass, "_hashCode");
        int rawKey = IL2CPP::Class::Utils::GetFieldOffset(entryClass, "key");
        if (rawKey < 0)
          rawKey = IL2CPP::Class::Utils::GetFieldOffset(entryClass, "_key");
        if (rawHash < 0 || rawKey < rawHash)
          return;

        const int keyOff = rawKey - rawHash;
        if (keyOff < 0 || keyOff + static_cast<int>(sizeof(void*)) > stride)
          return;

        s_FloorDictStride = stride;
        s_FloorDictKeyOff = keyOff;
      }

      Unity::il2cppObject* dicExc = nullptr;
      Unity::il2cppObject* resourceDic =
        IL2CPP::Class::Utils::RuntimeInvoke(s_GetResourceDicMethod, nullptr, nullptr, &dicExc);
      if (dicExc || !IsValidPtr(resourceDic))
        return;

      const auto entriesBase = reinterpret_cast<uintptr_t>(entries);
      const int  arrLen      = *reinterpret_cast<const int*>(entriesBase + Offsets::CLR::Entries_length);
      const int  limit       = std::min(count, arrLen);
      const auto dataStart   = entriesBase + Offsets::CLR::Entries_data;

      Unity::il2cppObject*     floorInnerDic = nullptr;
      Unity::il2cppMethodInfo* floorSetItem  = nullptr;
      int32_t                  floorTag      = Offsets::ResourceTag::FloorSkin;
      bool                     changed       = false;

      for (int i = 0; i < limit; ++i) {
        const uintptr_t entryAddr = dataStart + static_cast<uintptr_t>(i) * static_cast<uintptr_t>(s_FloorDictStride);
        const int32_t   hashCode  = *reinterpret_cast<const int32_t*>(entryAddr + Offsets::CLR::Entry_hashCode);
        if (hashCode < 0)
          continue;

        void* skinId = *reinterpret_cast<void**>(entryAddr + static_cast<uintptr_t>(s_FloorDictKeyOff));
        if (!IsValidPtr(skinId))
          continue;

        bool alreadyUnlocked = false;
        if (s_IsResourceExistMethod) {
          void*                chkParams[3] = {resourceDic, &floorTag, skinId};
          Unity::il2cppObject* chkExc       = nullptr;
          Unity::il2cppObject* chkRes =
            IL2CPP::Class::Utils::RuntimeInvoke(s_IsResourceExistMethod, nullptr, chkParams, &chkExc);
          alreadyUnlocked =
            (!chkExc && IsValidPtr(chkRes)
             && *reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(chkRes) + sizeof(Unity::il2cppObject))
                  != 0);
        }

        if (!alreadyUnlocked) {
          if (UpsertTagEntry(resourceDic, floorTag, skinId, 1, floorInnerDic, floorSetItem))
            changed = true;
        }
      }

      if (changed && s_SaveResourceDataMethod) {
        void*                saveParams[1] = {&floorTag};
        Unity::il2cppObject* saveExc       = nullptr;
        IL2CPP::Class::Utils::RuntimeInvoke(s_SaveResourceDataMethod, nullptr, saveParams, &saveExc);
      }
    }
  }  // namespace

  void Initialize()
  {
    s_PlayerArchiveClass      = nullptr;
    s_ArchiveUtilityClass     = nullptr;
    s_EncryptValueClass       = nullptr;
    s_DataManagerClass        = nullptr;
    s_StatueConfigClass       = nullptr;
    s_StatueNameEnumClass     = nullptr;
    s_StatueConfigUtilClass   = nullptr;
    s_MonsterBookArchiveClass = nullptr;
    s_SystemEnumClass         = nullptr;
    s_GetResourceDicMethod    = nullptr;
    s_SaveResourceDataMethod  = nullptr;
    s_IsResourceExistMethod   = nullptr;
    s_SetResourceCountMethod  = nullptr;
    s_EnumGetValuesMethod     = nullptr;
    s_EnumGetNamesMethod      = nullptr;
    s_GetMonsterKillMethod    = nullptr;
    s_GetMonsterLv3KillMethod = nullptr;
    s_ClearMonsterCacheMethod = nullptr;
    s_StatueDictStride        = -1;
    s_StatueDictIdOff         = -1;
    s_StatueDictRewardTypeOff = -1;
    s_FloorDictStride         = -1;
    s_FloorDictKeyOff         = -1;
  }

  void Uninitialize() { Initialize(); }

  void UnlockAll() { Hooks::QueueMainThread(&RunUnlockAll); }

  void UnlockAllRoomScenes() { Hooks::QueueMainThread(&RunUnlockAllRoomScenes); }
}  // namespace Features::Unlock::Statues
