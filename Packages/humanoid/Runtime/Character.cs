using System;
using GameEngine;
using GameEngine.Scripting;

namespace Lucia.Humanoid;

/// <summary>Changes to the mesh entities of an imported character.</summary>
public static class Character
{
    /// <summary>Set one mesh-local body or facial target. Weights can extrapolate past 0 and 1.</summary>
    public static void SetMorph(ref MorphTargetWeights mesh, int target, float weight)
    {
        Span<float> weights = mesh.Weights;
        if ((uint)target >= mesh.WeightCount || (uint)target >= weights.Length)
            throw new ArgumentOutOfRangeException(nameof(target));
        if (!float.IsFinite(weight))
            throw new ArgumentOutOfRangeException(nameof(weight));
        if (mesh.Weights[target] == weight)
            return;
        mesh.Weights[target] = weight;
        mesh.Version = unchecked(mesh.Version + 1);
    }

    /// <summary>Set the opaque sRGB tint of a part with an InstanceColor component.</summary>
    public static void SetTint(ref InstanceColor part, float red, float green, float blue)
    {
        if (!float.IsFinite(red) || !float.IsFinite(green) || !float.IsFinite(blue))
            throw new ArgumentException("Tint channels must be finite.");
        part.Color = ColorLinear.FromSrgb(red, green, blue);
    }

    /// <summary>Enable one hair or garment entity from a slot. Pass -1 to unequip the slot.</summary>
    public static void Equip(EntityCommands commands, ReadOnlySpan<Entity> choices, int selected)
    {
        if (selected < -1 || selected >= choices.Length)
            throw new ArgumentOutOfRangeException(nameof(selected));
        for (int i = 0; i < choices.Length; ++i)
            if (choices[i] == Entity.None || choices[..i].Contains(choices[i]))
                throw new ArgumentException("Each slot needs distinct, assigned entities.", nameof(choices));
        for (int i = 0; i < choices.Length; ++i)
            commands.SetEnabled(choices[i], i == selected);
    }
}
