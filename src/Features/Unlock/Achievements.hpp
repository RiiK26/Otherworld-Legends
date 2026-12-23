#pragma once

namespace Features::Unlock::Achievements
{
  void Initialize();
  void Uninitialize();

  // Queues completing all achievements on Unity's main thread, persisting in a single save,
  // and syncing achievement skins & Steam achievements.
  void CompleteAll();
}  // namespace Features::Unlock::Achievements
