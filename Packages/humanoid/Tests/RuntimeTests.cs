using System;
using GameEngine.Scripting;
using Lucia.Humanoid;

MorphTargetWeights face = default;
face.WeightCount = 2;
face.Weights[0] = 0.1f;
Character.SetMorph(ref face, 1, 0.75f);
Character.SetMorph(ref face, 1, 0.75f);
if (face.Version != 1 || face.Weights[1] != 0.75f || face.Weights[0] != 0.1f)
    throw new Exception("A morph edit must dirty the mesh once and preserve neighboring targets.");

foreach (var (index, weight) in new[] { (-1, 0f), (2, 0f), (0, float.NaN), (0, float.PositiveInfinity) })
{
    try
    {
        Character.SetMorph(ref face, index, weight);
        throw new Exception("Invalid edit accepted.");
    }
    catch (ArgumentOutOfRangeException) { }
}
if (face.Version != 1 || face.Weights[0] != 0.1f)
    throw new Exception("A refused edit modified the mesh.");

InstanceColor hair = default;
Character.SetTint(ref hair, 1f, 0.5f, 0f);
if (hair.Color != ColorLinear.FromSrgb(1f, 0.5f, 0f))
    throw new Exception("Hair color must use linear space.");
Console.WriteLine("Passed morph editing, rejection and tint checks.");
try
{
    Character.Equip(default, [GameEngine.Entity.None], 0);
    throw new Exception("Unassigned slot accepted.");
}
catch (ArgumentException) { }
