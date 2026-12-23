/*
 * Walkman.cpp — Otherworld Legends
 *
 * Unlocks all lobby Walkman music tapes (AlbumConfig/AlbumName) in
 * Archive/PlayerArchive.ResourceDic under ResourceTag::Album, repairs the
 * Walkman (HasFixedWalkMan = true) if not yet unlocked via Builder Cat, and
 * syncs Tape Collector achievements via AchievementManager.FixBugRecheck().
 */

#include "Walkman.hpp"
#include "../../Modules/Hooks/Hooks.hpp"                     // IWYU pragma: keep
#include "../../Modules/Hooks/Offsets.hpp"
#include "../../Modules/Il2CppResolver/IL2CPP_Resolver.hpp"  // IWYU pragma: keep

#include <cstdint>

namespace Features::Unlock::Walkman
{
  namespace
  {
    Unity::il2cppClass* s_PlayerArchiveClass          = nullptr;
    Unity::il2cppClass* s_ArchiveUtilityClass         = nullptr;
    Unity::il2cppClass* s_AlbumNameEnumClass          = nullptr;
    Unity::il2cppClass* s_SystemEnumClass             = nullptr;
    Unity::il2cppClass* s_AchievementManagerClass     = nullptr;

    Unity::il2cppMethodInfo* s_GetResourceDicMethod   = nullptr;
    Unity::il2cppMethodInfo* s_GetHasFixedWalkMan     = nullptr;
    Unity::il2cppMethodInfo* s_SetHasFixedWalkMan     = nullptr;
    Unity::il2cppMethodInfo* s_IsResourceExistMethod  = nullptr;
    Unity::il2cppMethodInfo* s_SetResourceCountMethod = nullptr;
    Unity::il2cppMethodInfo* s_EnumGetNamesMethod     = nullptr;
    Unity::il2cppMethodInfo* s_FixBugRecheckMethod    = nullptr;

    bool IsValidPtr(const void* p) { return p && reinterpret_cast<uintptr_t>(p) >= 0x10000; }

    void EnsureResolved()
    {
      if (!s_PlayerArchiveClass)
        s_PlayerArchiveClass = IL2CPP::Class::Find("Archive/PlayerArchive");
      if (!s_ArchiveUtilityClass)
        s_ArchiveUtilityClass = IL2CPP::Class::Find("ArchiveUtility");
      if (!s_AlbumNameEnumClass)
        s_AlbumNameEnumClass = IL2CPP::Class::Find("AlbumConfig/AlbumName");
      if (!s_SystemEnumClass)
        s_SystemEnumClass = IL2CPP::Class::Find("System.Enum");
      if (!s_AchievementManagerClass)
        s_AchievementManagerClass = IL2CPP::Class::Find("AchievementManager");

      if (s_PlayerArchiveClass) {
        if (!s_GetResourceDicMethod)
          s_GetResourceDicMethod = IL2CPP::Class::Utils::GetMethodInfo(s_PlayerArchiveClass, "get_ResourceDic", 0);
        if (!s_GetHasFixedWalkMan)
          s_GetHasFixedWalkMan = IL2CPP::Class::Utils::GetMethodInfo(s_PlayerArchiveClass, "get_HasFixedWalkMan", 0);
        if (!s_SetHasFixedWalkMan)
          s_SetHasFixedWalkMan = IL2CPP::Class::Utils::GetMethodInfo(s_PlayerArchiveClass, "set_HasFixedWalkMan", 1);
      }

      if (s_ArchiveUtilityClass) {
        if (!s_IsResourceExistMethod)
          s_IsResourceExistMethod = IL2CPP::Class::Utils::GetMethodInfo(s_ArchiveUtilityClass, "IsResourceExist", 3);
        if (!s_SetResourceCountMethod)
          s_SetResourceCountMethod = IL2CPP::Class::Utils::GetMethodInfo(s_ArchiveUtilityClass, "SetResourceCount", 4);
      }

      if (s_SystemEnumClass && !s_EnumGetNamesMethod)
        s_EnumGetNamesMethod = IL2CPP::Class::Utils::GetMethodInfo(s_SystemEnumClass, "GetNames", 1);

      if (s_AchievementManagerClass && !s_FixBugRecheckMethod)
        s_FixBugRecheckMethod = IL2CPP::Class::Utils::GetMethodInfo(s_AchievementManagerClass, "FixBugRecheck", 0);
    }

