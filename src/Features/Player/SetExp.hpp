#pragma once

namespace Features::Player::SetExp
{
  void Initialize();
  void Uninitialize();

  int GetLevel();
  int GetMaxLevel();
  int GetExp();
  int GetPendingExp();
  int GetExpToNextLevel();
  int GetExpToMaxLevel();
  void AddExp(int amount);

}  // namespace Features::Player::SetExp
