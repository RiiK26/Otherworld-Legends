/*
 * Achievements.cpp — Otherworld Legends
 *
 * Completes all configured achievements in AchievementManager.GetItems(),
 * recalculates completion totals via ReInitData(), persists all dirty records
 * in a single SaveData() flush, and runs FixBugRecheck() to unlock achievement
 * skins and sync Steam achievements.
 */

#include "Achievements.hpp"
#include "../../Modules/Hooks/Hooks.hpp"                     // IWYU pragma: keep
#include "../../Modules/Hooks/Offsets.hpp"
#include "../../Modules/Il2CppResolver/IL2CPP_Resolver.hpp"  // IWYU pragma: keep

#include <algorithm>
#include <cstdint>

namespace Features::Unlock::Achievements
{
  namespace
  {
    Unity::il2cppClass* s_AchievementManagerClass  = nullptr;
    Unity::il2cppClass* s_AchievementItemClass     = nullptr;
    Unity::il2cppClass* s_AchievementDataClass     = nullptr;
    Unity::il2cppClass* s_AchievementConfigClass   = nullptr;
    Unity::il2cppClass* s_AchievementUtilityClass  = nullptr;

    Unity::il2cppMethodInfo* s_GetItemsMethod      = nullptr;
    Unity::il2cppMethodInfo* s_ReInitDataMethod    = nullptr;
    Unity::il2cppMethodInfo* s_SaveDataMethod      = nullptr;
    Unity::il2cppMethodInfo* s_FixBugRecheckMethod = nullptr;
    Unity::il2cppMethodInfo* s_GetTimestampMethod  = nullptr;

    int s_OffItemData                              = -1;
    int s_OffItemConfig                            = -1;
    int s_OffDataIsComplete                        = -1;
    int s_OffDataCurProgress                       = -1;
    int s_OffDataCompleteTime                      = -1;
    int s_OffDataIsDirty                           = -1;
    int s_OffConfigTarget                          = -1;

    bool IsValidPtr(const void* p) { return p && reinterpret_cast<uintptr_t>(p) >= 0x10000; }

    void EnsureResolved()
    {
      if (!s_AchievementManagerClass)
        s_AchievementManagerClass = IL2CPP::Class::Find("AchievementManager");
      if (!s_AchievementItemClass)
        s_AchievementItemClass = IL2CPP::Class::Find("Achievement.AchievementItem");
      if (!s_AchievementDataClass)
        s_AchievementDataClass = IL2CPP::Class::Find("Achievement.AchievementData");
      if (!s_AchievementConfigClass)
        s_AchievementConfigClass = IL2CPP::Class::Find("Achievement.AchievementConfig");
      if (!s_AchievementUtilityClass)
        s_AchievementUtilityClass = IL2CPP::Class::Find("Achievement.Utility");

      if (s_AchievementManagerClass) {
        if (!s_GetItemsMethod)
          s_GetItemsMethod = IL2CPP::Class::Utils::GetMethodInfo(s_AchievementManagerClass, "GetItems", 0);
        if (!s_ReInitDataMethod)
          s_ReInitDataMethod = IL2CPP::Class::Utils::GetMethodInfo(s_AchievementManagerClass, "ReInitData", 0);
        if (!s_SaveDataMethod)
          s_SaveDataMethod = IL2CPP::Class::Utils::GetMethodInfo(s_AchievementManagerClass, "SaveData", 0);
        if (!s_FixBugRecheckMethod)
          s_FixBugRecheckMethod = IL2CPP::Class::Utils::GetMethodInfo(s_AchievementManagerClass, "FixBugRecheck", 0);
      }

      if (s_AchievementUtilityClass && !s_GetTimestampMethod)
        s_GetTimestampMethod = IL2CPP::Class::Utils::GetMethodInfo(s_AchievementUtilityClass, "GetCurrentTimeStamp", 0);

      if (s_AchievementItemClass && s_OffItemData < 0) {
        s_OffItemData   = IL2CPP::Class::Utils::GetFieldOffset(s_AchievementItemClass, "_data");
        s_OffItemConfig = IL2CPP::Class::Utils::GetFieldOffset(s_AchievementItemClass, "_config");
      }

      if (s_AchievementDataClass && s_OffDataIsComplete < 0) {
        s_OffDataIsComplete   = IL2CPP::Class::Utils::GetFieldOffset(s_AchievementDataClass, "isComplete");
        s_OffDataCurProgress  = IL2CPP::Class::Utils::GetFieldOffset(s_AchievementDataClass, "currentProgress");
        s_OffDataCompleteTime = IL2CPP::Class::Utils::GetFieldOffset(s_AchievementDataClass, "completeTime");
        s_OffDataIsDirty = IL2CPP::Class::Utils::GetFieldOffset(s_AchievementDataClass, "<isDirty>k__BackingField");
      }

      if (s_AchievementConfigClass && s_OffConfigTarget < 0)
        s_OffConfigTarget = IL2CPP::Class::Utils::GetFieldOffset(s_AchievementConfigClass, "target");
    }

