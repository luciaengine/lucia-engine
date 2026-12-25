#include "Audio/MusicalPattern.h"

#include "Types/Fnv1a.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <memory>

namespace GameEngine::Audio
{
namespace
{

constexpr uint32 kMaxRepeatCount = 256u;
constexpr uint32 kMaxNestingDepth = 32u;
constexpr size_t kMaxLeavesPerCycle = 4096u;
constexpr uint8 kDefaultMidiNote = 60u;
constexpr float32 kDefaultHitVelocity = 0.85f;
constexpr float32 kAccentHitVelocity = 1.0f;
constexpr float32 kPitchVelocity = 0.9f;

struct AstNode
{
    enum class Kind : uint8
    {
        Rest,
        Hit,
        Group,
        Repeat,
        Probability,
    };

    Kind NodeKind = Kind::Rest;
    uint8 MidiNote = kDefaultMidiNote;
    float32 Velocity = kDefaultHitVelocity;
    uint32 RepeatCount = 1u;
    float32 Probability = 1.0f;
    uint32 GateId = 0u;
    std::vector<std::unique_ptr<AstNode>> Children;
};

bool IsStopChar(char c)
{
    return std::isspace(static_cast<unsigned char>(c)) || c == '[' || c == ']' || c == '*' ||
           c == '?';
}

bool TryParseUnsignedInt(std::string_view text, uint32& outValue)
{
    if (text.empty())
        return false;
    uint64 value = 0u;
    for (char c : text)
    {
        if (!std::isdigit(static_cast<unsigned char>(c)))
            return false;
        value = value * 10u + static_cast<uint64>(c - '0');
        if (value > static_cast<uint64>(kMaxRepeatCount))
            return false;
    }
    outValue = static_cast<uint32>(value);
    return true;
}

bool TryParseUnitFloat(std::string_view text, float32& outValue)
{
    if (text.empty())
        return false;

    size_t i = 0u;
    float64 result = 0.0;
    bool hasDigits = false;

    while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i])))
    {
        hasDigits = true;
        result = result * 10.0 + static_cast<float64>(text[i] - '0');
        ++i;
    }

    if (i < text.size() && text[i] == '.')
    {
        ++i;
        float64 place = 0.1;
        while (i < text.size() && std::isdigit(static_cast<unsigned char>(text[i])))
        {
            hasDigits = true;
            result += static_cast<float64>(text[i] - '0') * place;
            place *= 0.1;
            ++i;
        }
    }

    if (!hasDigits || i != text.size() || !std::isfinite(result))
        return false;
    if (result < 0.0 || result > 1.0)
        return false;

    outValue = static_cast<float32>(result);
    return true;
}

class PatternParser
{
  public:
    explicit PatternParser(std::string_view input) : m_Input(input) {}

    std::unique_ptr<AstNode> ParseRoot(String& outError)
    {
        auto root = ParseSequence(false, 0u, outError);
        if (!outError.empty())
            return nullptr;
        SkipWhitespace();
        if (m_Pos != m_Input.size())
        {
            outError = "Unexpected character in pattern notation";
            return nullptr;
        }
        return root;
    }

  private:
    void SkipWhitespace()
    {
        while (m_Pos < m_Input.size() &&
               std::isspace(static_cast<unsigned char>(m_Input[m_Pos])))
        {
            ++m_Pos;
        }
    }

    std::unique_ptr<AstNode> ParseSequence(bool stopAtBracket, uint32 depth, String& outError)
    {
        if (depth > kMaxNestingDepth)
        {
            outError = "Pattern group nesting depth exceeds limit";
            return nullptr;
        }

        auto group = std::make_unique<AstNode>();
        group->NodeKind = AstNode::Kind::Group;

        while (true)
        {
            SkipWhitespace();
            if (m_Pos >= m_Input.size())
            {
                if (stopAtBracket)
                {
                    outError = "Unclosed '[' group in pattern notation";
                    return nullptr;
                }
                break;
            }
            if (m_Input[m_Pos] == ']')
            {
                if (!stopAtBracket)
                {
                    outError = "Unexpected ']' without matching '['";
                    return nullptr;
                }
                ++m_Pos;
                break;
            }

            auto item = ParseElementWithPostfix(depth, outError);
            if (!item)
                return nullptr;
            group->Children.push_back(std::move(item));
        }

        return group;
    }