    void RunUnlockAll()
    {
      EnsureResolved();
      if (!s_GetResourceDicMethod || !s_SetResourceCountMethod || !s_AlbumNameEnumClass || !s_EnumGetNamesMethod) {
        return;
      }

      // Repair Walkman if not yet unlocked
      if (s_GetHasFixedWalkMan && s_SetHasFixedWalkMan) {
        Unity::il2cppObject* exc   = nullptr;
        Unity::il2cppObject* fixed = IL2CPP::Class::Utils::RuntimeInvoke(s_GetHasFixedWalkMan, nullptr, nullptr, &exc);
        bool                 isFixed =
          (!exc && IsValidPtr(fixed)
           && *reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(fixed) + sizeof(Unity::il2cppObject)) != 0);
        if (!isFixed) {
          bool                 val       = true;
          void*                params[1] = {&val};
          Unity::il2cppObject* setExc    = nullptr;
          IL2CPP::Class::Utils::RuntimeInvoke(s_SetHasFixedWalkMan, nullptr, params, &setExc);
        }
      }

      Unity::il2cppObject* dicExc = nullptr;
      Unity::il2cppObject* resourceDic =
        IL2CPP::Class::Utils::RuntimeInvoke(s_GetResourceDicMethod, nullptr, nullptr, &dicExc);
      if (dicExc || !IsValidPtr(resourceDic))
        return;

      Unity::il2cppObject* enumSysType = IL2CPP::Class::GetSystemType(s_AlbumNameEnumClass);
      if (!IsValidPtr(enumSysType))
        return;

      void*                nameParams[1] = {enumSysType};
      Unity::il2cppObject* namesExc      = nullptr;
      Unity::il2cppObject* namesArr =
        IL2CPP::Class::Utils::RuntimeInvoke(s_EnumGetNamesMethod, nullptr, nameParams, &namesExc);
      if (namesExc || !IsValidPtr(namesArr))
        return;

      const auto arrBase = reinterpret_cast<uintptr_t>(namesArr);
      const int  arrLen  = *reinterpret_cast<const int*>(arrBase + Offsets::CLR::Array_length);
      if (arrLen <= 0 || arrLen > 1024)
        return;

      auto**  names       = reinterpret_cast<void**>(arrBase + Offsets::CLR::Array_data);
      int32_t tag         = Offsets::ResourceTag::Album;
      int32_t unlockCount = 1;
      bool    unlockedAny = false;

      for (int i = 0; i < arrLen; ++i) {
        void* tapeName = names[i];
        if (!IsValidPtr(tapeName))
          continue;

        if (s_IsResourceExistMethod) {
          void*                chkParams[3] = {resourceDic, &tag, tapeName};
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

        void*                setParams[4] = {resourceDic, &tag, tapeName, &unlockCount};
        Unity::il2cppObject* setExc       = nullptr;
        IL2CPP::Class::Utils::RuntimeInvoke(s_SetResourceCountMethod, nullptr, setParams, &setExc);
        if (!setExc)
          unlockedAny = true;
      }

      if (unlockedAny && s_FixBugRecheckMethod) {
        Unity::il2cppObject* achExc = nullptr;
        IL2CPP::Class::Utils::RuntimeInvoke(s_FixBugRecheckMethod, nullptr, nullptr, &achExc);
      }
    }
  }  // namespace

  void Initialize()
  {
    s_PlayerArchiveClass      = nullptr;
    s_ArchiveUtilityClass     = nullptr;
    s_AlbumNameEnumClass      = nullptr;
    s_SystemEnumClass         = nullptr;
    s_AchievementManagerClass = nullptr;
    s_GetResourceDicMethod    = nullptr;
    s_GetHasFixedWalkMan      = nullptr;
    s_SetHasFixedWalkMan      = nullptr;
    s_IsResourceExistMethod   = nullptr;
    s_SetResourceCountMethod  = nullptr;
    s_EnumGetNamesMethod      = nullptr;
    s_FixBugRecheckMethod     = nullptr;
  }

  void Uninitialize() { Initialize(); }

  void UnlockAll() { Hooks::QueueMainThread(&RunUnlockAll); }
}  // namespace Features::Unlock::Walkman
