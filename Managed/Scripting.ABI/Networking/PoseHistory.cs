using System.Numerics;

namespace GameEngine.Scripting.Networking;

/// <summary>A bounded tick history shared by observer interpolation and server rewind.</summary>
public sealed class PoseHistory
{
    private readonly record struct Sample(uint Tick, Vector3 Position, Quaternion Rotation, Vector3 Scale, uint Epoch);
    private readonly Sample[] m_Samples;
    private int m_Count;
    private int m_Next;

    public PoseHistory(int capacity)
    {
        ArgumentOutOfRangeException.ThrowIfLessThan(capacity, 2);
        m_Samples = new Sample[capacity];
    }

    public void Record(uint tick, Vector3 position, uint teleportEpoch)
        => Record(tick, position, Quaternion.Identity, Vector3.One, teleportEpoch);

    internal void Record(uint tick, Vector3 position, Quaternion rotation, Vector3 scale, uint teleportEpoch)
    {
        if (m_Count > 0 && tick <= At(m_Count - 1).Tick)
            return;
        m_Samples[m_Next] = new(tick, position, rotation, scale, teleportEpoch);
        m_Next = (m_Next + 1) % m_Samples.Length;
        m_Count = Math.Min(m_Count + 1, m_Samples.Length);
    }

    private Sample At(int index) => m_Samples[(m_Next + m_Samples.Length - m_Count + index) % m_Samples.Length];

    public bool TrySample(double tick, out Vector3 position)
    {
        bool found = TrySample(tick, out Sample sample);
        position = sample.Position;
        return found;
    }

    internal bool TryDisplayTransform(double tick, out Transform transform)
    {
        if (m_Count > 0) tick = Math.Clamp(tick, At(0).Tick, At(m_Count - 1).Tick);
        return TryTransform(tick, out transform);
    }

    internal bool TryTransform(double tick, out Transform transform)
    {
        bool found = TrySample(tick, out Sample sample);
        transform = found ? Transform.FromTRS(WorldPosition.FromVector3(sample.Position), sample.Rotation, sample.Scale) : default;
        return found;
    }

    private bool TrySample(double tick, out Sample sample)
    {
        sample = default;
        if (m_Count == 0 || !double.IsFinite(tick) || tick < At(0).Tick || tick > At(m_Count - 1).Tick)
            return false;
        for (int i = m_Count - 1; i >= 0; --i)
        {
            var a = At(i);
            if (tick < a.Tick)
                continue;
            sample = a;
            if (tick > a.Tick)
            {
                var b = At(i + 1);
                if (b.Epoch == a.Epoch)
                {
                    float t = (float)((tick - a.Tick) / (b.Tick - a.Tick));
                    sample = a with { Position = Vector3.Lerp(a.Position, b.Position, t),
                        Rotation = Quaternion.Slerp(a.Rotation, b.Rotation, t), Scale = Vector3.Lerp(a.Scale, b.Scale, t) };
                }
            }
            return true;
        }
        return false;
    }
}
