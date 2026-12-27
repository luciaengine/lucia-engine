using System.Runtime.InteropServices;
using GameEngine.Scripting;

namespace Lucia.Ravine;

/// <summary>Native layout mirror of <c>GameEngine::Components::RavineGorge</c>.</summary>
[StructLayout(LayoutKind.Explicit, Size = 24)]
[BuiltInComponent("RavineGorge")]
public partial struct RavineGorge : IComponent
{
    public RavineGorge()
    {
        Enabled = true;
        RenderInSceneView = true;
        Paused = false;
        IncludeSky = true;
        UpstreamFilmicLook = false;
        ResolutionScale = 0.75f;
        PlaybackSpeed = 1.0f;
        ExposureScale = 1.0f;
        ResetRequestNonce = 0u;
    }

    [FieldOffset(0)] public bool Enabled;
    [FieldOffset(1)] public bool RenderInSceneView;
    [FieldOffset(2)] public bool Paused;
    [FieldOffset(3)] public bool IncludeSky;
    [FieldOffset(4)] public bool UpstreamFilmicLook;
    [FieldOffset(8)] public float ResolutionScale;
    [FieldOffset(12)] public float PlaybackSpeed;
    [FieldOffset(16)] public float ExposureScale;
    [FieldOffset(20)] public uint ResetRequestNonce;
}
