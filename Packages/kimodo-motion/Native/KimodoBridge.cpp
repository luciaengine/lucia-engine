#include "KimodoBridge.h"

#include "Mathematics/Quaternion.h"
#include "Mathematics/Vector3.h"
#include "Types/StringUtils.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <numbers>
#include <sstream>
#include <unordered_map>

namespace GameEngine::KimodoMotion
{
namespace
{

using Animation::CanonicalHumanoidPose;
using Animation::HumanBone;
using Mathematics::Quaternion;
using Mathematics::Vector3;

constexpr float kRadToDeg = 180.0f / std::numbers::pi_v<float>;
constexpr float kDegToRad = std::numbers::pi_v<float> / 180.0f;

void QuaternionToZxyEulerDegrees(const Quaternion& q, float& outZ, float& outX, float& outY)
{
    const glm::quat& g = q.GetGLM();
    const float w = g.w, x = g.x, y = g.y, z = g.z;
    // ZXY rotation decomposition matching BVH channel declaration order.
    const float sinX = std::clamp(2.0f * (w * x - y * z), -1.0f, 1.0f);
    outX = std::asin(sinX) * kRadToDeg;
    outZ = std::atan2(2.0f * (w * z + x * y), 1.0f - 2.0f * (x * x + z * z)) * kRadToDeg;
    outY = std::atan2(2.0f * (w * y + x * z), 1.0f - 2.0f * (x * x + y * y)) * kRadToDeg;
}

Quaternion ZxyEulerDegreesToQuaternion(float zDeg, float xDeg, float yDeg)
{
    const Quaternion qz = Quaternion::FromAxisAngle(Vector3(0.0f, 0.0f, 1.0f), zDeg * kDegToRad);
    const Quaternion qx = Quaternion::FromAxisAngle(Vector3(1.0f, 0.0f, 0.0f), xDeg * kDegToRad);
    const Quaternion qy = Quaternion::FromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), yDeg * kDegToRad);
    return (qz * qx * qy).Normalized();
}

Vector3 ResolveBvhOffset(const KimodoJointDescriptor* desc, bool standardTPose)
{
    Vector3 off = desc->RestOffset;
    if (!standardTPose)
        return off;

    // Canonical horizontal T-pose rest offsets: align arm/shoulder offsets strictly onto +-X.
    switch (desc->MappedBone)
    {
    case HumanBone::LeftUpperArm:
    case HumanBone::LeftLowerArm:
    case HumanBone::LeftHand:
        off.y = 0.0f;
        off.z = 0.0f;
        break;
    case HumanBone::RightUpperArm:
    case HumanBone::RightLowerArm:
    case HumanBone::RightHand:
        off.y = 0.0f;
        off.z = 0.0f;
        break;
    case HumanBone::LeftUpperLeg:
    case HumanBone::RightUpperLeg:
    case HumanBone::LeftLowerLeg:
    case HumanBone::RightLowerLeg:
    case HumanBone::LeftFoot:
    case HumanBone::RightFoot:
        off.z = 0.0f;
        break;
    default:
        break;
    }
    return off;
}

void WriteBvhNode(std::ostringstream& out,
                  const std::vector<const KimodoJointDescriptor*>& active,
                  const std::vector<std::vector<size_t>>& children,
                  size_t idx,
                  int depth,
                  bool standardTPose)
{
    const std::string indent(static_cast<size_t>(depth) * 2u, ' ');
    const KimodoJointDescriptor* desc = active[idx];
    const bool isRoot = (depth == 0);
    const Vector3 offset = ResolveBvhOffset(desc, standardTPose);
    out << indent << (isRoot ? "ROOT " : "JOINT ") << desc->Name << "\n";
    out << indent << "{\n";
    out << indent << "  OFFSET " << std::fixed << std::setprecision(4)
        << offset.x << " " << offset.y << " " << offset.z << "\n";
    if (isRoot)
        out << indent << "  CHANNELS 6 Xposition Yposition Zposition Zrotation Xrotation Yrotation\n";
    else
        out << indent << "  CHANNELS 3 Zrotation Xrotation Yrotation\n";

    if (children[idx].empty())
    {
        out << indent << "  End Site\n" << indent << "  {\n"
            << indent << "    OFFSET 0.0000 0.0500 0.0000\n"
            << indent << "  }\n";
    }
    else
    {
        for (size_t childIdx : children[idx])
            WriteBvhNode(out, active, children, childIdx, depth + 1, standardTPose);
    }
    out << indent << "}\n";
}

void CollectBvhOrder(const std::vector<std::vector<size_t>>& children,
                     size_t idx,
                     std::vector<size_t>& outOrder)
{
    outOrder.push_back(idx);
    for (size_t childIdx : children[idx])
        CollectBvhOrder(children, childIdx, outOrder);
}

// --- Minimal clean-room JSON writer & recursive-descent reader ---

std::string EscapeJsonString(std::string_view input)
{
    std::string out;
    out.reserve(input.size() + 2u);
    for (char c : input)
    {
        switch (c)
        {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default: out.push_back(c); break;
        }
    }
    return out;
}

struct JsonValue
{
    enum class Kind { Null, Bool, Number, String, Array, Object };
    Kind Type = Kind::Null;
    bool BoolVal = false;
    double NumVal = 0.0;
    std::string StrVal;
    std::vector<JsonValue> ArrVal;
    std::unordered_map<std::string, JsonValue> ObjVal;

    const JsonValue* Find(const std::string& key) const
    {
        if (Type != Kind::Object) return nullptr;
        const auto it = ObjVal.find(key);
        return (it != ObjVal.end()) ? &it->second : nullptr;
    }
};

class JsonParser
{
  public:
    explicit JsonParser(std::string_view src) : m_Src(src) {}

    bool Parse(JsonValue& out, std::string* outError)
    {
        SkipWs();
        if (!ParseValue(out, outError))
            return false;
        SkipWs();
        return true;
    }

  private:
    void SkipWs()
    {
        while (m_Pos < m_Src.size() && std::isspace(static_cast<unsigned char>(m_Src[m_Pos])))
            ++m_Pos;
    }

    bool Fail(std::string* outError, const char* msg) const
    {
        if (outError) *outError = msg;
        return false;
    }

