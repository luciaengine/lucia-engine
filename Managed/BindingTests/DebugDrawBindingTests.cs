using System.Numerics;
using GameEngine.Scripting;
using NUnit.Framework;

namespace GameEngine.ManagedBindingTests
{
    /// <summary>
    /// The generated DebugDraw class through the real GameEngine.Native: submitting lines, rays,
    /// boxes, spheres, and crosses, checking counts, and clearing the queue.
    /// </summary>
    [NonParallelizable]
    public class DebugDrawBindingTests
    {
        /// <summary>Submitting primitives increments line counts and Clear resets to zero.</summary>
        [Test]
        public void DrawPrimitivesAndClearUpdateLineCount()
        {
            DebugDraw.Clear();
            Assert.That(DebugDraw.GetLineCount(), Is.EqualTo(0u));

            var color = new ColorLinear(1f, 0f, 0f, 1f);
            var origin = new WorldPosition { X = 0, Y = 0, Z = 0 };
            DebugDraw.DrawLine(origin, new WorldPosition { X = 1, Y = 2, Z = 3 }, color, 1f);
            Assert.That(DebugDraw.GetLineCount(), Is.EqualTo(1u));

            DebugDraw.DrawRay(origin, Vector3.UnitY, color, 1f);
            Assert.That(DebugDraw.GetLineCount(), Is.EqualTo(2u));

            DebugDraw.DrawBox(origin, Vector3.One, color, 1f);
            Assert.That(DebugDraw.GetLineCount(), Is.EqualTo(14u));

            DebugDraw.DrawSphere(origin, 1f, color, 1f, 8);
            Assert.That(DebugDraw.GetLineCount(), Is.EqualTo(38u));

            DebugDraw.DrawCross(origin, 1f, color, 1f);
            Assert.That(DebugDraw.GetLineCount(), Is.EqualTo(41u));

            DebugDraw.Clear();
            Assert.That(DebugDraw.GetLineCount(), Is.EqualTo(0u));
        }
    }
}
