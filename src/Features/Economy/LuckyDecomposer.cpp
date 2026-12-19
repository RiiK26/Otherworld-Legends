/*
 * LuckyDecomposer.cpp — Otherworld Legends
 *
 * Forces the lobby DecompositionMachine (Sapphire/Ruby -> Soul Stone) to always
 * roll its maximum 1.4x lucky payout by setting DecompositionMachine.percentArray
 * entries to 1.0f. Original pre-rolled values are backed up and restored when
 * toggled off or unloaded.
 */

#include "LuckyDecomposer.hpp"
#include "../../Modules/Hooks/Offsets.hpp"
#include "../../Modules/Il2CppResolver/IL2CPP_Resolver.hpp"  // IWYU pragma: keep
#include "../../Modules/Menu/Menu.hpp"
#include <cstdint>

namespace Features::Economy::LuckyDecomposer
{
  namespace
  {
    constexpr int kMaxTrackedSlots = 64;

    void* s_DecompClass            = nullptr;
    void* s_PatchedArray           = nullptr;
    int   s_PatchedLen             = 0;
    float s_OriginalValues[kMaxTrackedSlots]{};
    bool  s_WasActive = false;

    bool IsValidPtr(const void* p) { return p && reinterpret_cast<uintptr_t>(p) >= 0x10000; }

    void* GetPercentArray(bool allowResolve)
    {
      if (!s_DecompClass) {
        if (!allowResolve)
          return nullptr;
        static int s_RetryCounter = 0;
        if ((++s_RetryCounter % 60) != 1)
          return nullptr;
        s_DecompClass = IL2CPP::Class::Find("DecompositionMachine");
        if (!s_DecompClass)
          return nullptr;
      }

      void* staticFields =
        *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(s_DecompClass) + Offsets::Class_staticFields);
      if (!IsValidPtr(staticFields))
        return nullptr;

      void* singleton =
        *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(staticFields) + Offsets::CLR::FirstStaticField);
      if (!IsValidPtr(singleton))
        return nullptr;

      void* percentArray =
        *reinterpret_cast<void**>(reinterpret_cast<uintptr_t>(singleton) + Offsets::DecompositionMachine_percentArray);
      if (!IsValidPtr(percentArray))
        return nullptr;

      return percentArray;
    }

    void RestoreIfMatching(void* percentArray)
    {
      if (!IsValidPtr(percentArray) || percentArray != s_PatchedArray || s_PatchedLen <= 0)
        return;

      int len = *reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(percentArray) + Offsets::CLR::Array_length);
      if (len != s_PatchedLen || len > kMaxTrackedSlots)
        return;

      float* data = reinterpret_cast<float*>(reinterpret_cast<uintptr_t>(percentArray) + Offsets::CLR::Array_data);
      for (int i = 0; i < len; ++i) {
        if (data[i] != s_OriginalValues[i])
          data[i] = s_OriginalValues[i];
      }
    }
  }  // namespace

  void OnTick()
  {
    const bool bActive = Menu::Config.bLuckyDecomposer;
    if (!bActive && !s_WasActive)
      return;

    if (bActive) {
      void* percentArray = GetPercentArray(true);
      if (!percentArray)
        return;

      // Fast-path: percentArray is allocated once per lobby load in DecompositionMachine.Start()
      if (percentArray == s_PatchedArray) {
        s_WasActive = true;
        return;
      }

      int len = *reinterpret_cast<int*>(reinterpret_cast<uintptr_t>(percentArray) + Offsets::CLR::Array_length);
      if (len <= 0 || len > kMaxTrackedSlots)
        return;

      float* data = reinterpret_cast<float*>(reinterpret_cast<uintptr_t>(percentArray) + Offsets::CLR::Array_data);
      for (int i = 0; i < len; ++i) {
        s_OriginalValues[i] = data[i];
        if (data[i] != 1.0f)
          data[i] = 1.0f;
      }

      s_PatchedArray = percentArray;
      s_PatchedLen   = len;
      s_WasActive    = true;
    }
    else if (s_WasActive) {
      if (void* percentArray = GetPercentArray(false)) {
        RestoreIfMatching(percentArray);
      }
      s_PatchedArray = nullptr;
      s_PatchedLen   = 0;
      s_WasActive    = false;
    }
  }

  void Initialize()
  {
    s_DecompClass  = IL2CPP::Class::Find("DecompositionMachine");
    s_PatchedArray = nullptr;
    s_PatchedLen   = 0;
    s_WasActive    = false;
  }

  void Uninitialize()
  {
    if (s_WasActive) {
      if (void* percentArray = GetPercentArray(false)) {
        RestoreIfMatching(percentArray);
      }
    }
    s_DecompClass  = nullptr;
    s_PatchedArray = nullptr;
    s_PatchedLen   = 0;
    s_WasActive    = false;
  }
}  // namespace Features::Economy::LuckyDecomposer
