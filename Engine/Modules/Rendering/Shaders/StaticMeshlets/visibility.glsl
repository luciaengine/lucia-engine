// The previous and current tables belong to one view. A collision loses a history
// hit. Late recovery always tests current depth before dropping any geometry.
shared uint emitLeaf;
uint Mix(uint x)
{
    x ^= x >> 16;
    x *= 0x7feb352du;
    x ^= x >> 15;
    x *= 0x846ca68bu;
    return x ^ (x >> 16);
}
layout(buffer_reference, std430, buffer_reference_align=4) buffer HistoryWords { uint items[]; };
#ifdef GE_MESHLET_LATE
layout(set=2,binding=0) uniform sampler2D leafDepth;

bool Occluded(InstanceData instance, Words words, uint range)
{
    if (Cam.uShadowPass.w < 0.0) return false;
    vec3 lo = vec3(uintBitsToFloat(words.words[range]), uintBitsToFloat(words.words[range+1u]),
                   uintBitsToFloat(words.words[range+2u]));
    vec3 hi = vec3(uintBitsToFloat(words.words[range+4u]), uintBitsToFloat(words.words[range+5u]),
                   uintBitsToFloat(words.words[range+6u]));
    vec2 uvMin = vec2(1.0), uvMax = vec2(0.0);
    float nearest = 0.0;
    for (uint corner=0u; corner<8u; ++corner)
    {
        vec3 p = mix(lo,hi,notEqual(uvec3(corner) & uvec3(1,2,4), uvec3(0)));
        vec4 world = instance.modelMatrix * vec4(p,1.0);
        vec3 full, relative;
        vec4 clip = GE_ClipFromSectorLocal(world.xyz,instance.sector,full,relative);
        if (!(clip.w > 0.0 && clip.z > 0.0 && clip.z < clip.w)) return false;
        vec3 ndc = clip.xyz / clip.w;
        vec2 uv = ndc.xy * vec2(0.5,-0.5) + 0.5;
        uvMin = min(uvMin,uv);
        uvMax = max(uvMax,uv);
        nearest = max(nearest,ndc.z);
    }
    ivec2 extent = textureSize(leafDepth,0);
    vec2 margin = 1.0 / vec2(extent);
    if (any(lessThan(uvMin,margin)) || any(greaterThan(uvMax,1.0-margin))) return false;
    uvMin -= margin;
    uvMax += margin;
    vec2 rect = (uvMax-uvMin)*vec2(extent);
    int level = clamp(int(ceil(log2(max(max(rect.x,rect.y),1.0)))),0,textureQueryLevels(leafDepth)-1);
    ivec2 size = textureSize(leafDepth,level);
    ivec2 first = ivec2(floor(uvMin*vec2(extent))) >> level;
    ivec2 last = ivec2(floor(uvMax*vec2(extent))) >> level;
    if (any(greaterThanEqual(last,size)) || any(greaterThan(last-first,ivec2(1)))) return false;
    float farthest = min(min(texelFetch(leafDepth,first,level).r,texelFetch(leafDepth,last,level).r),
                         min(texelFetch(leafDepth,ivec2(first.x,last.y),level).r,
                             texelFetch(leafDepth,ivec2(last.x,first.y),level).r));
    return nearest + 1e-6 < farthest;
}
#endif

bool ShouldDrawLeaf(InstanceData instance, Words topology, uint range, uint triangles)
{
    uint key = Mix(instance.instanceIndex ^ Mix(range) ^ Mix(uint(pc_inst.ge_indexAddress >> 32)) ^
                   Mix(uint(pc_inst.ge_indexAddress)) ^ Mix(draw.vertexOffset));
    uint index = key & 65535u;
    uint previous = HistoryWords(pc_inst.ge_previousHistory).items[index];
    uint expected = Mix(key ^ pc_inst.ge_previousEpoch) | 2u;
    bool hit = pc_inst.ge_previousEpoch != 0u && (previous | 1u) == (expected | 1u);
    bool early = !hit || (previous & 1u) != 0u;
#ifdef GE_MESHLET_LATE
    bool visible = !Occluded(instance,topology,range);
    uint signature = (Mix(key ^ pc_inst.ge_currentEpoch) | 2u) & ~1u;
    atomicExchange(HistoryWords(pc_inst.ge_currentHistory).items[index], signature | uint(visible));
    bool replayed = pc_inst.ge_recoveryOnly != 0u && early;
    bool submit = visible && !replayed;
    HistoryWords counts = HistoryWords(pc_inst.ge_statistics);
    atomicAdd(counts.items[0],1u);
    if (visible) atomicAdd(counts.items[1],1u);
    if (!visible && !replayed) atomicAdd(counts.items[2],triangles);
    if (!hit) atomicAdd(counts.items[3],1u);
    if (replayed || submit) atomicAdd(counts.items[4],1u);
    if (submit) atomicAdd(counts.items[5],1u);
    return submit;
#else
    return early;
#endif
}
