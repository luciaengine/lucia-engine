#include "Components/Rendering/IesProfile.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <fstream>
#include <iterator>
#include <limits>
#include "Types/FlatSet.h"
#include "Types/ParseNumber.h"
#include "Mathematics/Interpolation.h"
#include <string>
#include <utility>

namespace GameEngine::Components
{
namespace
{
constexpr float kPi = 3.14159265358979323846f;
constexpr float kRadiansToDegrees = 180.0f / kPi;
constexpr float kAngleEpsilon = 1e-4f;

std::string_view Trim(std::string_view text)
{
    while (!text.empty() && (text.front() == ' ' || text.front() == '\t' || text.front() == '\r' || text.front() == '\n'))
        text.remove_prefix(1);
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r' || text.back() == '\n'))
        text.remove_suffix(1);
    return text;
}

std::string UpperAscii(std::string_view text)
{
    std::string result(text);
    for (char& c : result)
        if (c >= 'a' && c <= 'z')
            c = static_cast<char>(c - 'a' + 'A');
    return result;
}

class NumericReader
{
  public:
    explicit NumericReader(std::string_view text) : m_Text(text) {}

    bool NextFloat(float& out)
    {
        std::string_view token;
        if (!NextToken(token))
            return false;
        size_t consumed = 0;
        double value = 0.0;
        if (ParseDouble(token, value, consumed) != ParseNumberStatus::Ok || consumed != token.size() ||
            !std::isfinite(value) || value > FLT_MAX || value < -FLT_MAX)
            return false;
        out = static_cast<float>(value);
        return true;
    }

    bool NextInt(int& out)
    {
        std::string_view token;
        if (!NextToken(token))
            return false;
        size_t consumed = 0;
        double value = 0.0;
        if (ParseDouble(token, value, consumed) != ParseNumberStatus::Ok || consumed != token.size() ||
            !std::isfinite(value) || std::floor(value) != value ||
            value < static_cast<double>(std::numeric_limits<int>::min()) ||
            value > static_cast<double>(std::numeric_limits<int>::max()))
            return false;
        out = static_cast<int>(value);
        return true;
    }

    bool AtEnd()
    {
        SkipSeparators();
        return m_Position >= m_Text.size();
    }

  private:
    void SkipSeparators()
    {
        while (m_Position < m_Text.size())
        {
            const char c = m_Text[m_Position];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == ',')
                ++m_Position;
            else
                break;
        }
    }

    bool NextToken(std::string_view& out)
    {
        SkipSeparators();
        if (m_Position >= m_Text.size())
            return false;
        const size_t start = m_Position;
        while (m_Position < m_Text.size())
        {
            const char c = m_Text[m_Position];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == ',')
                break;
            ++m_Position;
        }
        out = m_Text.substr(start, m_Position - start);
        return !out.empty();
    }

    std::string_view m_Text;
    size_t m_Position = 0;
};

bool TryParseReservedId(const std::string& stem, uint16_t& out)
{
    if (stem.empty())
        return false;
    uint64_t value = 0;
    for (char c : stem)
    {
        if (c < '0' || c > '9')
            return false;
        value = value * 10u + static_cast<uint64_t>(c - '0');
        if (value > kIesProfileIdLast)
            return false;
    }
    if (value < kIesProfileIdFirst)
        return false;
    out = static_cast<uint16_t>(value);
    return true;
}

float TiltMultiplierAtZero(const std::vector<float>& angles, const std::vector<float>& multipliers)
{
    if (angles.empty())
        return 1.0f;
    if (angles.front() >= 0.0f)
        return multipliers.front();
    if (angles.back() <= 0.0f)
        return multipliers.back();
    for (size_t i = 1; i < angles.size(); ++i)
    {
        if (angles[i] >= 0.0f)
        {
            const float span = angles[i] - angles[i - 1];
            if (span <= 0.0f)
                return multipliers[i];
            const float t = (0.0f - angles[i - 1]) / span;
            return multipliers[i - 1] + (multipliers[i] - multipliers[i - 1]) * t;
        }
    }
    return multipliers.back();
}
} // namespace

