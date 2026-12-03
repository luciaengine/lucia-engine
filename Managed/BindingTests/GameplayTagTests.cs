using GameEngine.Scripting;
using NUnit.Framework;

namespace GameEngine.ManagedBindingTests;

/// <summary>Hierarchical tag queries through the managed component mirror.</summary>
[NonParallelizable]
public class GameplayTagTests
{
    /// <summary>Invalid edits preserve the authored collection.</summary>
    [Test]
    public void EditsAreAtomicAndSegmentBounded()
    {
        GameplayTags tags = default;
        Assert.That(tags.TryAdd("Damage.Firearm"), Is.True);
        Assert.That(tags.Contains("Damage.Fire"), Is.False);
        Assert.That(tags.TryAdd("Damage.Firearm"), Is.False);
        Assert.That(tags.TryAdd("Damage..Fire"), Is.False);
        Assert.That(tags.TryAdd(new string('x', 256)), Is.False);
        Assert.That(tags.Remove("Damage"), Is.False);
        Assert.That(tags.Names, Is.EqualTo("Damage.Firearm"));
        Assert.That(tags.Remove("Damage.Firearm"), Is.True);
        Assert.That(tags.Names, Is.Empty);
    }

    /// <summary>Bulk assignment canonicalizes duplicates and rejects invalid input atomically.</summary>
    [Test]
    public void WholeCollectionValidatesBeforeReplacingTheOldValue()
    {
        GameplayTags tags = default;
        tags.Names = "Damage.Fire State.Stunned Damage.Fire";
        Assert.That(tags.Names, Is.EqualTo("Damage.Fire State.Stunned"));
        Assert.Throws<System.ArgumentException>(() => tags.Names = "Damage.Ice State..Bad");
        Assert.That(tags.ContainsAll(["Damage", "State"]), Is.True);
        Assert.That(tags.ContainsAny(["Damage.Ice", "State.Frozen"]), Is.False);
        Assert.That(tags.ContainsAll([], true), Is.True);
    }

    /// <summary>The native event router delivers inclusive channels and releases managed listeners on disposal.</summary>
    [Test]
    public void MessagesUseExactAndParentChannels()
    {
        _ = GameEngine.ECS.Ecs.PrimaryWorld;
        int count = 0;
        using var parent = GameplayMessages.Subscribe("Damage", (name, sender) => {
            if (name == "Damage.Fire" && sender == 0)
                ++count;
        });
        using var exact = GameplayMessages.Subscribe("Damage", (_, _) => count += 100, exact: true);
        GameplayMessages.Publish("Damage.Fire");
        parent.Dispose();
        GameplayMessages.Publish("Damage.Fire");
        Assert.That(count, Is.EqualTo(1));
    }

    /// <summary>Queries use complete segments and ordinal case.</summary>
    [TestCase("Damage", false, true)]
    [TestCase("Damage", true, false)]
    [TestCase("Damage.Fire", true, true)]
    [TestCase("Damage.Fir", false, false)]
    [TestCase("damage", false, false)]
    [TestCase("State.Stunned", true, true)]
    [TestCase("", false, false)]
    [TestCase("Damage.", false, false)]
    public void QueryMatchesAuthoredNames(string query, bool exact, bool expected)
    {
        GameplayTags tags = default;
        tags.Names = "Damage.Fire State.Stunned";
        Assert.That(tags.Contains(query, exact), Is.EqualTo(expected));
    }
}