    std::unique_ptr<AstNode> ParseElementWithPostfix(uint32 depth, String& outError)
    {
        auto node = ParsePrimary(depth, outError);
        if (!node)
            return nullptr;

        while (m_Pos < m_Input.size())
        {
            if (m_Input[m_Pos] == '*')
            {
                ++m_Pos;
                const size_t start = m_Pos;
                while (m_Pos < m_Input.size() &&
                       std::isdigit(static_cast<unsigned char>(m_Input[m_Pos])))
                {
                    ++m_Pos;
                }
                uint32 repeatCount = 0u;
                if (!TryParseUnsignedInt(m_Input.substr(start, m_Pos - start), repeatCount) ||
                    repeatCount == 0u)
                {
                    outError = "Repeat operator '*N' requires a positive integer between 1 and 256";
                    return nullptr;
                }

                auto repeatNode = std::make_unique<AstNode>();
                repeatNode->NodeKind = AstNode::Kind::Repeat;
                repeatNode->RepeatCount = repeatCount;
                repeatNode->Children.push_back(std::move(node));
                node = std::move(repeatNode);
            }
            else if (m_Input[m_Pos] == '?')
            {
                ++m_Pos;
                float32 probability = 0.5f;
                const size_t start = m_Pos;
                while (m_Pos < m_Input.size() &&
                       (std::isdigit(static_cast<unsigned char>(m_Input[m_Pos])) ||
                        m_Input[m_Pos] == '.'))
                {
                    ++m_Pos;
                }
                if (m_Pos > start)
                {
                    // Guard against trailing '.' rest token immediately after '?'.
                    std::string_view probSlice = m_Input.substr(start, m_Pos - start);
                    if (probSlice == ".")
                    {
                        m_Pos = start;
                    }
                    else if (!TryParseUnitFloat(probSlice, probability))
                    {
                        outError = "Probability operator '?P' requires a value in [0.0, 1.0]";
                        return nullptr;
                    }
                }

                auto probNode = std::make_unique<AstNode>();
                probNode->NodeKind = AstNode::Kind::Probability;
                probNode->Probability = probability;
                probNode->GateId = m_NextGateId++;
                probNode->Children.push_back(std::move(node));
                node = std::move(probNode);
            }
            else
            {
                break;
            }
        }

        return node;
    }

    std::unique_ptr<AstNode> ParsePrimary(uint32 depth, String& outError)
    {
        SkipWhitespace();
        if (m_Pos >= m_Input.size())
        {
            outError = "Unexpected end of pattern notation";
            return nullptr;
        }

        const char ch = m_Input[m_Pos];
        if (ch == '[')
        {
            ++m_Pos;
            auto group = ParseSequence(true, depth + 1u, outError);
            if (!group)
                return nullptr;
            if (group->Children.empty())
            {
                outError = "Empty '[]' group in pattern notation";
                return nullptr;
            }
            return group;
        }
        if (ch == '*' || ch == '?')
        {
            outError = "Postfix operator without preceding pattern element";
            return nullptr;
        }

        const size_t start = m_Pos;
        while (m_Pos < m_Input.size() && !IsStopChar(m_Input[m_Pos]))
            ++m_Pos;
        const std::string_view token = m_Input.substr(start, m_Pos - start);

        auto node = std::make_unique<AstNode>();
        if (token == "." || token == "~")
        {
            node->NodeKind = AstNode::Kind::Rest;
            return node;
        }
        if (token == "x")
        {
            node->NodeKind = AstNode::Kind::Hit;
            node->MidiNote = kDefaultMidiNote;
            node->Velocity = kDefaultHitVelocity;
            return node;
        }
        if (token == "X")
        {
            node->NodeKind = AstNode::Kind::Hit;
            node->MidiNote = kDefaultMidiNote;
            node->Velocity = kAccentHitVelocity;
            return node;
        }

        const std::optional<uint8> pitch = MusicalPattern::ParsePitchName(token);
        if (pitch.has_value())
        {
            node->NodeKind = AstNode::Kind::Hit;
            node->MidiNote = *pitch;
            node->Velocity = kPitchVelocity;
            return node;
        }

        outError = "Unrecognized pattern token: '" + String(token) + "'";
        return nullptr;
    }

