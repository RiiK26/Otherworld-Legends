#pragma once

namespace Features::Unlock::Statues
{
  void Initialize();
  void Uninitialize();

  // Queues unlocking all Achievement Room statues (Boss, Monster Lv3, and Special/Anniversary)
  // on Unity's main thread.
  void UnlockAll();

  // Queues unlocking all Achievement Room floor/room scenes (DataManager.FloorSkinConfigData)
  // on Unity's main thread.
  void UnlockAllRoomScenes();
}  // namespace Features::Unlock::Statues
