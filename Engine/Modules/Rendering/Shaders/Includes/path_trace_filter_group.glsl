// Keep nearby reprojection and wavelet taps in cache by walking
// vertical strips. The final strip can be narrower than the others.
uvec2 PtFilterGroup(uint columns)
{
    uint linear = gl_WorkGroupID.y * gl_NumWorkGroups.x + gl_WorkGroupID.x;
    uint span = columns * gl_NumWorkGroups.y;
    uint start = (linear / span) * columns;
    uint offset = linear % span;
    uint width = min(columns, gl_NumWorkGroups.x - start);
    return uvec2(start + offset % width, offset / width);
}
