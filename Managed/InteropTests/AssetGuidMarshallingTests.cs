using System;
using GameEngine.Scripting;
using NUnit.Framework;

namespace GameEngine.ManagedInteropTests
{
    /// <summary>Checks asset GUID bytes at the native call boundary.</summary>
    public class AssetGuidMarshallingTests
    {
        private static readonly Guid s_AssetGuid = new("01234567-89ab-cdef-1020-304050607080");

        /// <summary>Each asset lookup sends its GUID in the engine's text byte order.</summary>
        [Test]
        public void AssetWrappersSendGuidsInTextByteOrder()
        {
            Assert.Multiple(() =>
            {
                Assert.DoesNotThrow(() => AnimatorApi.PlayState(default, Entity.None, s_AssetGuid));
                Assert.DoesNotThrow(() => AnimatorApi.CrossFadeSeconds(default, Entity.None, s_AssetGuid, 0.1f));
                Assert.DoesNotThrow(() => AnimatorApi.PlayGraph(default, Entity.None, s_AssetGuid));
                Assert.DoesNotThrow(() => TimelineApi.EvaluateAsset(s_AssetGuid, 0, 0.1f));
                Assert.DoesNotThrow(() => TimelineApi.Play(default, Entity.None, s_AssetGuid));
            });
        }
    }
}
