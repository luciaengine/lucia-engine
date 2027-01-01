using System;

namespace GameEngine.Scripting;

/// <summary>
/// Include a mutable game system field in a live version switch. Use for booleans, integers,
/// finite floating point numbers and strings. The receiver must declare the same fields.
/// Systems implementing IGameSystemPreviewState own the entire payload instead.
/// </summary>
[AttributeUsage(AttributeTargets.Field)]
public sealed class PreviewFieldAttribute : Attribute { }