bool IesProfile::Parse(std::string_view text, IesProfile& out, std::string& outError)
{
    outError.clear();

    IesVersion version = IesVersion::Lm63_1986;
    bool tiltInclude = false;
    bool firstContent = true;
    std::string_view numericText;

    size_t position = 0;
    while (position < text.size())
    {
        size_t lineEnd = text.find('\n', position);
        if (lineEnd == std::string_view::npos)
            lineEnd = text.size();
        std::string_view raw = text.substr(position, lineEnd - position);
        if (!raw.empty() && raw.back() == '\r')
            raw.remove_suffix(1);
        const std::string_view line = Trim(raw);
        const size_t nextPosition = lineEnd < text.size() ? lineEnd + 1 : lineEnd;

        if (line.empty())
        {
            position = nextPosition;
            continue;
        }

        if (firstContent)
        {
            std::string_view tag = line;
            if (tag.starts_with('[') && tag.ends_with(']'))
                tag = tag.substr(1, tag.size() - 2);
            const std::string upper = UpperAscii(tag);
            if (upper.starts_with("IESNA") || upper.starts_with("IES:LM-63-"))
            {
                if (upper == "IESNA" || upper == "IESNA:LM-63-1986")
                    version = IesVersion::Lm63_1986;
                else if (upper == "IESNA91" || upper == "IESNA:LM-63-1991")
                    version = IesVersion::Lm63_1991;
                else if (upper == "IESNA:LM-63-1995")
                    version = IesVersion::Lm63_1995;
                else if (upper == "IESNA:LM-63-2002")
                    version = IesVersion::Lm63_2002;
                else if (upper == "IESNA:LM-63-2019" || upper == "IES:LM-63-2019")
                    version = IesVersion::Lm63_2019;
                else
                {
                    outError = "Unsupported IES LM-63 format tag '" + std::string(line) + "'.";
                    return false;
                }
                firstContent = false;
                position = nextPosition;
                continue;
            }
        }
        if (line.front() == '[')
        {
            firstContent = false;
            position = nextPosition;
            continue;
        }

        if (line.front() == 'T' || line.front() == 't')
        {
            const std::string upper = UpperAscii(line);
            if (upper.starts_with("TILT"))
            {
                const size_t equals = line.find('=');
                if (equals == std::string_view::npos)
                {
                    outError = "IES TILT line is missing '='; use TILT=NONE or TILT=INCLUDE.";
                    return false;
                }
                const std::string value = UpperAscii(Trim(line.substr(equals + 1)));
                if (value == "NONE")
                    tiltInclude = false;
                else if (value == "INCLUDE")
                    tiltInclude = true;
                else
                {
                    outError = "IES TILT=" + value +
                               " is not supported; export with TILT=NONE or embed the tilt table with TILT=INCLUDE.";
                    return false;
                }
                firstContent = false;
                position = nextPosition;
                continue;
            }
            if (firstContent && upper == "IESNA91")
            {
                version = IesVersion::Lm63_1991;
                firstContent = false;
                position = nextPosition;
                continue;
            }
        }

        const char first = line.front();
        if ((first >= '0' && first <= '9') || first == '+' || first == '-' || first == '.')
        {
            numericText = text.substr(position);
            break;
        }

        outError = "Unexpected IES header line '" + std::string(line) +
                   "'; expected a keyword, TILT=, or numeric photometric data.";
        return false;
    }

    if (numericText.empty())
    {
        outError = "IES file has no numeric photometric data.";
        return false;
    }

    NumericReader reader(numericText);
    float tiltMultiplier = 1.0f;
    if (tiltInclude)
    {
        int tiltFunction = 0;
        int tiltCount = 0;
        if (!reader.NextInt(tiltFunction) || !reader.NextInt(tiltCount))
        {
            outError = "IES TILT=INCLUDE data is missing its tilt function or tilt angle count.";
            return false;
        }
        if (tiltFunction < 1 || tiltFunction > 3)
        {
            outError = "IES tilt function must be 1, 2, or 3.";
            return false;
        }
        if (tiltCount < 1 || tiltCount > 360)
        {
            outError = "IES tilt angle count must be between 1 and 360.";
            return false;
        }
        std::vector<float> tiltAngles(static_cast<size_t>(tiltCount));
        std::vector<float> tiltMultipliers(static_cast<size_t>(tiltCount));
        for (int i = 0; i < tiltCount; ++i)
        {
            if (!reader.NextFloat(tiltAngles[static_cast<size_t>(i)]))
            {
                outError = "IES tilt angle table is malformed.";
                return false;
            }
            const float angle = tiltAngles[static_cast<size_t>(i)];
            if (angle < -180.0f || angle > 180.0f)
            {
                outError = "IES tilt angles must be between -180 and 180 degrees.";
                return false;
            }
            if (i > 0 && !(angle > tiltAngles[static_cast<size_t>(i - 1)]))
            {
                outError = "IES tilt angles must be strictly increasing.";
                return false;
            }
        }
        for (int i = 0; i < tiltCount; ++i)
        {
            if (!reader.NextFloat(tiltMultipliers[static_cast<size_t>(i)]) ||
                tiltMultipliers[static_cast<size_t>(i)] < 0.0f)
            {
                outError = "IES tilt multipliers must be non-negative finite numbers.";
                return false;
            }
        }
        tiltMultiplier = TiltMultiplierAtZero(tiltAngles, tiltMultipliers);
    }

    int numLamps = 0;
    float lumensPerLamp = 0.0f;
    float candelaMultiplier = 0.0f;
    int numVertical = 0;
    int numHorizontal = 0;
    int photometricType = 0;
    int unitsType = 0;
    float width = 0.0f;
    float length = 0.0f;
    float height = 0.0f;
    float ballastFactor = 0.0f;
    float futureUse = 0.0f;
    float inputWatts = 0.0f;

    if (!reader.NextInt(numLamps) || !reader.NextFloat(lumensPerLamp) || !reader.NextFloat(candelaMultiplier) ||
        !reader.NextInt(numVertical) || !reader.NextInt(numHorizontal) || !reader.NextInt(photometricType) ||
        !reader.NextInt(unitsType) || !reader.NextFloat(width) || !reader.NextFloat(length) ||
        !reader.NextFloat(height) || !reader.NextFloat(ballastFactor) || !reader.NextFloat(futureUse) ||
        !reader.NextFloat(inputWatts))
    {
        outError = "IES numeric header is malformed; expected lamp count, lumens, candela multiplier, angle counts, "
                   "photometric type, units type, dimensions, ballast factor, future use and input watts.";
        return false;
    }

    if (numLamps < 1)
    {
        outError = "IES lamp count must be at least 1.";
        return false;
    }
    if (lumensPerLamp < -1.0f)
    {
        outError = "IES lumens per lamp must be -1 (absolute photometry) or non-negative.";
        return false;
    }
    if (!(candelaMultiplier > 0.0f) || !std::isfinite(candelaMultiplier))
    {
        outError = "IES candela multiplier must be positive and finite.";
        return false;
    }
    if (numVertical < 1 || numVertical > 4096 || numHorizontal < 1 || numHorizontal > 4096)
    {
        outError = "IES angle counts must be between 1 and 4096.";
        return false;
    }
    const uint64_t candelaCount64 = static_cast<uint64_t>(numVertical) * static_cast<uint64_t>(numHorizontal);
    if (candelaCount64 > 262144u)
    {
        outError = "IES angle table is too large; keep the candela table at or below 262144 values.";
        return false;
    }
    if (photometricType < 1 || photometricType > 3)
    {
        outError = "IES photometric type must be 1 (Type C), 2 (Type B), or 3 (Type A).";
        return false;
    }
    if (unitsType != 1 && unitsType != 2)
    {
        outError = "IES units type must be 1 (feet) or 2 (meters).";
        return false;
    }
    if (ballastFactor < 0.0f || inputWatts < 0.0f)
    {
        outError = "IES ballast factor and input watts must be non-negative.";
        return false;
    }

    const IesPhotometricType type = static_cast<IesPhotometricType>(photometricType);
    const bool typeC = type == IesPhotometricType::TypeC;
    const float verticalMin = typeC ? 0.0f : -90.0f;
    const float verticalMax = typeC ? 180.0f : 90.0f;
    const float horizontalMin = typeC ? 0.0f : -90.0f;
    const float horizontalMax = typeC ? 360.0f : 90.0f;

    std::vector<float> verticalAngles(static_cast<size_t>(numVertical));
    for (int i = 0; i < numVertical; ++i)
    {
        if (!reader.NextFloat(verticalAngles[static_cast<size_t>(i)]))
        {
            outError = "IES vertical angle table is missing a finite number.";
            return false;
        }
        const float angle = verticalAngles[static_cast<size_t>(i)];
        if (angle < verticalMin - kAngleEpsilon || angle > verticalMax + kAngleEpsilon)
        {
            outError = "IES vertical angle " + std::to_string(angle) + " is outside [" +
                       std::to_string(verticalMin) + ", " + std::to_string(verticalMax) + "] for the photometric type.";
            return false;
        }
        if (i > 0 && !(angle > verticalAngles[static_cast<size_t>(i - 1)]))
        {
            outError = "IES vertical angles must be strictly increasing.";
            return false;
        }
    }

    std::vector<float> horizontalAngles(static_cast<size_t>(numHorizontal));
    for (int i = 0; i < numHorizontal; ++i)
    {
        if (!reader.NextFloat(horizontalAngles[static_cast<size_t>(i)]))
        {
            outError = "IES horizontal angle table is missing a finite number.";
            return false;
        }
        const float angle = horizontalAngles[static_cast<size_t>(i)];
        if (angle < horizontalMin - kAngleEpsilon || angle > horizontalMax + kAngleEpsilon)
        {
            outError = "IES horizontal angle " + std::to_string(angle) + " is outside [" +
                       std::to_string(horizontalMin) + ", " + std::to_string(horizontalMax) +
                       "] for the photometric type.";
            return false;
        }
        if (i > 0 && !(angle > horizontalAngles[static_cast<size_t>(i - 1)]))
        {
            outError = "IES horizontal angles must be strictly increasing.";
            return false;
        }
    }

    std::vector<float> candela(static_cast<size_t>(candelaCount64));
    for (size_t i = 0; i < candela.size(); ++i)
    {
        float value = 0.0f;
        if (!reader.NextFloat(value))
        {
            outError = "IES candela table is missing a finite value at index " + std::to_string(i) + ".";
            return false;
        }
        if (value < 0.0f)
        {
            outError = "IES candela value " + std::to_string(value) + " at index " + std::to_string(i) +
                       " is negative; use non-negative candela values.";
            return false;
        }
        candela[i] = value;
    }

    if (!reader.AtEnd())
    {
        outError = "IES file has unexpected trailing numeric data after the candela table.";
        return false;
    }

    float peak = 0.0f;
    for (float& value : candela)
    {
        value *= candelaMultiplier * tiltMultiplier;
        if (!std::isfinite(value) || value < 0.0f)
        {
            outError = "IES candela value overflows or is negative after scaling by the candela multiplier.";
            return false;
        }
        peak = std::max(peak, value);
    }
    if (!(peak > 0.0f))
    {
        outError = "IES candela data has no positive value; provide at least one non-zero candela sample.";
        return false;
    }
    for (float& value : candela)
        value /= peak;

    IesProfile profile;
    profile.m_PhotometricType = type;
    profile.m_Version = version;
    profile.m_PeakCandela = peak;
    profile.m_VerticalAngles = std::move(verticalAngles);
    profile.m_HorizontalAngles = std::move(horizontalAngles);
    profile.m_NormalizedCandela = std::move(candela);
    profile.BakeCanonicalGrid();
    out = std::move(profile);
    return true;
}

