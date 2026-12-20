// Decay can clear a slot before another live entry in the same probe range.
// Keys only transition from empty to occupied until the next decay dispatch.
// Search past holes before claiming the first one, then recheck on contention.
uint PtClaimCacheSlot(uint base, uint start, uint tag, uint probes)
{
    uint empty = 0u;
    for (uint probe = 0u; probe < probes; ++probe)
    {
        uint slot = base + ((start + probe) & kRadCacheMask);
        uint key = atomicAdd(ge_ptRadCache[slot].KeyAndFrameRgb.x, 0u);
        if (key == tag)
            return slot;
        if (key == 0u)
            empty |= 1u << probe;
    }
    while (empty != 0u)
    {
        uint slot = base + ((start + uint(findLSB(empty))) & kRadCacheMask);
        uint old = atomicCompSwap(ge_ptRadCache[slot].KeyAndFrameRgb.x, 0u, tag);
        if (old == 0u || old == tag)
            return slot;
        empty &= empty - 1u;
    }
    return 0xffffffffu;
}
