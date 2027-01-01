vec2 GE_ImpostorClampTile(vec2 uv, vec4 rect, float gridSize, vec2 inset)
{
    vec2 tile = clamp(uv * gridSize - rect.xy, inset, rect.zw - inset);
    return (rect.xy + tile) / gridSize;
}

// Project the card's position gradients onto this atlas frame. The frame choice can
// vary across a quad, so only take screen derivatives before selecting frames.
void GE_ImpostorFrameGradients(vec4 rect, vec3 direction, vec3 offsetDx, vec3 offsetDy, float gridSize,
                               out vec2 gradX, out vec2 gradY)
{
    vec3 right;
    vec3 up;
    GE_ImpostorFrameAxes(direction, right, up);
    vec2 scale = (0.5 * rect.zw) / gridSize;
    gradX = vec2(dot(offsetDx, right), -dot(offsetDx, up)) * scale;
    gradY = vec2(dot(offsetDy, right), -dot(offsetDy, up)) * scale;
}