    bool ParseString(std::string& out, std::string* outError)
    {
        if (m_Pos >= m_Src.size() || m_Src[m_Pos] != '"')
            return Fail(outError, "Expected JSON string");
        ++m_Pos;
        out.clear();
        while (m_Pos < m_Src.size())
        {
            const char c = m_Src[m_Pos++];
            if (c == '"') return true;
            if (c == '\\')
            {
                if (m_Pos >= m_Src.size()) return Fail(outError, "Truncated JSON escape");
                const char esc = m_Src[m_Pos++];
                switch (esc)
                {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                default: out.push_back(esc); break;
                }
            }
            else
            {
                out.push_back(c);
            }
        }
        return Fail(outError, "Unterminated JSON string");
    }

    bool ParseNumber(double& out, std::string* outError)
    {
        const size_t start = m_Pos;
        if (m_Pos < m_Src.size() && (m_Src[m_Pos] == '-' || m_Src[m_Pos] == '+')) ++m_Pos;
        while (m_Pos < m_Src.size() && std::isdigit(static_cast<unsigned char>(m_Src[m_Pos]))) ++m_Pos;
        if (m_Pos < m_Src.size() && m_Src[m_Pos] == '.')
        {
            ++m_Pos;
            while (m_Pos < m_Src.size() && std::isdigit(static_cast<unsigned char>(m_Src[m_Pos]))) ++m_Pos;
        }
        if (m_Pos < m_Src.size() && (m_Src[m_Pos] == 'e' || m_Src[m_Pos] == 'E'))
        {
            ++m_Pos;
            if (m_Pos < m_Src.size() && (m_Src[m_Pos] == '-' || m_Src[m_Pos] == '+')) ++m_Pos;
            while (m_Pos < m_Src.size() && std::isdigit(static_cast<unsigned char>(m_Src[m_Pos]))) ++m_Pos;
        }
        if (m_Pos == start) return Fail(outError, "Expected JSON number");
        const std::string token(m_Src.substr(start, m_Pos - start));
        try
        {
            out = std::stod(token);
        }
        catch (...)
        {
            return Fail(outError, "Invalid JSON number");
        }
        return true;
    }

    bool ParseValue(JsonValue& out, std::string* outError)
    {
        SkipWs();
        if (m_Pos >= m_Src.size()) return Fail(outError, "Unexpected end of JSON");
        const char ch = m_Src[m_Pos];
        if (ch == '{')
        {
            out.Type = JsonValue::Kind::Object;
            ++m_Pos;
            SkipWs();
            if (m_Pos < m_Src.size() && m_Src[m_Pos] == '}')
            {
                ++m_Pos;
                return true;
            }
            while (m_Pos < m_Src.size())
            {
                SkipWs();
                std::string key;
                if (!ParseString(key, outError)) return false;
                SkipWs();
                if (m_Pos >= m_Src.size() || m_Src[m_Pos] != ':')
                    return Fail(outError, "Expected ':' in JSON object");
                ++m_Pos;
                JsonValue val;
                if (!ParseValue(val, outError)) return false;
                out.ObjVal.emplace(std::move(key), std::move(val));
                SkipWs();
                if (m_Pos < m_Src.size() && m_Src[m_Pos] == ',')
                {
                    ++m_Pos;
                    continue;
                }
                if (m_Pos < m_Src.size() && m_Src[m_Pos] == '}')
                {
                    ++m_Pos;
                    return true;
                }
                return Fail(outError, "Expected ',' or '}' in JSON object");
            }
            return Fail(outError, "Unterminated JSON object");
        }
        if (ch == '[')
        {
            out.Type = JsonValue::Kind::Array;
            ++m_Pos;
            SkipWs();
            if (m_Pos < m_Src.size() && m_Src[m_Pos] == ']')
            {
                ++m_Pos;
                return true;
            }
            while (m_Pos < m_Src.size())
            {
                JsonValue elem;
                if (!ParseValue(elem, outError)) return false;
                out.ArrVal.push_back(std::move(elem));
                SkipWs();
                if (m_Pos < m_Src.size() && m_Src[m_Pos] == ',')
                {
                    ++m_Pos;
                    continue;
                }
                if (m_Pos < m_Src.size() && m_Src[m_Pos] == ']')
                {
                    ++m_Pos;
                    return true;
                }
                return Fail(outError, "Expected ',' or ']' in JSON array");
            }
            return Fail(outError, "Unterminated JSON array");
        }
        if (ch == '"')
        {
            out.Type = JsonValue::Kind::String;
            return ParseString(out.StrVal, outError);
        }
        if (m_Src.substr(m_Pos, 4) == "true")
        {
            out.Type = JsonValue::Kind::Bool;
            out.BoolVal = true;
            m_Pos += 4;
            return true;
        }
        if (m_Src.substr(m_Pos, 5) == "false")
        {
            out.Type = JsonValue::Kind::Bool;
            out.BoolVal = false;
            m_Pos += 5;
            return true;
        }
        if (m_Src.substr(m_Pos, 4) == "null")
        {
            out.Type = JsonValue::Kind::Null;
            m_Pos += 4;
            return true;
        }
        out.Type = JsonValue::Kind::Number;
        return ParseNumber(out.NumVal, outError);
    }

    std::string_view m_Src;
    size_t m_Pos = 0u;
};

const char* ConstraintKindToJsonKey(KimodoConstraintKind kind)
{
    switch (kind)
    {
    case KimodoConstraintKind::RootWaypoint2D: return "root2d";
    case KimodoConstraintKind::DensePath2D: return "dense_path";
    case KimodoConstraintKind::EndEffector: return "end_effector";
    case KimodoConstraintKind::FullBodyKeyframe: return "fullbody";
    }
    return "root2d";
}

KimodoConstraintKind ConstraintKindFromJsonKey(std::string_view key)
{
    if (EqualsIgnoreCase(key, "dense_path") || EqualsIgnoreCase(key, "densepath"))
        return KimodoConstraintKind::DensePath2D;
    if (EqualsIgnoreCase(key, "end_effector") || EqualsIgnoreCase(key, "endeffector"))
        return KimodoConstraintKind::EndEffector;
    if (EqualsIgnoreCase(key, "fullbody") || EqualsIgnoreCase(key, "full_body"))
        return KimodoConstraintKind::FullBodyKeyframe;
    return KimodoConstraintKind::RootWaypoint2D;
}

bool ReadWholeTextFile(const std::filesystem::path& path, std::string& outText, std::string* outError)
{
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open())
    {
        if (outError) *outError = "Unable to open file: " + path.generic_string();
        return false;
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    outText = ss.str();
    return true;
}

bool WriteWholeTextFile(const std::filesystem::path& path, std::string_view text, std::string* outError)
{
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
    {
        if (outError) *outError = "Unable to create file: " + path.generic_string();
        return false;
    }
    out.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (!out.good())
    {
        if (outError) *outError = "Write failed: " + path.generic_string();
        return false;
    }
    return true;
}

} // namespace