float IesProfile::FoldHorizontal(float degrees) const
{
    const size_t count = m_HorizontalAngles.size();
    if (count <= 1)
        return m_HorizontalAngles.empty() ? 0.0f : m_HorizontalAngles.front();
    const float low = m_HorizontalAngles.front();
    const float high = m_HorizontalAngles.back();
    const float span = high - low;
    if (span >= 360.0f - kAngleEpsilon)
    {
        float angle = std::fmod(degrees - low, 360.0f);
        if (angle < 0.0f)
            angle += 360.0f;
        return low + angle;
    }
    if (low >= -kAngleEpsilon && high <= 90.0f + kAngleEpsilon)
    {
        float angle = std::fmod(degrees, 360.0f);
        if (angle < 0.0f)
            angle += 360.0f;
        if (angle > 270.0f)
            angle = 360.0f - angle;
        else if (angle > 180.0f)
            angle -= 180.0f;
        else if (angle > 90.0f)
            angle = 180.0f - angle;
        return std::clamp(angle, low, high);
    }
    if (low >= -kAngleEpsilon && high <= 180.0f + kAngleEpsilon)
    {
        float angle = std::fmod(degrees, 360.0f);
        if (angle < 0.0f)
            angle += 360.0f;
        if (angle > 180.0f)
            angle = 360.0f - angle;
        return std::clamp(angle, low, high);
    }
    if (low >= -90.0f - kAngleEpsilon && high <= 90.0f + kAngleEpsilon)
    {
        float angle = std::fmod(degrees, 180.0f);
        if (angle > 90.0f)
            angle -= 180.0f;
        return std::clamp(angle, low, high);
    }
    float angle = std::fmod(degrees, 360.0f);
    if (angle > 180.0f)
        angle -= 360.0f;
    return std::clamp(angle, low, high);
}

