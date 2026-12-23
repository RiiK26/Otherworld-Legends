#pragma once

#include <cstdint>

namespace Features::Player::AsuraPower
{
  constexpr int32_t kMaxPoints = 50000;

  void Initialize();
  void Uninitialize();

  int32_t GetPoints();
  void SetPoints(int32_t points);
  void AddPoints(int32_t delta);
  void MaxPoints();
  void UnlockAllSchemes();
}  // namespace Features::Player::AsuraPower
