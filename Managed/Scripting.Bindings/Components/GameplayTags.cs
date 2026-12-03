using System;

namespace GameEngine.Scripting;

public partial struct GameplayTags
{
    /// <summary>The space-separated names. Assignment validates every name and stores duplicates once.</summary>
    public string Names
    {
        readonly get => ComponentText.Read(m_Names);
        set
        {
            ArgumentNullException.ThrowIfNull(value);
            GameplayTags updated = default;
            if (value.Length != 0)
            {
                ReadOnlySpan<char> names = value;
                foreach (Range range in names.Split(' '))
                {
                    ReadOnlySpan<char> name = names[range];
                    if (!updated.Contains(name, true) && !updated.TryAdd(name))
                        throw new ArgumentException("Use space-separated dotted tags of up to 255 bytes total.", nameof(value));
                }
            }
            this = updated;
        }
    }

    /// <summary>Adds a unique name when it fits in the component.</summary>
    public bool TryAdd(ReadOnlySpan<char> name)
    {
        Span<byte> names = m_Names;
        int length = names.IndexOf((byte)0);
        int start = length == 0 ? 0 : length + 1;
        if (length < 0 || name.IsEmpty || name.Length >= names.Length - start || Contains(name, true))
            return false;
        bool needsSegment = true;
        foreach (char c in name)
        {
            if (c == '.' ? needsSegment : !char.IsAsciiLetterOrDigit(c) && c != '_')
                return false;
            needsSegment = c == '.';
        }
        if (needsSegment)
            return false;
        if (length != 0)
            names[length] = (byte)' ';
        for (int i = 0; i < name.Length; ++i)
            names[start + i] = (byte)name[i];
        names[start + name.Length] = 0;
        return true;
    }

    /// <summary>Removes the exact authored name.</summary>
    public bool Remove(ReadOnlySpan<char> name)
    {
        Span<byte> storage = m_Names;
        ReadOnlySpan<byte> names = storage;
        int length = names.IndexOf((byte)0);
        if (length >= 0)
            names = names[..length];
        foreach (Range range in names.Split((byte)' '))
        {
            if (name.IsEmpty || !Matches(names[range], name, true))
                continue;
            int start = range.Start.Value;
            int end = range.End.Value;
            if (end == names.Length)
                storage[(start == 0 ? 0 : start - 1)..].Clear();
            else
            {
                names[(end + 1)..].CopyTo(storage[start..]);
                storage[(start + names.Length - end - 1)..].Clear();
            }
            return true;
        }
        return false;
    }

    /// <summary>Returns whether a name matches the query or one of its descendants. Set exact to require the full name.</summary>
    public readonly bool Contains(ReadOnlySpan<char> query, bool exact = false)
    {
        if (query.IsEmpty)
            return false;

        ReadOnlySpan<byte> names = m_Names;
        int terminator = names.IndexOf((byte)0);
        if (terminator >= 0)
            names = names[..terminator];
        foreach (Range range in names.Split((byte)' '))
        {
            ReadOnlySpan<byte> name = names[range];
            if (Matches(name, query, exact))
                return true;
        }
        return false;
    }

    /// <summary>Returns true if every query matches, including an empty set of queries.</summary>
    public readonly bool ContainsAll(ReadOnlySpan<string> queries, bool exact = false)
    {
        foreach (string query in queries)
            if (!Contains(query, exact))
                return false;
        return true;
    }

    /// <summary>Returns true if at least one query matches.</summary>
    public readonly bool ContainsAny(ReadOnlySpan<string> queries, bool exact = false)
    {
        foreach (string query in queries)
            if (Contains(query, exact))
                return true;
        return false;
    }

    private static bool Matches(ReadOnlySpan<byte> name, ReadOnlySpan<char> query, bool exact)
    {
        if (name.Length < query.Length || (name.Length > query.Length && (exact || name[query.Length] != '.')))
            return false;

        bool needsSegment = true;
        for (int i = 0; i < name.Length; ++i)
        {
            char c = (char)name[i];
            if (i < query.Length && c != query[i])
                return false;
            if (c == '.')
            {
                if (needsSegment)
                    return false;
                needsSegment = true;
            }
            else
            {
                if (!char.IsAsciiLetterOrDigit(c) && c != '_')
                    return false;
                needsSegment = false;
            }
        }
        return !needsSegment;
    }
}