float IesProfile::Sample(float verticalDegrees, float horizontalDegrees) const
{
    const size_t verticalCount = m_VerticalAngles.size();
    const size_t horizontalCount = m_HorizontalAngles.size();
    if (verticalCount == 0 || horizontalCount == 0 ||
        m_NormalizedCandela.size() != verticalCount * horizontalCount)
        return 0.0f;
    if (!std::isfinite(verticalDegrees) || !std::isfinite(horizontalDegrees))
        return 0.0f;
    if (verticalDegrees < m_VerticalAngles.front() - kAngleEpsilon ||
        verticalDegrees > m_VerticalAngles.back() + kAngleEpsilon)
        return 0.0f;
    const float vertical = std::clamp(verticalDegrees, m_VerticalAngles.front(), m_VerticalAngles.back());

    size_t v0 = 0;
    size_t v1 = 0;
    float vt = 0.0f;
    if (verticalCount > 1)
    {
        const auto it = std::upper_bound(m_VerticalAngles.begin(), m_VerticalAngles.end(), vertical);
        const size_t upper = static_cast<size_t>(it - m_VerticalAngles.begin());
        if (upper == 0)
            v0 = v1 = 0;
        else if (upper >= verticalCount)
            v0 = v1 = verticalCount - 1;
        else
        {
            v0 = upper - 1;
            v1 = upper;
            const float span = m_VerticalAngles[v1] - m_VerticalAngles[v0];
            vt = span > 0.0f ? Math::Clamp01((vertical - m_VerticalAngles[v0]) / span) : 0.0f;
        }
    }

    size_t h0 = 0;
    size_t h1 = 0;
    float ht = 0.0f;
    if (horizontalCount > 1)
    {
        const float horizontal =
            std::clamp(FoldHorizontal(horizontalDegrees), m_HorizontalAngles.front(), m_HorizontalAngles.back());
        const auto it = std::upper_bound(m_HorizontalAngles.begin(), m_HorizontalAngles.end(), horizontal);
        const size_t upper = static_cast<size_t>(it - m_HorizontalAngles.begin());
        if (upper == 0)
            h0 = h1 = 0;
        else if (upper >= horizontalCount)
            h0 = h1 = horizontalCount - 1;
        else
        {
            h0 = upper - 1;
            h1 = upper;
            const float span = m_HorizontalAngles[h1] - m_HorizontalAngles[h0];
            ht = span > 0.0f ? Math::Clamp01((horizontal - m_HorizontalAngles[h0]) / span) : 0.0f;
        }
    }

    const auto at = [&](size_t horizontalIndex, size_t verticalIndex) {
        return m_NormalizedCandela[horizontalIndex * verticalCount + verticalIndex];
    };
    const float low = at(h0, v0) * (1.0f - ht) + at(h1, v0) * ht;
    const float high = at(h0, v1) * (1.0f - ht) + at(h1, v1) * ht;
    return low * (1.0f - vt) + high * vt;
}

