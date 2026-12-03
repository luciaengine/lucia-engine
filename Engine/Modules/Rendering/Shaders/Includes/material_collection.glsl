// The key, mask and linear probe match MaterialCollectionOverrides::Set.
vec4 GE_MaterialCollectionValue(uvec2 key, vec4 authoredDefault)
{
    uint mask = uint(Light.uCollectionEntries.length() / 2 - 1);
    for (uint probe = 0u; probe <= mask; ++probe)
    {
        uint slot = ((key.x + probe) & mask) * 2u;
        uvec4 header = Light.uCollectionEntries[slot];
        if (header.z == 0u)
            break;
        if (all(equal(header.xy, key)))
            return uintBitsToFloat(Light.uCollectionEntries[slot + 1u]);
    }
    return authoredDefault;
}