    std::string_view m_Input;
    size_t m_Pos = 0u;
    uint32 m_NextGateId = 1u;
};

struct CompileGate
{
    uint32 GateId = 0u;
    uint64 Occurrence = 0u;
    float32 Probability = 1.0f;
};

struct FlattenedLeaf
{
    float64 StartInCycle = 0.0;
    float64 EndInCycle = 0.0;
    uint8 MidiNote = kDefaultMidiNote;
    float32 Velocity = kDefaultHitVelocity;
    uint32 EventId = 0u;
    std::vector<CompileGate> Gates;
};

bool CompileNode(const AstNode& node,
                 float64 start,
                 float64 end,
                 uint64 repeatOccurrence,
                 std::vector<CompileGate>& activeGates,
                 std::vector<FlattenedLeaf>& outLeaves,
                 uint32& nextEventId,
                 String& outError)
{
    switch (node.NodeKind)
    {
        case AstNode::Kind::Rest:
            return true;

        case AstNode::Kind::Hit:
        {
            if (outLeaves.size() >= kMaxLeavesPerCycle)
            {
                outError = "Compiled pattern exceeds maximum events per cycle (4096)";
                return false;
            }
            FlattenedLeaf leaf{};
            leaf.StartInCycle = start;
            leaf.EndInCycle = end;
            leaf.MidiNote = node.MidiNote;
            leaf.Velocity = node.Velocity;
            leaf.EventId = nextEventId++;
            leaf.Gates = activeGates;
            outLeaves.push_back(std::move(leaf));
            return true;
        }

        case AstNode::Kind::Group:
        {
            const size_t count = node.Children.size();
            if (count == 0u)
                return true;
            const float64 slotWidth = (end - start) / static_cast<float64>(count);
            for (size_t i = 0u; i < count; ++i)
            {
                const float64 childStart = start + slotWidth * static_cast<float64>(i);
                const float64 childEnd = start + slotWidth * static_cast<float64>(i + 1u);
                if (!CompileNode(*node.Children[i], childStart, childEnd, repeatOccurrence,
                                 activeGates, outLeaves, nextEventId, outError))
                {
                    return false;
                }
            }
            return true;
        }

        case AstNode::Kind::Repeat:
        {
            if (node.Children.empty())
                return true;
            const uint32 count = node.RepeatCount;
            const float64 slotWidth = (end - start) / static_cast<float64>(count);
            for (uint32 i = 0u; i < count; ++i)
            {
                const float64 childStart = start + slotWidth * static_cast<float64>(i);
                const float64 childEnd = start + slotWidth * static_cast<float64>(i + 1u);
                const uint64 childOccurrence =
                    Hashing::HashCombine(repeatOccurrence, static_cast<uint64>(i) + 1u);
                if (!CompileNode(*node.Children[0], childStart, childEnd, childOccurrence,
                                 activeGates, outLeaves, nextEventId, outError))
                {
                    return false;
                }
            }
            return true;
        }

        case AstNode::Kind::Probability:
        {
            if (node.Children.empty())
                return true;
            activeGates.push_back(CompileGate{node.GateId, repeatOccurrence, node.Probability});
            const bool ok = CompileNode(*node.Children[0], start, end, repeatOccurrence,
                                        activeGates, outLeaves, nextEventId, outError);
            activeGates.pop_back();
            return ok;
        }
    }
    return true;
}

} // namespace

MusicalPattern::MusicalPattern(std::vector<CompiledLeaf> leaves) : m_Leaves(std::move(leaves)) {}

PatternCompileResult MusicalPattern::Compile(std::string_view notation)
{
    PatternCompileResult result{};
    PatternParser parser(notation);
    std::unique_ptr<AstNode> root = parser.ParseRoot(result.Error);
    if (!root)
        return result;

    std::vector<CompileGate> activeGates;
    std::vector<FlattenedLeaf> flattened;
    uint32 nextEventId = 0u;
    if (!CompileNode(*root, 0.0, 1.0, 0u, activeGates, flattened, nextEventId, result.Error))
        return result;

    std::vector<CompiledLeaf> leaves;
    leaves.reserve(flattened.size());
    for (FlattenedLeaf& src : flattened)
    {
        CompiledLeaf dst{};
        dst.StartInCycle = src.StartInCycle;
        dst.EndInCycle = src.EndInCycle;
        dst.MidiNote = src.MidiNote;
        dst.Velocity = src.Velocity;
        dst.EventId = src.EventId;
        dst.Gates.reserve(src.Gates.size());
        for (const CompileGate& g : src.Gates)
            dst.Gates.push_back(ProbabilityGate{g.GateId, g.Occurrence, g.Probability});
        leaves.push_back(std::move(dst));
    }

    result.Pattern = MusicalPattern(std::move(leaves));
    return result;
}

