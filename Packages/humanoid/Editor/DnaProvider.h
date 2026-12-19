#pragma once

#include <cstddef>
#include <cstdint>

namespace GameEngine::Humanoid
{
// Optional local codec ABI. Buffers belong to the caller for the duration of each call.
// Mesh order is head, teeth, left eye, right eye. Positions are Y-up centimeters.
struct DnaVertex
{
    float X, Y, Z, Nx, Ny, Nz, U, V;
};

using ReceiveMesh = bool (*)(void*, const DnaVertex*, size_t, const uint32_t*, size_t);
using AdjustPoint = void (*)(void*, float*, float*, float*);
using ReceiveBytes = void (*)(void*, const void*, size_t);
using ReadDna = bool (*)(const void*, size_t, void*, ReceiveMesh);
using WriteDna = bool (*)(const void*, size_t, void*, AdjustPoint, ReceiveBytes);
}
