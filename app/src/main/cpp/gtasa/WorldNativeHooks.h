#pragma once

#include <cstdint>

namespace WorldRPG::Gta {
void InstallWorldNativeHooks(void* gtasaHandle);
// World bone matrix of a ped (rows right, forward, up, position) read on the calling thread. Game thread only: the
// per-frame attachment hook uses it. Lua goes through WorldNative::GetElementBoneMatrix, which queues to the game thread.
bool ReadElementBoneMatrixOnGameThread(uint32_t id, int32_t bone, float outMat[16]);
}
