#pragma once

#include "Types/Types.h"

#include <optional>
#include <string_view>
#include <vector>

namespace GameEngine::Audio
{

/// Immutable note event produced by querying a compiled MusicalPattern over a cycle window.
struct NoteEvent
{
    float64 CycleStart = 0.0;
    float64 CycleEnd = 0.0;
    uint8 MidiNote = 60u;
    float32 Velocity = 0.85f;
    uint32 EventId = 0u;
    int64 CycleIndex = 0;

    bool operator==(const NoteEvent& other) const = default;
};

struct PatternCompileResult;

/// Pure-function musical pattern compiled from compact rhythm/pitch notation.
///
/// Supported syntax:
///   - Hits: `x` (velocity 0.85, MIDI 60), `X` (accented, velocity 1.0, MIDI 60)
///   - Rests: `.` or `~`
///   - Pitches: `<A-G>[#|b]<octave>` (e.g., `C4`, `D#3`, `Bb2`, `C-1`, `G9`)
///   - Groups: `[...]` (subdivides the parent slot evenly; nestable)
///   - Repeats: `<item>*N` (positive integer N, subdivides the item's slot evenly)
///   - Probability: `<item>?` (0.5) or `<item>?P` where `P` is in `[0.0, 1.0]`
///
/// Querying any fractional window `[startCycle, endCycle)` is deterministic and slice-invariant:
/// splitting a query at arbitrary boundaries yields identical onsets and seeded random decisions.
class MusicalPattern
{
  public:
    /// Parses and compiles `notation` into an immutable MusicalPattern.
    static PatternCompileResult Compile(std::string_view notation);

    /// Evaluates all note events whose onset lies in `[startCycle, endCycle)`.
    /// Thread-safe and completely pure; identical across arbitrary time slicing.
    std::vector<NoteEvent> Query(float64 startCycle,
                                 float64 endCycle,
                                 uint64 seed = 0u) const;

    /// Returns the number of compiled leaf events emitted per cycle (before probability gating).
    size_t GetLeafCountPerCycle() const { return m_Leaves.size(); }

    /// Parses a scientific pitch token (e.g., `"C4"`, `"D#3"`, `"Bb2"`) into a MIDI note `[0, 127]`.
    static std::optional<uint8> ParsePitchName(std::string_view token);

    /// Converts a MIDI note number to equal-temperament frequency in Hz (`A4 = 69 -> 440 Hz`).
    static float32 MidiNoteToFrequencyHz(uint8 midiNote);

  private:
    struct ProbabilityGate
    {
        uint32 GateId = 0u;
        uint64 Occurrence = 0u;
        float32 Probability = 1.0f;
    };

    struct CompiledLeaf
    {
        float64 StartInCycle = 0.0;
        float64 EndInCycle = 0.0;
        uint8 MidiNote = 60u;
        float32 Velocity = 0.85f;
        uint32 EventId = 0u;
        std::vector<ProbabilityGate> Gates;
    };

    explicit MusicalPattern(std::vector<CompiledLeaf> leaves);

    std::vector<CompiledLeaf> m_Leaves;
};

/// Result of compiling compact pattern notation text.
struct PatternCompileResult
{
    std::optional<MusicalPattern> Pattern;
    String Error;

    bool Succeeded() const { return Pattern.has_value(); }
};

} // namespace GameEngine::Audio
