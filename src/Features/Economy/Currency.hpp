#pragma once

#include <cstddef>
#include <cstdint>

namespace Features
{
  namespace Currency
  {
    constexpr int32_t kMaxCurrencyValue = 99999;

    enum class CurrencyType : size_t
    {
      SoulStone = 0,
      BlueStone,
      RedStone,
      WeaponUpgradeTicket,
      RebornCard,
      Fertilizer,
      ProbationTicket,
      UniversalHeroFragment,
      SkinFragment,
      PetFood,
      PetToy,
      MiragePassKey,
      PurificationSolution,
      GachaCoin,
      SeasonCoin,
      Count
    };

    void Initialize();
    void Uninitialize();
    void OnTick();
    int32_t GetCurrency(CurrencyType type);
    void SetCurrency(CurrencyType type, int32_t amount);
    void AddCurrency(CurrencyType type, int32_t delta);
  }  // namespace Currency
}  // namespace Features
