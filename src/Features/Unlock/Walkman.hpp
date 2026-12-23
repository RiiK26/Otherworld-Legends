#pragma once

namespace Features::Unlock::Walkman
{
  void Initialize();
  void Uninitialize();

  // Queues repairing the lobby Walkman (if needed) and unlocking all music tapes on Unity's main thread.
  void UnlockAll();
}  // namespace Features::Unlock::Walkman