    void RunCompleteAll()
    {
      EnsureResolved();
      if (
        !s_GetItemsMethod || !s_ReInitDataMethod || !s_SaveDataMethod || s_OffItemData < 0 || s_OffItemConfig < 0
        || s_OffDataIsComplete < 0 || s_OffDataCurProgress < 0 || s_OffDataCompleteTime < 0 || s_OffDataIsDirty < 0
        || s_OffConfigTarget < 0
      ) {
        return;
      }

      Unity::il2cppObject* listExc  = nullptr;
      Unity::il2cppObject* itemsObj = IL2CPP::Class::Utils::RuntimeInvoke(s_GetItemsMethod, nullptr, nullptr, &listExc);
      if (listExc || !IsValidPtr(itemsObj))
        return;

      int32_t nowTs = 0;
      if (s_GetTimestampMethod) {
        Unity::il2cppObject* tsExc = nullptr;
        Unity::il2cppObject* tsRes =
          IL2CPP::Class::Utils::RuntimeInvoke(s_GetTimestampMethod, nullptr, nullptr, &tsExc);
        if (!tsExc && IsValidPtr(tsRes))
          nowTs = *reinterpret_cast<const int32_t*>(reinterpret_cast<uintptr_t>(tsRes) + sizeof(Unity::il2cppObject));
      }

      const auto listBase = reinterpret_cast<uintptr_t>(itemsObj);
      const int  size     = *reinterpret_cast<const int*>(listBase + Offsets::CLR::List_size);
      void*      itemsArr = *reinterpret_cast<void**>(listBase + Offsets::CLR::List_items);
      if (size <= 0 || size > 4096 || !IsValidPtr(itemsArr))
        return;

      const auto arrBase      = reinterpret_cast<uintptr_t>(itemsArr);
      const int  arrLen       = *reinterpret_cast<const int*>(arrBase + Offsets::CLR::Array_length);
      const int  count        = std::min(size, arrLen);
      auto**     elements     = reinterpret_cast<void**>(arrBase + Offsets::CLR::Array_data);
      bool       completedAny = false;

      for (int i = 0; i < count; ++i) {
        void* item = elements[i];
        if (!IsValidPtr(item))
          continue;

        const auto itemBase = reinterpret_cast<uintptr_t>(item);
        void*      data     = *reinterpret_cast<void**>(itemBase + s_OffItemData);
        void*      config   = *reinterpret_cast<void**>(itemBase + s_OffItemConfig);
        if (!IsValidPtr(data) || !IsValidPtr(config))
          continue;

        const auto dataBase   = reinterpret_cast<uintptr_t>(data);
        const auto configBase = reinterpret_cast<uintptr_t>(config);

        auto* isCompletePtr   = reinterpret_cast<uint8_t*>(dataBase + s_OffDataIsComplete);
        if (*isCompletePtr != 0)
          continue;

        const int32_t target = *reinterpret_cast<const int32_t*>(configBase + s_OffConfigTarget);
        *reinterpret_cast<int32_t*>(dataBase + s_OffDataCurProgress)  = target;
        *isCompletePtr                                                = 1;
        *reinterpret_cast<int32_t*>(dataBase + s_OffDataCompleteTime) = nowTs;
        *reinterpret_cast<uint8_t*>(dataBase + s_OffDataIsDirty)      = 1;
        completedAny                                                  = true;
      }

      if (!completedAny)
        return;

      Unity::il2cppObject* exc = nullptr;
      IL2CPP::Class::Utils::RuntimeInvoke(s_ReInitDataMethod, nullptr, nullptr, &exc);

      exc = nullptr;
      IL2CPP::Class::Utils::RuntimeInvoke(s_SaveDataMethod, nullptr, nullptr, &exc);

      if (s_FixBugRecheckMethod) {
        exc = nullptr;
        IL2CPP::Class::Utils::RuntimeInvoke(s_FixBugRecheckMethod, nullptr, nullptr, &exc);
      }
    }
  }  // namespace

  void Initialize()
  {
    s_AchievementManagerClass = nullptr;
    s_AchievementItemClass    = nullptr;
    s_AchievementDataClass    = nullptr;
    s_AchievementConfigClass  = nullptr;
    s_AchievementUtilityClass = nullptr;
    s_GetItemsMethod          = nullptr;
    s_ReInitDataMethod        = nullptr;
    s_SaveDataMethod          = nullptr;
    s_FixBugRecheckMethod     = nullptr;
    s_GetTimestampMethod      = nullptr;
    s_OffItemData             = -1;
    s_OffItemConfig           = -1;
    s_OffDataIsComplete       = -1;
    s_OffDataCurProgress      = -1;
    s_OffDataCompleteTime     = -1;
    s_OffDataIsDirty          = -1;
    s_OffConfigTarget         = -1;
  }

  void Uninitialize() { Initialize(); }

  void CompleteAll() { Hooks::QueueMainThread(&RunCompleteAll); }
}  // namespace Features::Unlock::Achievements