float IesProfile::SampleDirection(float x, float y, float z) const
{
    const float length = std::sqrt(x * x + y * y + z * z);
    if (!(length > 0.0f))
        return 0.0f;
    x /= length;
    y /= length;
    z /= length;
    const float gamma = std::acos(std::clamp(z, -1.0f, 1.0f)) * kRadiansToDegrees;
    float beta = 0.0f;
    if (x * x + y * y > 1e-12f)
    {
        beta = std::atan2(y, x) * kRadiansToDegrees;
        if (beta < 0.0f)
            beta += 360.0f;
    }
    if (m_PhotometricType == IesPhotometricType::TypeC)
        return Sample(gamma, beta);
    return Sample(90.0f - gamma, beta);
}

void IesProfile::BakeCanonicalGrid()
{
    constexpr uint32_t kVertical = kIesProfileVerticalSamples;
    constexpr uint32_t kHorizontal = kIesProfileHorizontalSamples;
    const double dGamma = kPi / static_cast<double>(kVertical - 1);
    const double dBeta = 2.0 * kPi / static_cast<double>(kHorizontal);
    m_CanonicalGrid.resize(kIesProfileSampleCount);
    double sum = 0.0;
    for (uint32_t v = 0; v < kVertical; ++v)
    {
        const float gamma = static_cast<float>(v * dGamma);
        const float sinGamma = std::sin(gamma);
        const float cosGamma = std::cos(gamma);
        double row = 0.0;
        for (uint32_t h = 0; h < kHorizontal; ++h)
        {
            const float beta = static_cast<float>(h * dBeta);
            const float sample = SampleDirection(sinGamma * std::cos(beta), sinGamma * std::sin(beta), cosGamma);
            m_CanonicalGrid[v * kHorizontal + h] = sample;
            row += sample;
        }
        // The poles have zero solid angle.
        if (v != 0 && v + 1 != kVertical)
            sum += sinGamma * row;
    }
    m_EffectiveSolidAngleSr = static_cast<float>(sum * dGamma * dBeta);
}