bool ExportKimodoMotionToBvh(const KimodoMotionClip& clip, std::string& outBvh)
{
    return ExportKimodoMotionToBvh(clip, false, outBvh);
}

bool ExportKimodoMotionToBvh(const KimodoMotionClip& clip, bool standardTPose, std::string& outBvh)
{
    if (clip.Frames.empty() || clip.Fps <= 0.0f)
        return false;

    const auto table = GetKimodoJointTable(clip.SkeletonKind);
    std::vector<const KimodoJointDescriptor*> active;
    std::vector<int32> remap(table.size(), -1);
    for (size_t i = 0u; i < table.size(); ++i)
    {
        if (clip.SkeletonKind == KimodoSkeletonKind::Soma && clip.Core30Only && !table[i].IsCore30)
            continue;
        remap[i] = static_cast<int32>(active.size());
        active.push_back(&table[i]);
    }
    if (active.empty())
        return false;

    std::vector<std::vector<size_t>> children(active.size());
    size_t rootIdx = 0u;
    for (size_t i = 0u; i < active.size(); ++i)
    {
        const int32 p = active[i]->ParentIndex;
        if (p >= 0 && static_cast<size_t>(p) < remap.size() && remap[static_cast<size_t>(p)] >= 0)
            children[static_cast<size_t>(remap[static_cast<size_t>(p)])].push_back(i);
        else
            rootIdx = i;
    }

    std::vector<size_t> order;
    order.reserve(active.size());
    CollectBvhOrder(children, rootIdx, order);

    std::ostringstream out;
    out << "HIERARCHY\n";
    WriteBvhNode(out, active, children, rootIdx, 0, standardTPose);
    out << "MOTION\n";
    out << "Frames: " << clip.Frames.size() << "\n";
    out << "Frame Time: " << std::fixed << std::setprecision(6) << (1.0f / clip.Fps) << "\n";
    out << std::fixed << std::setprecision(4);

    for (const CanonicalHumanoidPose& pose : clip.Frames)
    {
        for (size_t oi = 0u; oi < order.size(); ++oi)
        {
            const KimodoJointDescriptor* desc = active[order[oi]];
            if (oi == 0u)
            {
                out << pose.RootTranslation.x << " "
                    << pose.RootTranslation.y << " "
                    << pose.RootTranslation.z << " ";
            }
            const Quaternion q = (desc->MappedBone != HumanBone::None)
                ? pose.GetRotation(desc->MappedBone)
                : Quaternion::Identity();
            float rz = 0.0f, rx = 0.0f, ry = 0.0f;
            QuaternionToZxyEulerDegrees(q, rz, rx, ry);
            out << rz << " " << rx << " " << ry;
            if (oi + 1u < order.size())
                out << " ";
        }
        out << "\n";
    }

    outBvh = out.str();
    return true;
}

bool ParseKimodoMotionFromBvh(std::string_view bvh,
                              KimodoMotionClip& outClip,
                              std::string* outError)
{
    struct BvhJoint
    {
        std::string Name;
        int ChannelCount = 0;
        bool HasPosition = false;
    };

    std::vector<BvhJoint> joints;
    bool inMotion = false;
    float frameTime = 1.0f / 30.0f;
    std::vector<std::vector<float>> frameRows;

    const std::vector<std::string_view> lines = Split(bvh, '\n');
    for (std::string_view rawLine : lines)
    {
        const std::string_view line = TrimWhitespaceView(rawLine);
        if (line.empty())
            continue;

        if (!inMotion)
        {
            if (StartsWithIgnoreCase(line, "MOTION"))
            {
                inMotion = true;
                continue;
            }
            if (StartsWithIgnoreCase(line, "ROOT ") || StartsWithIgnoreCase(line, "JOINT "))
            {
                const size_t sp = line.find(' ');
                if (sp != std::string_view::npos)
                {
                    BvhJoint j;
                    j.Name = std::string(TrimWhitespaceView(line.substr(sp + 1u)));
                    joints.push_back(std::move(j));
                }
            }
            else if (StartsWithIgnoreCase(line, "CHANNELS ") && !joints.empty())
            {
                std::istringstream iss{std::string(line)};
                std::string kw;
                int count = 0;
                iss >> kw >> count;
                joints.back().ChannelCount = std::max(0, count);
                joints.back().HasPosition = (count >= 6);
            }
            continue;
        }

        if (StartsWithIgnoreCase(line, "Frames:"))
            continue;
        if (StartsWithIgnoreCase(line, "Frame Time:"))
        {
            const std::string_view rest = TrimWhitespaceView(line.substr(11u));
            try
            {
                const float parsed = std::stof(std::string(rest));
                if (std::isfinite(parsed) && parsed > 1e-5f)
                    frameTime = parsed;
            }
            catch (...)
            {
            }
            continue;
        }

        std::istringstream iss{std::string(line)};
        std::vector<float> values;
        float val = 0.0f;
        while (iss >> val)
            values.push_back(val);
        if (!values.empty())
            frameRows.push_back(std::move(values));
    }

    if (joints.empty() || frameRows.empty())
    {
        if (outError) *outError = "BVH contains no joints or motion frames.";
        return false;
    }

    const bool isG1 = EqualsIgnoreCase(joints.front().Name, "pelvis");
    outClip = KimodoMotionClip{};
    outClip.SkeletonKind = isG1 ? KimodoSkeletonKind::G1 : KimodoSkeletonKind::Soma;
    outClip.Core30Only = isG1 || (joints.size() <= kSomaCoreJointCount);
    outClip.Fps = std::clamp(1.0f / frameTime, 5.0f, 120.0f);
    outClip.DurationSeconds = (frameRows.size() > 1u)
        ? static_cast<float>(frameRows.size() - 1u) / outClip.Fps
        : frameTime;
    outClip.Frames.reserve(frameRows.size());
    outClip.Trajectory.reserve(frameRows.size());

    for (size_t f = 0u; f < frameRows.size(); ++f)
    {
        const std::vector<float>& row = frameRows[f];
        CanonicalHumanoidPose pose;
        pose.Reset();

        size_t cursor = 0u;
        Vector3 rootPos(0.0f, isG1 ? 0.78f : 0.96f, 0.0f);
        float headingRad = 0.0f;

        for (size_t ji = 0u; ji < joints.size(); ++ji)
        {
            const BvhJoint& j = joints[ji];
            if (j.ChannelCount <= 0 || cursor + static_cast<size_t>(j.ChannelCount) > row.size())
                break;

            if (j.HasPosition && j.ChannelCount >= 6)
            {
                rootPos = Vector3(row[cursor], row[cursor + 1u], row[cursor + 2u]);
                pose.SetRootTranslation(rootPos);
                const Quaternion q = ZxyEulerDegreesToQuaternion(row[cursor + 3u], row[cursor + 4u], row[cursor + 5u]);
                headingRad = row[cursor + 5u] * kDegToRad;
                HumanBone bone = MapKimodoJointToHumanBone(outClip.SkeletonKind, j.Name);
                if (bone == HumanBone::None)
                    bone = Animation::HumanBoneFromString(j.Name);
                if (bone != HumanBone::None)
                    pose.SetRotation(bone, q);
            }
            else if (j.ChannelCount >= 3)
            {
                const Quaternion q = ZxyEulerDegreesToQuaternion(row[cursor], row[cursor + 1u], row[cursor + 2u]);
                HumanBone bone = MapKimodoJointToHumanBone(outClip.SkeletonKind, j.Name);
                if (bone == HumanBone::None)
                    bone = Animation::HumanBoneFromString(j.Name);
                if (bone != HumanBone::None)
                    pose.SetRotation(bone, q);
            }
            cursor += static_cast<size_t>(j.ChannelCount);
        }

        pose.Sanitize();
        outClip.Frames.push_back(pose);

        KimodoTrajectorySample traj{};
        traj.TimeSeconds = static_cast<float>(f) / outClip.Fps;
        traj.RootX = rootPos.x;
        traj.RootY = 0.0f;
        traj.RootZ = rootPos.z;
        traj.HeadingRadians = headingRad;
        traj.LeftFootContact = true;
        traj.RightFootContact = true;
        outClip.Trajectory.push_back(traj);
    }

    return !outClip.Frames.empty();
}

