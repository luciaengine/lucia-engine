// The caller sets GE_SCAN_TYPE, kCapacity and shared GE_SCAN_TYPE sScan[kCapacity].
// One lane per element. Every lane calls this function after it fills its slot.
void ScanSharedInclusive(uint lane)
{
    barrier();
    for (uint offset = 1u; offset < kCapacity; offset <<= 1u)
    {
        GE_SCAN_TYPE addend = lane >= offset ? sScan[lane - offset] : GE_SCAN_TYPE(0);
        barrier();
        sScan[lane] += addend;
        barrier();
    }
}
