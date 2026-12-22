using GameEngine.Scripting;
using NUnit.Framework;

namespace GameEngine.ManagedBindingTests
{
    /// <summary>
    /// The generated Assets class through the real GameEngine.Native: path resolution, existence,
    /// residency status, async request, and unload safety for unknown or null GUIDs.
    /// </summary>
    [NonParallelizable]
    public class AssetsBindingTests
    {
        /// <summary>Starts the standalone engine before Assets calls run.</summary>
        [OneTimeSetUp]
        public void StartEngine()
        {
            Assert.That(RenderLayers.NameOf(RenderLayerMask.Default), Is.EqualTo("Default"));
        }

        /// <summary>Unknown paths and null GUIDs report NotFound and refuse load/unload cleanly.</summary>
        [Test]
        public void UnknownAndNullAssetsFailClosed()
        {
            Assert.That(Assets.ResolvePath("Does/Not/Exist.asset"), Is.EqualTo(AssetGuid.None));
            Assert.That(Assets.GetPath(AssetGuid.None), Is.EqualTo(string.Empty));
            Assert.That(Assets.Exists(AssetGuid.None), Is.False);
            Assert.That(Assets.IsLoaded(AssetGuid.None), Is.False);
            Assert.That(Assets.GetStatus(AssetGuid.None), Is.EqualTo(AssetLoadStatus.NotFound));
            Assert.That(Assets.RequestLoad(AssetGuid.None), Is.False);
            Assert.That(Assets.Unload(AssetGuid.None), Is.False);
        }
    }
}
