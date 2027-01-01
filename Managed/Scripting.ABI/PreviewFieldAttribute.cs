using System;

namespace GameEngine.Scripting;

/// <summary>
/// Include a mutable game system field in a live version switch. Use for booleans, integers,
/// finite floating point numbers, strings, System.Numerics vectors and quaternions, or
/// one-dimensional arrays of up to 1024 such values. Arrays are replaced on restore.
/// The receiver must declare the same fields.
/// Systems implementing IGameSystemPreviewState own the entire payload instead.
/// </summary>
[AttributeUsage(AttributeTargets.Field)]
public sealed class PreviewFieldAttribute : Attribute { }