std::vector<NoteEvent> MusicalPattern::Query(float64 startCycle,
                                             float64 endCycle,
                                             uint64 seed) const
{
    std::vector<NoteEvent> events;
    if (m_Leaves.empty() || !std::isfinite(startCycle) || !std::isfinite(endCycle) ||
        startCycle >= endCycle)
    {
        return events;
    }

    const int64 firstCycle = static_cast<int64>(std::floor(startCycle));
    const int64 lastCycle = static_cast<int64>(std::ceil(endCycle)) - 1;

    for (int64 cycleIndex = firstCycle; cycleIndex <= lastCycle; ++cycleIndex)
    {
        const float64 cycleBase = static_cast<float64>(cycleIndex);
        for (const CompiledLeaf& leaf : m_Leaves)
        {
            const float64 onset = cycleBase + leaf.StartInCycle;
            if (onset < startCycle || onset >= endCycle)
                continue;

            bool passed = true;
            for (const ProbabilityGate& gate : leaf.Gates)
            {
                if (gate.Probability >= 1.0f)
                    continue;
                if (gate.Probability <= 0.0f)
                {
                    passed = false;
                    break;
                }
                const float32 draw =
                    Hashing::UnitDraw(seed, static_cast<uint64>(cycleIndex),
                                      static_cast<uint64>(gate.GateId), gate.Occurrence);
                if (draw >= gate.Probability)
                {
                    passed = false;
                    break;
                }
            }

            if (!passed)
                continue;

            NoteEvent event{};
            event.CycleStart = onset;
            event.CycleEnd = cycleBase + leaf.EndInCycle;
            event.MidiNote = leaf.MidiNote;
            event.Velocity = leaf.Velocity;
            event.EventId = leaf.EventId;
            event.CycleIndex = cycleIndex;
            events.push_back(event);
        }
    }

    return events;
}

std::optional<uint8> MusicalPattern::ParsePitchName(std::string_view token)
{
    if (token.size() < 2u)
        return std::nullopt;

    const char letter = static_cast<char>(std::toupper(static_cast<unsigned char>(token[0])));
    int32 semitone = 0;
    switch (letter)
    {
        case 'C': semitone = 0; break;
        case 'D': semitone = 2; break;
        case 'E': semitone = 4; break;
        case 'F': semitone = 5; break;
        case 'G': semitone = 7; break;
        case 'A': semitone = 9; break;
        case 'B': semitone = 11; break;
        default: return std::nullopt;
    }

    size_t pos = 1u;
    if (pos < token.size())
    {
        if (token[pos] == '#')
        {
            ++semitone;
            ++pos;
        }
        else if (token[pos] == 'b')
        {
            --semitone;
            ++pos;
        }
    }

    if (pos >= token.size())
        return std::nullopt;

    bool negative = false;
    if (token[pos] == '-')
    {
        negative = true;
        ++pos;
    }
    if (pos >= token.size())
        return std::nullopt;

    int32 octave = 0;
    for (; pos < token.size(); ++pos)
    {
        if (!std::isdigit(static_cast<unsigned char>(token[pos])))
            return std::nullopt;
        octave = octave * 10 + (token[pos] - '0');
        if (octave > 12)
            return std::nullopt;
    }
    if (negative)
        octave = -octave;

    const int32 midi = (octave + 1) * 12 + semitone;
    if (midi < 0 || midi > 127)
        return std::nullopt;
    return static_cast<uint8>(midi);
}

float32 MusicalPattern::MidiNoteToFrequencyHz(uint8 midiNote)
{
    return 440.0f * std::pow(2.0f, (static_cast<float32>(midiNote) - 69.0f) / 12.0f);
}

} // namespace GameEngine::Audio
