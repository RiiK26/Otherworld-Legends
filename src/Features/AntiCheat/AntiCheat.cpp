/*
 * AntiCheat.cpp — Otherworld Legends
 *
 * The game has a Archive/PlayerArchive.isCheated static flag at offset 0x11.
 * We suppress it by continuously setting it to false.
 */

#include "AntiCheat.hpp"
#include "../../Modules/Hooks/Offsets.hpp"
#include "../../Modules/Il2CppResolver/IL2CPP_Resolver.hpp"  // IWYU pragma: keep
#include <cstdint>

namespace Features
{
  namespace AntiCheat
  {
    static void* s_PlayerArchiveClass = nullptr;

    static bool IsValidPtr(const void* p) { return p && (uintptr_t) p >= 0x10000; }

    static void ResolveClass()
    {
      s_PlayerArchiveClass = IL2CPP::Class::Find("Archive/PlayerArchive");
      if (!s_PlayerArchiveClass)
        s_PlayerArchiveClass = IL2CPP::Class::Find("Archive.PlayerArchive");
      if (!s_PlayerArchiveClass)
        s_PlayerArchiveClass = IL2CPP::Class::Find("PlayerArchive");
    }

    static void* GetPlayerArchiveStaticFields()
    {
      if (!s_PlayerArchiveClass) {
        static int s_RetryCounter = 0;
        if ((++s_RetryCounter % 60) != 1)
          return nullptr;
        ResolveClass();
        if (!s_PlayerArchiveClass)
          return nullptr;
      }

      void* staticFields = *(void**) ((uintptr_t) s_PlayerArchiveClass + Offsets::Class_staticFields);
      if (!IsValidPtr(staticFields))
        return nullptr;

      return staticFields;
    }

    void OnTick()
    {
      void* staticFields = GetPlayerArchiveStaticFields();
      if (staticFields) {
        bool* ptr = (bool*) ((uintptr_t) staticFields + Offsets::PlayerArchive_isCheated);
        if (*ptr != false) {
          *ptr = false;
        }
      }
    }

    void Initialize() { ResolveClass(); }

    void Uninitialize() { }
  }  // namespace AntiCheat
}  // namespace Features
