#pragma once

namespace Features::Unlock::BossSkills
{
  void Initialize();
  void Uninitialize();

  // Queues unlocking all Khan (ExSkillNPC) boss skills on Unity's main thread so any
  // boss-skill starting weapon can be equipped without grinding boss parts.
  void UnlockAll();
}  // namespace Features::Unlock::BossSkills