std::string SerializeKimodoRequestJson(const KimodoMotionRequest& request)
{
    std::ostringstream out;
    out << std::fixed << std::setprecision(4);
    out << "{";
    out << "\"dataset\":\"" << (request.Dataset == KimodoDataset::UnitreeG1 ? "unitree_g1" : "bones_seed") << "\",";
    out << "\"skeleton\":\"" << (request.SkeletonKind == KimodoSkeletonKind::G1 ? "g1" : "soma") << "\",";
    out << "\"core30Only\":" << (request.Core30Only ? "true" : "false") << ",";
    out << "\"modelVersion\":\""
        << (request.ModelVersion == KimodoModelVersion::RemotePyTorchServer ? "remote_pytorch" : "local_kinematic_v1")
        << "\",";
    out << "\"prompt\":\"" << EscapeJsonString(request.Prompt) << "\",";
    out << "\"durationSeconds\":" << request.DurationSeconds << ",";
    out << "\"fps\":" << request.Fps << ",";
    out << "\"targetSpeedMps\":" << request.TargetSpeedMps << ",";
    out << "\"looping\":" << (request.Looping ? "true" : "false") << ",";
    out << "\"footLockEnabled\":" << (request.FootLockEnabled ? "true" : "false") << ",";
    out << "\"seed\":" << request.Seed << ",";
    out << "\"numSamples\":" << request.NumSamples << ",";
    out << "\"sampleIndex\":" << request.SampleIndex << ",";
    out << "\"diffusionSteps\":" << request.DiffusionSteps << ",";
    out << "\"useCfg\":" << (request.UseCfg ? "true" : "false") << ",";
    out << "\"cfgTextWeight\":" << request.CfgTextWeight << ",";
    out << "\"cfgConstraintWeight\":" << request.CfgConstraintWeight << ",";
    out << "\"numTransitionFrames\":" << request.NumTransitionFrames << ",";
    out << "\"useSomaLayerSkin\":" << (request.UseSomaLayerSkin ? "true" : "false") << ",";
    out << "\"rootMargin\":" << request.RootMargin << ",";
    out << "\"realRobotRotations\":" << (request.RealRobotRotations ? "true" : "false") << ",";
    out << "\"densePathMode\":" << (request.DensePathMode ? "true" : "false") << ",";

    out << "\"waypoints\":[";
    for (size_t i = 0u; i < request.Waypoints.size(); ++i)
    {
        const KimodoWaypoint2D& wp = request.Waypoints[i];
        if (i > 0u) out << ",";
        out << "{\"t\":" << wp.TimeSeconds << ",\"x\":" << wp.X << ",\"z\":" << wp.Z
            << ",\"heading\":" << wp.HeadingRadians
            << ",\"hasHeading\":" << (wp.HasHeading ? "true" : "false") << "}";
    }
    out << "],";

    out << "\"densePath2D\":[";
    for (size_t i = 0u; i < request.DensePath2D.size(); ++i)
    {
        if (i > 0u) out << ",";
        out << "[" << request.DensePath2D[i].X << "," << request.DensePath2D[i].Z << "]";
    }
    out << "],";

    out << "\"endEffectors\":[";
    for (size_t i = 0u; i < request.EndEffectorConstraints.size(); ++i)
    {
        const KimodoEndEffectorConstraint& ee = request.EndEffectorConstraints[i];
        if (i > 0u) out << ",";
        out << "{\"t\":" << ee.TimeSeconds
            << ",\"bone\":\"" << Animation::HumanBoneToString(ee.EffectorBone)
            << "\",\"target\":[" << ee.WorldTarget.x << "," << ee.WorldTarget.y << "," << ee.WorldTarget.z
            << "],\"weight\":" << ee.Weight << "}";
    }
    out << "]}";
    return out.str();
}

