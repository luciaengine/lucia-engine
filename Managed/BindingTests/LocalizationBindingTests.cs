using GameEngine.Scripting;
using NUnit.Framework;

namespace GameEngine.ManagedBindingTests
{
    /// <summary>
    /// The generated Localization class through the real GameEngine.Native: JSON table loading,
    /// locale switching, key resolution, fallback behavior, and English display names.
    /// </summary>
    [NonParallelizable]
    public class LocalizationBindingTests
    {
        /// <summary>Starts the standalone engine before Localization calls run.</summary>
        [OneTimeSetUp]
        public void StartEngine()
        {
            Assert.That(RenderLayers.NameOf(RenderLayerMask.Default), Is.EqualTo("Default"));
        }

        /// <summary>Loads a small inline JSON catalog, switches locales, and resolves keys with fallback.</summary>
        [Test]
        public void LoadSwitchLocaleAndResolve()
        {
            const string catalogJson =
                """
                {
                  "en": { "menu.play": "Play" },
                  "fr": { "menu.play": "Jouer" }
                }
                """;
            Assert.That(Localization.LoadJson(catalogJson), Is.True);
            Assert.That(Localization.SetLocale("en"), Is.True);
            Assert.That(Localization.GetLocale(), Is.EqualTo("en"));
            Assert.That(Localization.ResolveKey("menu.play", "Fallback"), Is.EqualTo("Play"));

            Assert.That(Localization.SetLocale("fr"), Is.True);
            Assert.That(Localization.Resolve(StringId.Of("menu.play"), "Fallback"), Is.EqualTo("Jouer"));
            Assert.That(Localization.ResolveKey("menu.missing", "Fallback"), Is.EqualTo("Fallback"));

            Assert.That(Localization.GetLanguageDisplayName("nl"), Is.EqualTo("Dutch"));
        }
    }
}
