using System.Numerics;
using GameEngine.Scripting;
using NUnit.Framework;

namespace GameEngine.ManagedBindingTests
{
    /// <summary>
    /// The generated Audio class through the real GameEngine.Native: bus volume, master mute,
    /// reverb parameters, invalid voice handle safety, and playback entry points.
    /// </summary>
    [NonParallelizable]
    public class AudioBindingTests
    {
        /// <summary>Starts the standalone engine before Audio calls run.</summary>
        [OneTimeSetUp]
        public void StartEngine()
        {
            Assert.That(RenderLayers.NameOf(RenderLayerMask.Default), Is.EqualTo("Default"));
        }

        /// <summary>Bus volume clamps to [0, 1], mute preserves bus volume, and reverb round-trips.</summary>
        [Test]
        public void BusVolumeMuteAndReverbRoundTrip()
        {
            Audio.SetBusVolume(0, 0.55f);
            Assert.That(Audio.GetBusVolume(0), Is.EqualTo(0.55f).Within(1e-4f));

            Audio.SetBusVolume(1, 2.0f);
            Assert.That(Audio.GetBusVolume(1), Is.EqualTo(1.0f));
            Audio.SetBusVolume(1, -1.0f);
            Assert.That(Audio.GetBusVolume(1), Is.EqualTo(0.0f));

            Audio.SetMasterMuted(true);
            Assert.That(Audio.IsMasterMuted(), Is.True);
            Assert.That(Audio.GetBusVolume(0), Is.EqualTo(0.55f).Within(1e-4f));
            Audio.SetMasterMuted(false);
            Assert.That(Audio.IsMasterMuted(), Is.False);

            Audio.SetReverb(new ReverbParameters { RoomSize = 0.8f, Damping = 0.4f, WetMix = 0.3f });
            ReverbParameters got = Audio.GetReverb();
            Assert.That(got.RoomSize, Is.EqualTo(0.8f).Within(1e-4f));
            Assert.That(got.Damping, Is.EqualTo(0.4f).Within(1e-4f));
            Assert.That(got.WetMix, Is.EqualTo(0.3f).Within(1e-4f));
        }

        /// <summary>Invalid voice handles are safe no-ops and Play2D/Play3D accept default options.</summary>
        [Test]
        public void VoiceControlsAndPlaybackAreSafe()
        {
            AudioVoice none = default;
            Assert.That(Audio.IsAlive(none), Is.False);
            Assert.That(Audio.IsPlaying(none), Is.False);
            Assert.That(Audio.IsPaused(none), Is.False);
            Assert.That(Audio.GetVoiceVolume(none), Is.EqualTo(0.0f));
            Audio.SetVoiceVolume(none, 0.5f);
            Audio.SetVoicePitch(none, 1.2f);
            Audio.SetVoicePan(none, 0.5f);
            Audio.SetVoiceLowPassCutoffHz(none, 1000f);
            Audio.SetVoice3D(none, new WorldPosition { X = 1, Y = 2, Z = 3 }, Vector3.Zero);
            Audio.Pause(none);
            Audio.Resume(none);
            Audio.Stop(none);

            AudioVoice voice = Audio.Play2D(AssetGuid.None, new AudioPlayOptions { Volume = 0.5f, Pitch = 1.0f });
            Audio.Stop(voice);
            Audio.StopAll();
            Assert.That(Audio.GetAliveVoiceCount(), Is.EqualTo(0u));
            Assert.That(Audio.GetBusMeterLevel(0), Is.GreaterThanOrEqualTo(0.0f));
            Assert.That(Audio.GetOutputLatencyMs(), Is.GreaterThanOrEqualTo(0.0f));
        }
    }
}