bool ParseKimodoRequestJson(std::string_view json,
                            KimodoMotionRequest& outRequest,
                            std::string* outError)
{
    JsonValue root;
    JsonParser parser(json);
    if (!parser.Parse(root, outError) || root.Type != JsonValue::Kind::Object)
        return false;

    outRequest = KimodoMotionRequest{};
    if (const auto* ds = root.Find("dataset"); ds && ds->Type == JsonValue::Kind::String)
        outRequest.Dataset = EqualsIgnoreCase(ds->StrVal, "unitree_g1") ? KimodoDataset::UnitreeG1 : KimodoDataset::BonesSeed;
    if (const auto* sk = root.Find("skeleton"); sk && sk->Type == JsonValue::Kind::String)
        outRequest.SkeletonKind = EqualsIgnoreCase(sk->StrVal, "g1") ? KimodoSkeletonKind::G1 : KimodoSkeletonKind::Soma;
    if (const auto* c30 = root.Find("core30Only"); c30 && c30->Type == JsonValue::Kind::Bool)
        outRequest.Core30Only = c30->BoolVal;
    if (const auto* mv = root.Find("modelVersion"); mv && mv->Type == JsonValue::Kind::String)
    {
        outRequest.ModelVersion = EqualsIgnoreCase(mv->StrVal, "remote_pytorch")
            ? KimodoModelVersion::RemotePyTorchServer
            : KimodoModelVersion::LocalKinematicV1;
    }
    if (const auto* p = root.Find("prompt"); p && p->Type == JsonValue::Kind::String)
        outRequest.Prompt = p->StrVal;
    if (const auto* d = root.Find("durationSeconds"); d && d->Type == JsonValue::Kind::Number)
        outRequest.DurationSeconds = static_cast<float>(d->NumVal);
    if (const auto* f = root.Find("fps"); f && f->Type == JsonValue::Kind::Number)
        outRequest.Fps = static_cast<float>(f->NumVal);
    if (const auto* s = root.Find("targetSpeedMps"); s && s->Type == JsonValue::Kind::Number)
        outRequest.TargetSpeedMps = static_cast<float>(s->NumVal);
    if (const auto* l = root.Find("looping"); l && l->Type == JsonValue::Kind::Bool)
        outRequest.Looping = l->BoolVal;
    if (const auto* fl = root.Find("footLockEnabled"); fl && fl->Type == JsonValue::Kind::Bool)
        outRequest.FootLockEnabled = fl->BoolVal;
    if (const auto* sd = root.Find("seed"); sd && sd->Type == JsonValue::Kind::Number)
        outRequest.Seed = static_cast<uint32>(std::max(0.0, sd->NumVal));
    if (const auto* ns = root.Find("numSamples"); ns && ns->Type == JsonValue::Kind::Number)
        outRequest.NumSamples = std::clamp(static_cast<uint32>(std::max(1.0, ns->NumVal)), 1u, 8u);
    if (const auto* si = root.Find("sampleIndex"); si && si->Type == JsonValue::Kind::Number)
        outRequest.SampleIndex = static_cast<uint32>(std::max(0.0, si->NumVal));
    if (const auto* ds = root.Find("diffusionSteps"); ds && ds->Type == JsonValue::Kind::Number)
        outRequest.DiffusionSteps = std::clamp(static_cast<uint32>(std::max(10.0, ds->NumVal)), 10u, 100u);
    if (const auto* uc = root.Find("useCfg"); uc && uc->Type == JsonValue::Kind::Bool)
        outRequest.UseCfg = uc->BoolVal;
    if (const auto* tw = root.Find("cfgTextWeight"); tw && tw->Type == JsonValue::Kind::Number)
        outRequest.CfgTextWeight = std::clamp(static_cast<float>(tw->NumVal), 0.0f, 10.0f);
    if (const auto* cw = root.Find("cfgConstraintWeight"); cw && cw->Type == JsonValue::Kind::Number)
        outRequest.CfgConstraintWeight = std::clamp(static_cast<float>(cw->NumVal), 0.0f, 10.0f);
    if (const auto* tf = root.Find("numTransitionFrames"); tf && tf->Type == JsonValue::Kind::Number)
        outRequest.NumTransitionFrames = std::clamp(static_cast<uint32>(std::max(1.0, tf->NumVal)), 1u, 30u);
    if (const auto* sl = root.Find("useSomaLayerSkin"); sl && sl->Type == JsonValue::Kind::Bool)
        outRequest.UseSomaLayerSkin = sl->BoolVal;
    if (const auto* rm = root.Find("rootMargin"); rm && rm->Type == JsonValue::Kind::Number)
        outRequest.RootMargin = std::clamp(static_cast<float>(rm->NumVal), 0.0f, 0.5f);
    if (const auto* rr = root.Find("realRobotRotations"); rr && rr->Type == JsonValue::Kind::Bool)
        outRequest.RealRobotRotations = rr->BoolVal;
    if (const auto* dpMode = root.Find("densePathMode"); dpMode && dpMode->Type == JsonValue::Kind::Bool)
        outRequest.DensePathMode = dpMode->BoolVal;

    if (const auto* wps = root.Find("waypoints"); wps && wps->Type == JsonValue::Kind::Array)
    {
        for (const JsonValue& item : wps->ArrVal)
        {
            if (item.Type != JsonValue::Kind::Object) continue;
            KimodoWaypoint2D wp;
            if (const auto* tv = item.Find("t"); tv && tv->Type == JsonValue::Kind::Number) wp.TimeSeconds = static_cast<float>(tv->NumVal);
            if (const auto* xv = item.Find("x"); xv && xv->Type == JsonValue::Kind::Number) wp.X = static_cast<float>(xv->NumVal);
            if (const auto* zv = item.Find("z"); zv && zv->Type == JsonValue::Kind::Number) wp.Z = static_cast<float>(zv->NumVal);
            if (const auto* hv = item.Find("heading"); hv && hv->Type == JsonValue::Kind::Number) wp.HeadingRadians = static_cast<float>(hv->NumVal);
            if (const auto* hh = item.Find("hasHeading"); hh && hh->Type == JsonValue::Kind::Bool) wp.HasHeading = hh->BoolVal;
            outRequest.Waypoints.push_back(wp);
        }
    }

    if (const auto* dp = root.Find("densePath2D"); dp && dp->Type == JsonValue::Kind::Array)
    {
        for (const JsonValue& item : dp->ArrVal)
        {
            if (item.Type == JsonValue::Kind::Array && item.ArrVal.size() >= 2u)
                outRequest.DensePath2D.push_back({static_cast<float>(item.ArrVal[0].NumVal), static_cast<float>(item.ArrVal[1].NumVal)});
        }
    }

    if (const auto* ees = root.Find("endEffectors"); ees && ees->Type == JsonValue::Kind::Array)
    {
        for (const JsonValue& item : ees->ArrVal)
        {
            if (item.Type != JsonValue::Kind::Object) continue;
            KimodoEndEffectorConstraint ee;
            if (const auto* tv = item.Find("t"); tv && tv->Type == JsonValue::Kind::Number) ee.TimeSeconds = static_cast<float>(tv->NumVal);
            if (const auto* bv = item.Find("bone"); bv && bv->Type == JsonValue::Kind::String) ee.EffectorBone = Animation::HumanBoneFromString(bv->StrVal);
            if (const auto* tg = item.Find("target"); tg && tg->Type == JsonValue::Kind::Array && tg->ArrVal.size() >= 3u)
                ee.WorldTarget = Vector3(static_cast<float>(tg->ArrVal[0].NumVal), static_cast<float>(tg->ArrVal[1].NumVal), static_cast<float>(tg->ArrVal[2].NumVal));
            if (const auto* wv = item.Find("weight"); wv && wv->Type == JsonValue::Kind::Number) ee.Weight = static_cast<float>(wv->NumVal);
            outRequest.EndEffectorConstraints.push_back(ee);
        }
    }

    return true;
}

