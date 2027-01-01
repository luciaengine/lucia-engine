using GameEngine.Scripting;
using NUnit.Framework;

namespace GameEngine.ManagedBindingTests;

/// <summary>Exercise the generated table and the fog record against the loaded native engine.</summary>
[NonParallelizable]
public class DeviceProfileBindingTests
{
    /// <summary>A stale table hash prevents even the first read from reaching the engine.</summary>
    [Test]
    public void ReadsActiveTierAndFogFromNativeProfile()
    {
        Assert.That(Enum.IsDefined(DeviceProfile.GetActiveTier()), Is.True);
        Assert.That(DeviceProfile.GetActiveVolumetricFogSettings().FroxelLighting, Is.LessThanOrEqualTo(1));
    }
}
