#ifdef STATE_BINDING
layout(std430, set=0, binding=STATE_BINDING) buffer ReplayState
{
    uint fallbackCount;
    uint selectedCount;
    uint dispatchX;
    uint dispatchY;
    uint dispatchZ;
    uint originalCount;
    uint originalInstances;
    uint retainedInstances;
    uint originalTriangles;
    uint retainedTriangles;
    uint flags;
    uint mergeShift;
    uint slotBegin;
    uint slotEnd;
    uint meshX;
    uint meshY;
    uint meshZ;
} state;
#else
layout(buffer_reference, std430, buffer_reference_align=4) buffer ReplayState
{
    uint fallbackCount;
    uint selectedCount;
    uint dispatchX;
    uint dispatchY;
    uint dispatchZ;
    uint originalCount;
    uint originalInstances;
    uint retainedInstances;
    uint originalTriangles;
    uint retainedTriangles;
    uint flags;
    uint mergeShift;
    uint slotBegin;
    uint slotEnd;
    uint meshX;
    uint meshY;
    uint meshZ;
};

layout(buffer_reference, std430, buffer_reference_align=8) readonly buffer MeshReplayRootArgs
{
    uint64_t recordsAddr;
    uint64_t masksAddr;
    uint64_t offsetsAddr;
    uint64_t outputAddr;
    uint64_t stateAddr;
};
#endif

layout(push_constant) uniform Packet
{
    uint recordBase;
    uint cursorIndex;
    uint maxDrawCount;
    uint collectStats;
    uint mergeShift;
    uint emit;
    uint64_t rootArgsAddr;
} packet;

uint wordsPerSlot() { return 256u; }