std::string SerializeKimodoResponseJson(const KimodoMotionClip& clip)
{
    std::ostringstream out;
    out << std::fixed << std::setprecision(5);
    out << "{";
    out << "\"skeleton\":\"" << (clip.SkeletonKind == KimodoSkeletonKind::G1 ? "g1" : "soma") << "\",";
    out << "\"core30Only\":" << (clip.Core30Only ? "true" : "false") << ",";
    out << "\"fps\":" << clip.Fps << ",";
    out << "\"durationSeconds\":" << clip.DurationSeconds << ",";
    out << "\"intent\":\"" << KimodoMotionIntentToString(clip.Intent) << "\",";
    out << "\"seed\":" << clip.Seed << ",";
    out << "\"sampleIndex\":" << clip.SampleIndex << ",";
    out << "\"numSamples\":" << clip.NumSamples << ",";
    out << "\"realRobotRotations\":" << (clip.RealRobotRotations ? "true" : "false") << ",";

    out << "\"trajectory\":[";
    for (size_t i = 0u; i < clip.Trajectory.size(); ++i)
    {
        const KimodoTrajectorySample& r = clip.Trajectory[i];
        if (i > 0u) out << ",";
        out << "{\"t\":" << r.TimeSeconds
            << ",\"x\":" << r.RootX << ",\"y\":" << r.RootY << ",\"z\":" << r.RootZ
            << ",\"heading\":" << r.HeadingRadians
            << ",\"lc\":" << (r.LeftFootContact ? "true" : "false")
            << ",\"rc\":" << (r.RightFootContact ? "true" : "false") << "}";
    }
    out << "],";

    out << "\"frames\":[";
    for (size_t f = 0u; f < clip.Frames.size(); ++f)
    {
        const CanonicalHumanoidPose& pose = clip.Frames[f];
        if (f > 0u) out << ",";
        out << "{\"root\":[" << pose.RootTranslation.x << "," << pose.RootTranslation.y << "," << pose.RootTranslation.z << "],\"bones\":{";
        bool firstBone = true;
        for (size_t bi = 1u; bi < Animation::kCanonicalHumanBoneCount; ++bi)
        {
            if (!pose.HasRotation[bi]) continue;
            if (!firstBone) out << ",";
            firstBone = false;
            const auto bone = static_cast<HumanBone>(bi);
            const glm::quat& g = pose.LocalRotations[bi].GetGLM();
            out << "\"" << Animation::HumanBoneToString(bone) << "\":["
                << g.w << "," << g.x << "," << g.y << "," << g.z << "]";
        }
        out << "}}";
    }
    out << "]}";
    return out.str();
}

bool ParseKimodoResponseJson(std::string_view json,
                             KimodoMotionClip& outClip,
                             std::string* outError)
{
    JsonValue root;
    JsonParser parser(json);
    if (!parser.Parse(root, outError) || root.Type != JsonValue::Kind::Object)
        return false;

    outClip = KimodoMotionClip{};
    if (const auto* sk = root.Find("skeleton"); sk && sk->Type == JsonValue::Kind::String)
        outClip.SkeletonKind = EqualsIgnoreCase(sk->StrVal, "g1") ? KimodoSkeletonKind::G1 : KimodoSkeletonKind::Soma;
    if (const auto* c30 = root.Find("core30Only"); c30 && c30->Type == JsonValue::Kind::Bool)
        outClip.Core30Only = c30->BoolVal;
    if (const auto* f = root.Find("fps"); f && f->Type == JsonValue::Kind::Number)
        outClip.Fps = static_cast<float>(f->NumVal);
    if (const auto* d = root.Find("durationSeconds"); d && d->Type == JsonValue::Kind::Number)
        outClip.DurationSeconds = static_cast<float>(d->NumVal);
    if (const auto* in = root.Find("intent"); in && in->Type == JsonValue::Kind::String)
        outClip.Intent = ParseKimodoPromptIntent(in->StrVal);
    if (const auto* sd = root.Find("seed"); sd && sd->Type == JsonValue::Kind::Number)
        outClip.Seed = static_cast<uint32>(std::max(0.0, sd->NumVal));
    if (const auto* si = root.Find("sampleIndex"); si && si->Type == JsonValue::Kind::Number)
        outClip.SampleIndex = static_cast<uint32>(std::max(0.0, si->NumVal));
    if (const auto* ns = root.Find("numSamples"); ns && ns->Type == JsonValue::Kind::Number)
        outClip.NumSamples = std::clamp(static_cast<uint32>(std::max(1.0, ns->NumVal)), 1u, 8u);
    if (const auto* rr = root.Find("realRobotRotations"); rr && rr->Type == JsonValue::Kind::Bool)
        outClip.RealRobotRotations = rr->BoolVal;

    if (const auto* traj = root.Find("trajectory"); traj && traj->Type == JsonValue::Kind::Array)
    {
        for (const JsonValue& item : traj->ArrVal)
        {
            if (item.Type != JsonValue::Kind::Object) continue;
            KimodoTrajectorySample s;
            if (const auto* tv = item.Find("t"); tv && tv->Type == JsonValue::Kind::Number) s.TimeSeconds = static_cast<float>(tv->NumVal);
            if (const auto* xv = item.Find("x"); xv && xv->Type == JsonValue::Kind::Number) s.RootX = static_cast<float>(xv->NumVal);
            if (const auto* yv = item.Find("y"); yv && yv->Type == JsonValue::Kind::Number) s.RootY = static_cast<float>(yv->NumVal);
            if (const auto* zv = item.Find("z"); zv && zv->Type == JsonValue::Kind::Number) s.RootZ = static_cast<float>(zv->NumVal);
            if (const auto* hv = item.Find("heading"); hv && hv->Type == JsonValue::Kind::Number) s.HeadingRadians = static_cast<float>(hv->NumVal);
            if (const auto* lc = item.Find("lc"); lc && lc->Type == JsonValue::Kind::Bool) s.LeftFootContact = lc->BoolVal;
            if (const auto* rc = item.Find("rc"); rc && rc->Type == JsonValue::Kind::Bool) s.RightFootContact = rc->BoolVal;
            outClip.Trajectory.push_back(s);
        }
    }

    if (const auto* frames = root.Find("frames"); frames && frames->Type == JsonValue::Kind::Array)
    {
        for (const JsonValue& item : frames->ArrVal)
        {
            if (item.Type != JsonValue::Kind::Object) continue;
            CanonicalHumanoidPose pose;
            pose.Reset();
            if (const auto* rv = item.Find("root"); rv && rv->Type == JsonValue::Kind::Array && rv->ArrVal.size() >= 3u)
            {
                pose.SetRootTranslation(Vector3(
                    static_cast<float>(rv->ArrVal[0].NumVal),
                    static_cast<float>(rv->ArrVal[1].NumVal),
                    static_cast<float>(rv->ArrVal[2].NumVal)));
            }
            if (const auto* bones = item.Find("bones"); bones && bones->Type == JsonValue::Kind::Object)
            {
                for (const auto& [name, val] : bones->ObjVal)
                {
                    if (val.Type != JsonValue::Kind::Array || val.ArrVal.size() < 4u)
                        continue;
                    HumanBone bone = Animation::HumanBoneFromString(name);
                    if (bone == HumanBone::None)
                        bone = MapKimodoJointToHumanBone(outClip.SkeletonKind, name);
                    if (bone == HumanBone::None)
                        continue;
                    pose.SetRotation(bone, Quaternion(
                        static_cast<float>(val.ArrVal[0].NumVal),
                        static_cast<float>(val.ArrVal[1].NumVal),
                        static_cast<float>(val.ArrVal[2].NumVal),
                        static_cast<float>(val.ArrVal[3].NumVal)));
                }
            }
            pose.Sanitize();
            outClip.Frames.push_back(pose);
        }
    }

    return !outClip.Frames.empty();
}