bool LightProfileLibrary::Register(uint16_t id, IesProfile profile, std::string* outError)
{
    if (id < kIesProfileIdFirst || id > kIesProfileIdLast)
    {
        if (outError)
            *outError = "IES profile ID " + std::to_string(id) + " is outside the reserved range " +
                        std::to_string(kIesProfileIdFirst) + "-" + std::to_string(kIesProfileIdLast) + ".";
        return false;
    }
    if (m_Profiles.Contains(id))
    {
        if (outError)
            *outError = "IES profile ID " + std::to_string(id) + " is already registered.";
        return false;
    }
    m_Profiles.InsertOrAssign(id, std::move(profile));
    return true;
}

const IesProfile* LightProfileLibrary::Find(uint16_t id) const
{
    return m_Profiles.Find(id);
}

size_t LightProfileLibrary::LoadDirectory(const std::filesystem::path& directory, std::vector<std::string>* outWarnings)
{
    std::error_code error;
    if (!std::filesystem::is_directory(directory, error))
        return 0;

    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator(directory, error))
    {
        if (error)
            break;
        std::error_code entryError;
        if (!entry.is_regular_file(entryError) || entryError)
            continue;
        std::string extension = entry.path().extension().string();
        for (char& c : extension)
            if (c >= 'A' && c <= 'Z')
                c = static_cast<char>(c - 'A' + 'a');
        if (extension == ".ies")
            files.push_back(entry.path());
    }
    std::sort(files.begin(), files.end(), [](const auto& a, const auto& b) {
        return a.filename().string() < b.filename().string();
    });

    FlatSet<uint16_t> usedIds;
    for (const auto& file : files)
    {
        uint16_t id = 0;
        if (TryParseReservedId(file.stem().string(), id))
            usedIds.Insert(id);
    }

    size_t loaded = 0;
    for (const auto& file : files)
    {
        uint16_t id = 0;
        if (!TryParseReservedId(file.stem().string(), id))
        {
            uint32_t candidate = kIesProfileIdFirst;
            while (candidate <= kIesProfileIdLast &&
                   (usedIds.Contains(static_cast<uint16_t>(candidate)) || m_Profiles.Contains(static_cast<uint16_t>(candidate))))
                ++candidate;
            if (candidate > kIesProfileIdLast)
            {
                if (outWarnings)
                    outWarnings->push_back(file.filename().string() + ": no free IES profile ID in the reserved range.");
                continue;
            }
            id = static_cast<uint16_t>(candidate);
        }
        else if (m_Profiles.Contains(id))
        {
            if (outWarnings)
                outWarnings->push_back(file.filename().string() + ": IES profile ID " + std::to_string(id) +
                                       " is already loaded; rename one file or remove it.");
            continue;
        }

        std::ifstream stream(file, std::ios::binary);
        if (!stream)
        {
            if (outWarnings)
                outWarnings->push_back(file.filename().string() + ": cannot open IES file.");
            continue;
        }
        const std::string text((std::istreambuf_iterator<char>(stream)), std::istreambuf_iterator<char>());
        IesProfile profile;
        std::string parseError;
        if (!IesProfile::Parse(text, profile, parseError))
        {
            if (outWarnings)
                outWarnings->push_back(file.filename().string() + ": " + parseError);
            continue;
        }
        std::string registerError;
        if (!Register(id, std::move(profile), &registerError))
        {
            if (outWarnings)
                outWarnings->push_back(file.filename().string() + ": " + registerError);
            continue;
        }
        usedIds.Insert(id);
        ++loaded;
    }
    return loaded;
}

} // namespace GameEngine::Components
