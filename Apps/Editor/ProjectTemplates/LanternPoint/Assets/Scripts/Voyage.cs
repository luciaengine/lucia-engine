using System;
using System.Buffers.Binary;
using System.Numerics;

// A saved state has three possible values. There is no state with an open door and a spare key.
internal enum Progress : byte { Searching, Carrying, Lit }
internal enum Harbor { Anchorage, Wreck, Lighthouse }

internal sealed class Voyage
{
    internal static readonly Vector3 Mooring = new(0, 0, -4.862f);
    internal static readonly Vector3 Wreck = new(-4.718f, 0, -2.166f);
    internal static readonly Vector3 Lighthouse = new(4.77f, 0, -1.667f);
    private readonly Func<Progress, bool> m_Save;
    private Vector3 m_From;
    private Vector3 m_To;
    private float m_Travel;
    private float m_Length;
    private Harbor m_Destination;

    internal Progress Stage { get; private set; }
    internal Harbor Location { get; private set; }
    internal Vector3 Position { get; private set; } = Mooring;
    internal float Speed { get; set; } = 3.65f;
    internal float Heading { get; private set; }
    internal bool Underway => m_Travel < m_Length;
    internal string Message { get; private set; } = "Sail to the wreck to search the beach.";

    internal Voyage(Progress stage, Func<Progress, bool> save)
    {
        m_Save = save;
        Stage = stage;
        if (stage == Progress.Carrying)
        {
            Location = Harbor.Wreck;
            Position = Wreck;
            Message = "Key aboard. Sail to the lighthouse.";
        }
        else if (stage == Progress.Lit)
        {
            Location = Harbor.Lighthouse;
            Position = Lighthouse;
            Message = "The beacon is lit. The harbor is safe!";
        }
    }

    internal void Sail(Harbor destination)
    {
        if (Underway || destination == Harbor.Anchorage)
            return;
        if (Location == destination)
        {
            AtDock();
            return;
        }
        m_Destination = destination;
        m_From = Position;
        m_To = destination == Harbor.Wreck ? Wreck : Lighthouse;
        m_Length = Vector3.Distance(m_From, m_To);
        m_Travel = 0;
        Message = destination == Harbor.Wreck ? "Heading to the wreck..." : "Heading to the lighthouse...";
    }

    internal void Advance(float dt)
    {
        if (!Underway || dt <= 0)
            return;
        m_Travel = MathF.Min(m_Length, m_Travel + dt * Speed);
        float t = m_Travel / m_Length;
        float u = t * t * (3 - 2 * t);
        Vector3 chord = m_To - m_From;
        float bow = Location == Harbor.Anchorage ? .75f : 2.25f;
        Position = Vector3.Lerp(m_From, m_To, u) - Vector3.UnitZ * (4 * bow * u * (1 - u));
        Heading = MathF.Atan2(4 * bow * (1 - 2 * u) - chord.Z, chord.X);
        if (!Underway)
        {
            Location = m_Destination;
            Heading = chord.X < 0 ? MathF.PI : 0;
            AtDock();
        }
    }

    private void AtDock()
    {
        if (Stage == Progress.Lit)
        {
            Message = "The beacon is lit. The harbor is safe!";
            return;
        }
        Message = Location == Harbor.Wreck
            ? Stage == Progress.Searching ? "Use Interact to collect the brass key." : "Key aboard. Sail to the lighthouse."
            : Stage == Progress.Carrying ? "Use Interact to unlock the lantern room." : "The keeper left a key at the wreck.";
    }

    internal void Interact(bool reachable)
    {
        if (Underway || Stage == Progress.Lit)
            return;
        if (Location == Harbor.Anchorage)
            Message = "Choose a destination first.";
        else if (Location == Harbor.Lighthouse && Stage == Progress.Searching)
            Message = "Locked. Find the brass key at the wreck.";
        else if (Location == Harbor.Wreck && Stage == Progress.Carrying)
            Message = "The key is already aboard.";
        else if (!reachable)
            Message = "Check the key, door and room on the chart.";
        else if (Location == Harbor.Wreck)
            Commit(Progress.Carrying, "Key aboard. Sail to the lighthouse.");
        else
            Commit(Progress.Lit, "The beacon is lit. The harbor is safe!");
    }

    private bool Commit(Progress stage, string success)
    {
        if (!m_Save(stage))
        {
            Message = "Could not save. Your progress is unchanged.";
            return false;
        }
        Stage = stage;
        Message = success;
        return true;
    }

    internal void Replay()
    {
        if (Stage != Progress.Lit || !Commit(Progress.Searching, "Sail to the wreck to search the beach."))
            return;
        Location = Harbor.Anchorage;
        Position = Mooring;
        Heading = 0;
        m_Destination = Location;
        m_Travel = m_Length = 0;
    }

    // Only an in-flight script replacement uses this record. Player saves contain the quest
    // milestone alone. Rebuild the course from its endpoints and normalized travel time.
    internal byte[] Capture(float clock)
    {
        byte[] record = new byte[16];
        record[0] = 1;
        record[1] = (byte)Stage;
        record[2] = (byte)Location;
        record[3] = (byte)(Underway ? m_Destination : Location);
        BinaryPrimitives.WriteSingleLittleEndian(record.AsSpan(4), Underway ? m_Travel / m_Length : 0);
        BinaryPrimitives.WriteSingleLittleEndian(record.AsSpan(8), Heading);
        BinaryPrimitives.WriteSingleLittleEndian(record.AsSpan(12), clock);
        return record;
    }

    internal bool Restore(ReadOnlySpan<byte> record, ref float clock)
    {
        if (record.Length != 16 || record[0] != 1 || record[1] != (byte)Stage ||
            record[2] > (byte)Harbor.Lighthouse || record[3] > (byte)Harbor.Lighthouse)
            return false;
        Harbor from = (Harbor)record[2];
        Harbor to = (Harbor)record[3];
        float fraction = BinaryPrimitives.ReadSingleLittleEndian(record[4..]);
        float heading = BinaryPrimitives.ReadSingleLittleEndian(record[8..]);
        float elapsed = BinaryPrimitives.ReadSingleLittleEndian(record[12..]);
        if (!float.IsFinite(fraction) || !float.IsFinite(heading) || !float.IsFinite(elapsed) ||
            elapsed < 0 || fraction < 0 || fraction >= 1 || (from == to && fraction > 0) ||
            (from != to && to == Harbor.Anchorage))
            return false;

        Location = from;
        Heading = heading;
        clock = elapsed;
        Position = from == Harbor.Wreck ? Wreck : from == Harbor.Lighthouse ? Lighthouse : Mooring;
        if (to != from)
        {
            Sail(to);
            Advance(fraction * m_Length / Speed);
        }
        else if (from != Harbor.Anchorage)
            AtDock();
        return true;
    }
}