std::string SerializeKimodoConstraintsJson(const Components::KimodoMotion& comp)
{
    std::ostringstream out;
    out << std::fixed << std::setprecision(4);
    out << "{\n";
    out << "  \"gizmoSpace\": \"" << (comp.GizmoSpace == KimodoGizmoSpace::World ? "world" : "local") << "\",\n";
    out << "  \"densePath\": " << (comp.DensePath ? "true" : "false") << ",\n";
    out << "  \"showOnlyCurrentConstraint\": " << (comp.ShowOnlyCurrentConstraint ? "true" : "false") << ",\n";
    out << "  \"waypointEnd\": [" << comp.WaypointEndX << ", " << comp.WaypointEndZ << "],\n";
    out << "  \"useHandConstraint\": " << (comp.UseHandConstraint ? "true" : "false") << ",\n";
    out << "  \"handTarget\": [" << comp.HandTargetX << ", " << comp.HandTargetY << ", " << comp.HandTargetZ << "],\n";
    out << "  \"constraints\": [";

    const uint32 count = std::min(comp.ConstraintCount, kMaxKimodoConstraints);
    for (uint32 i = 0u; i < count; ++i)
    {
        const KimodoStoredConstraint& c = comp.Constraints[i];
        if (i > 0u) out << ",";
        out << "\n    {";
        out << "\"type\":\"" << ConstraintKindToJsonKey(c.Kind) << "\",";
        out << "\"time\":" << c.TimeSeconds << ",";
        out << "\"effector\":\"" << Animation::HumanBoneToString(EffectorSlotToHumanBone(c.Effector)) << "\",";
        out << "\"posePreset\":" << static_cast<int>(c.PosePreset) << ",";
        out << "\"pos\":[" << c.PosX << "," << c.PosY << "," << c.PosZ << "],";
        out << "\"headingDeg\":" << c.HeadingDeg << ",";
        out << "\"hasHeading\":" << (c.HasHeading != 0u ? "true" : "false") << ",";
        out << "\"weight\":" << c.Weight;
        out << "}";
    }
    if (count > 0u)
        out << "\n  ";
    out << "]\n}\n";
    return out.str();
}

bool ParseKimodoConstraintsJson(std::string_view json,
                                Components::KimodoMotion& outComp,
                                std::string* outError)
{
    JsonValue root;
    JsonParser parser(json);
    if (!parser.Parse(root, outError) || root.Type != JsonValue::Kind::Object)
        return false;

    outComp.ClearAllConstraints();
    if (const auto* gs = root.Find("gizmoSpace"); gs && gs->Type == JsonValue::Kind::String)
        outComp.GizmoSpace = EqualsIgnoreCase(gs->StrVal, "world") ? KimodoGizmoSpace::World : KimodoGizmoSpace::Local;
    if (const auto* dp = root.Find("densePath"); dp && dp->Type == JsonValue::Kind::Bool)
        outComp.DensePath = dp->BoolVal;
    if (const auto* so = root.Find("showOnlyCurrentConstraint"); so && so->Type == JsonValue::Kind::Bool)
        outComp.ShowOnlyCurrentConstraint = so->BoolVal;
    if (const auto* we = root.Find("waypointEnd"); we && we->Type == JsonValue::Kind::Array && we->ArrVal.size() >= 2u)
    {
        outComp.WaypointEndX = static_cast<float>(we->ArrVal[0].NumVal);
        outComp.WaypointEndZ = static_cast<float>(we->ArrVal[1].NumVal);
    }
    if (const auto* uh = root.Find("useHandConstraint"); uh && uh->Type == JsonValue::Kind::Bool)
        outComp.UseHandConstraint = uh->BoolVal;
    if (const auto* ht = root.Find("handTarget"); ht && ht->Type == JsonValue::Kind::Array && ht->ArrVal.size() >= 3u)
    {
        outComp.HandTargetX = static_cast<float>(ht->ArrVal[0].NumVal);
        outComp.HandTargetY = static_cast<float>(ht->ArrVal[1].NumVal);
        outComp.HandTargetZ = static_cast<float>(ht->ArrVal[2].NumVal);
    }

    if (const auto* list = root.Find("constraints"); list && list->Type == JsonValue::Kind::Array)
    {
        for (const JsonValue& item : list->ArrVal)
        {
            if (item.Type != JsonValue::Kind::Object)
                continue;
            if (outComp.ConstraintCount >= kMaxKimodoConstraints)
                break;

            KimodoStoredConstraint c{};
            if (const auto* tv = item.Find("type"); tv && tv->Type == JsonValue::Kind::String)
                c.Kind = ConstraintKindFromJsonKey(tv->StrVal);
            if (const auto* tm = item.Find("time"); tm && tm->Type == JsonValue::Kind::Number)
                c.TimeSeconds = std::max(0.0f, static_cast<float>(tm->NumVal));
            if (const auto* ef = item.Find("effector"); ef && ef->Type == JsonValue::Kind::String)
                c.Effector = HumanBoneToEffectorSlot(Animation::HumanBoneFromString(ef->StrVal));
            if (const auto* pp = item.Find("posePreset"); pp && pp->Type == JsonValue::Kind::Number)
            {
                const int rawPreset = std::clamp(static_cast<int>(std::lround(pp->NumVal)), 0, 8);
                c.PosePreset = static_cast<uint8>(rawPreset);
            }
            if (const auto* ps = item.Find("pos"); ps && ps->Type == JsonValue::Kind::Array && ps->ArrVal.size() >= 3u)
            {
                c.PosX = static_cast<float>(ps->ArrVal[0].NumVal);
                c.PosY = static_cast<float>(ps->ArrVal[1].NumVal);
                c.PosZ = static_cast<float>(ps->ArrVal[2].NumVal);
            }
            if (const auto* hd = item.Find("headingDeg"); hd && hd->Type == JsonValue::Kind::Number)
                c.HeadingDeg = static_cast<float>(hd->NumVal);
            if (const auto* hh = item.Find("hasHeading"); hh && hh->Type == JsonValue::Kind::Bool)
                c.HasHeading = hh->BoolVal ? 1u : 0u;
            if (const auto* wt = item.Find("weight"); wt && wt->Type == JsonValue::Kind::Number)
                c.Weight = std::clamp(static_cast<float>(wt->NumVal), 0.0f, 1.0f);

            outComp.UpsertConstraint(c);
        }
    }

    if (outComp.ConstraintCount > 0u)
        PopulateDraftFromConstraint(outComp, 0u);
    ++outComp.DirtyRevision;
    return true;
}

std::filesystem::path ResolveKimodoExportPath(const std::filesystem::path& exportDir,
                                              std::string_view name,
                                              std::string_view defaultStem,
                                              std::string_view extension)
{
    const std::string_view trimmed = TrimWhitespaceView(name);
    std::string stem(trimmed.empty() ? defaultStem : trimmed);
    for (char& ch : stem)
    {
        if (ch == '/' || ch == '\\' || ch == ':' || ch == '*' || ch == '?' || ch == '"' || ch == '<' || ch == '>' || ch == '|')
            ch = '_';
    }
    if (!extension.empty() && !EndsWithIgnoreCase(stem, extension))
        stem += extension;
    return exportDir / stem;
}

bool SaveKimodoMotionFile(const KimodoMotionClip& clip,
                          const std::filesystem::path& path,
                          KimodoMotionExportFormat format,
                          bool standardTPoseBvh,
                          std::string* outError)
{
    if (format == KimodoMotionExportFormat::Json)
    {
        const std::string json = SerializeKimodoResponseJson(clip);
        return WriteWholeTextFile(path, json, outError);
    }

    std::string bvh;
    if (!ExportKimodoMotionToBvh(clip, standardTPoseBvh, bvh))
    {
        if (outError) *outError = "Cannot export empty motion clip to BVH.";
        return false;
    }
    return WriteWholeTextFile(path, bvh, outError);
}

bool LoadKimodoMotionFile(const std::filesystem::path& path,
                          KimodoMotionClip& outClip,
                          std::string* outError)
{
    std::string content;
    if (!ReadWholeTextFile(path, content, outError))
        return false;

    const std::string ext = ToLowerAscii(path.extension().string());
    if (ext == ".bvh")
        return ParseKimodoMotionFromBvh(content, outClip, outError);
    return ParseKimodoResponseJson(content, outClip, outError);
}

bool SaveKimodoConstraintsFile(const Components::KimodoMotion& comp,
                               const std::filesystem::path& path,
                               std::string* outError)
{
    return WriteWholeTextFile(path, SerializeKimodoConstraintsJson(comp), outError);
}

bool LoadKimodoConstraintsFile(const std::filesystem::path& path,
                               Components::KimodoMotion& outComp,
                               std::string* outError)
{
    std::string content;
    if (!ReadWholeTextFile(path, content, outError))
        return false;
    return ParseKimodoConstraintsJson(content, outComp, outError);
}

ClipKimodoMotionProvider::ClipKimodoMotionProvider(KimodoMotionClip clip)
    : m_Clip(std::move(clip))
{
}

void ClipKimodoMotionProvider::SetClip(KimodoMotionClip clip)
{
    m_Clip = std::move(clip);
}

bool ClipKimodoMotionProvider::EvaluateFrame(float timeSeconds, KimodoJointFrame& outFrame) const
{
    CanonicalHumanoidPose pose;
    KimodoTrajectorySample root;
    if (!SampleKimodoClip(m_Clip, timeSeconds, true, pose, root))
        return false;
    return MapCanonicalPoseToKimodoFrame(pose, m_Clip.SkeletonKind, KimodoBasisOptions{}, m_Clip.Core30Only, outFrame) > 0u;
}

RemoteKimodoMotionProvider::RemoteKimodoMotionProvider(KimodoRemoteEndpointConfig config)
    : m_Config(std::move(config))
{
}

bool RemoteKimodoMotionProvider::GenerateClip(const KimodoMotionRequest& request,
                                              KimodoMotionClip& outClip,
                                              std::string* outError)
{
    m_UsedRemoteLastCall = false;
    if (m_Config.Enabled && !m_Config.EndpointUrl.empty() && m_Transport)
    {
        const std::string reqJson = SerializeKimodoRequestJson(request);
        std::string respJson;
        std::string err;
        if (m_Transport(m_Config.EndpointUrl, reqJson, respJson, err))
        {
            if (ParseKimodoResponseJson(respJson, outClip, &err))
            {
                m_CachedClip = outClip;
                m_UsedRemoteLastCall = true;
                return true;
            }
        }
        if (outError)
            *outError = err;
    }

    // Clean-room offline fallback: synthesize locally via two-stage kinematic solver.
    outClip = GenerateKimodoMotion(request);
    m_CachedClip = outClip;
    return !outClip.Frames.empty();
}

bool RemoteKimodoMotionProvider::EvaluateFrame(float timeSeconds, KimodoJointFrame& outFrame) const
{
    CanonicalHumanoidPose pose;
    KimodoTrajectorySample root;
    if (!SampleKimodoClip(m_CachedClip, timeSeconds, true, pose, root))
        return false;
    return MapCanonicalPoseToKimodoFrame(pose, m_CachedClip.SkeletonKind, KimodoBasisOptions{}, m_CachedClip.Core30Only, outFrame) > 0u;
}

} // namespace GameEngine::KimodoMotion
