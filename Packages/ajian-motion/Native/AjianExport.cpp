#include "AjianExport.h"

#include "Animation/Humanoid/HumanoidNameMatcher.h"
#include "Mathematics/Angle.h"
#include "Mathematics/Quaternion.h"
#include "Types/StringUtils.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <vector>

namespace GameEngine::AjianMotion
{
namespace
{

using Animation::HumanBone;
using Mathematics::Quaternion;
using Mathematics::Vector3;
using Json = nlohmann::json;

constexpr std::size_t kJointCount51 = 51u;
constexpr std::size_t kUpstreamPoseRowFloats = 3u + kJointCount51 * 4u; // 207 floats

// 21 body bones + 30 finger bones = 51 canonical export joints.
const std::array<AjianJointDescriptor, kJointCount51>& JointTable51()
{
    static const std::array<AjianJointDescriptor, kJointCount51> table = {{
        // 0..20: Core body (21)
        {HumanBone::Hips, -1, {0.0f, 0.96f, 0.0f}},
        {HumanBone::Spine, 0, {0.0f, 0.10f, 0.0f}},
        {HumanBone::Chest, 1, {0.0f, 0.18f, 0.0f}},
        {HumanBone::UpperChest, 2, {0.0f, 0.12f, 0.0f}},
        {HumanBone::Neck, 3, {0.0f, 0.15f, 0.0f}},
        {HumanBone::Head, 4, {0.0f, 0.10f, 0.0f}},

        {HumanBone::LeftShoulder, 3, {0.05f, 0.10f, 0.0f}},
        {HumanBone::LeftUpperArm, 6, {0.13f, 0.0f, 0.0f}},
        {HumanBone::LeftLowerArm, 7, {0.28f, 0.0f, 0.0f}},
        {HumanBone::LeftHand, 8, {0.27f, 0.0f, 0.0f}},

        {HumanBone::RightShoulder, 3, {-0.05f, 0.10f, 0.0f}},
        {HumanBone::RightUpperArm, 10, {-0.13f, 0.0f, 0.0f}},
        {HumanBone::RightLowerArm, 11, {-0.28f, 0.0f, 0.0f}},
        {HumanBone::RightHand, 12, {-0.27f, 0.0f, 0.0f}},

        {HumanBone::LeftUpperLeg, 0, {0.10f, 0.0f, 0.0f}},
        {HumanBone::LeftLowerLeg, 14, {0.0f, -0.45f, 0.0f}},
        {HumanBone::LeftFoot, 15, {0.0f, -0.45f, 0.0f}},
        {HumanBone::LeftToes, 16, {0.0f, -0.05f, 0.10f}},

        {HumanBone::RightUpperLeg, 0, {-0.10f, 0.0f, 0.0f}},
        {HumanBone::RightLowerLeg, 18, {0.0f, -0.45f, 0.0f}},
        {HumanBone::RightFoot, 19, {0.0f, -0.45f, 0.0f}},

        // 21..35: Left fingers (15)
        {HumanBone::LeftThumbProximal, 9, {0.03f, -0.01f, 0.04f}},
        {HumanBone::LeftThumbIntermediate, 21, {0.025f, 0.0f, 0.01f}},
        {HumanBone::LeftThumbDistal, 22, {0.02f, 0.0f, 0.0f}},
        {HumanBone::LeftIndexProximal, 9, {0.08f, 0.0f, 0.025f}},
        {HumanBone::LeftIndexIntermediate, 24, {0.03f, 0.0f, 0.0f}},
        {HumanBone::LeftIndexDistal, 25, {0.02f, 0.0f, 0.0f}},
        {HumanBone::LeftMiddleProximal, 9, {0.085f, 0.0f, 0.005f}},
        {HumanBone::LeftMiddleIntermediate, 27, {0.035f, 0.0f, 0.0f}},
        {HumanBone::LeftMiddleDistal, 28, {0.022f, 0.0f, 0.0f}},
        {HumanBone::LeftRingProximal, 9, {0.08f, 0.0f, -0.015f}},
        {HumanBone::LeftRingIntermediate, 30, {0.03f, 0.0f, 0.0f}},
        {HumanBone::LeftRingDistal, 31, {0.02f, 0.0f, 0.0f}},
        {HumanBone::LeftLittleProximal, 9, {0.072f, 0.0f, -0.032f}},
        {HumanBone::LeftLittleIntermediate, 33, {0.024f, 0.0f, 0.0f}},
        {HumanBone::LeftLittleDistal, 34, {0.018f, 0.0f, 0.0f}},

        // 36..50: Right fingers (15)
        {HumanBone::RightThumbProximal, 13, {-0.03f, -0.01f, 0.04f}},
        {HumanBone::RightThumbIntermediate, 36, {-0.025f, 0.0f, 0.01f}},
        {HumanBone::RightThumbDistal, 37, {-0.02f, 0.0f, 0.0f}},
        {HumanBone::RightIndexProximal, 13, {-0.08f, 0.0f, 0.025f}},
        {HumanBone::RightIndexIntermediate, 39, {-0.03f, 0.0f, 0.0f}},
        {HumanBone::RightIndexDistal, 40, {-0.02f, 0.0f, 0.0f}},
        {HumanBone::RightMiddleProximal, 13, {-0.085f, 0.0f, 0.005f}},
        {HumanBone::RightMiddleIntermediate, 42, {-0.035f, 0.0f, 0.0f}},
        {HumanBone::RightMiddleDistal, 43, {-0.022f, 0.0f, 0.0f}},
        {HumanBone::RightRingProximal, 13, {-0.08f, 0.0f, -0.015f}},
        {HumanBone::RightRingIntermediate, 45, {-0.03f, 0.0f, 0.0f}},
        {HumanBone::RightRingDistal, 46, {-0.02f, 0.0f, 0.0f}},
        {HumanBone::RightLittleProximal, 13, {-0.072f, 0.0f, -0.032f}},
        {HumanBone::RightLittleIntermediate, 48, {-0.024f, 0.0f, 0.0f}},
        {HumanBone::RightLittleDistal, 49, {-0.018f, 0.0f, 0.0f}},
    }};
    return table;
}

std::vector<std::size_t> ChildrenOf(const std::array<AjianJointDescriptor, kJointCount51>& table,
                                    std::int32_t parentIdx)
{
    std::vector<std::size_t> children;
    for (std::size_t i = 0; i < table.size(); ++i)
    {
        if (table[i].ParentJointIndex == parentIdx)
            children.push_back(i);
    }
    return children;
}

// Decompose a unit quaternion into intrinsic Z-X-Y Euler degrees (matching BVH Zrotation Xrotation Yrotation).
Vector3 QuaternionToZxyDegrees(const Quaternion& qRaw)
{
    const Quaternion q = qRaw.Normalized();
    const glm::mat3 m = glm::mat3_cast(q.GetGLM());
    const float sx = std::clamp(m[1][2], -1.0f, 1.0f);
    const float x = std::asin(sx);
    float z = 0.0f;
    float y = 0.0f;
    if (std::abs(sx) < 0.9999f)
    {
        z = std::atan2(-m[1][0], m[1][1]);
        y = std::atan2(-m[0][2], m[2][2]);
    }
    else
    {
        z = std::atan2(m[0][1], m[0][0]);
        y = 0.0f;
    }
    return Vector3(Mathematics::ToDegrees(z), Mathematics::ToDegrees(x), Mathematics::ToDegrees(y));
}

Quaternion ZxyDegreesToQuaternion(float zDeg, float xDeg, float yDeg)
{
    const Quaternion qz = Quaternion::FromAxisAngle(Vector3(0.0f, 0.0f, 1.0f), Mathematics::ToRadians(zDeg));
    const Quaternion qx = Quaternion::FromAxisAngle(Vector3(1.0f, 0.0f, 0.0f), Mathematics::ToRadians(xDeg));
    const Quaternion qy = Quaternion::FromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), Mathematics::ToRadians(yDeg));
    return (qz * qx * qy).Normalized();
}

void WriteBvhJoint(std::ostringstream& out,
                   const std::array<AjianJointDescriptor, kJointCount51>& table,
                   std::size_t idx,
                   int depth,
                   std::vector<std::size_t>& emitOrder)
{
    const std::string indent(static_cast<std::size_t>(depth) * 2u, ' ');
    const AjianJointDescriptor& j = table[idx];
    const bool isRoot = (j.ParentJointIndex < 0);
    emitOrder.push_back(idx);

    out << indent << (isRoot ? "ROOT " : "JOINT ") << Animation::HumanBoneToString(j.Bone) << "\n";
    out << indent << "{\n";
    out << indent << "  OFFSET " << j.RestOffsetMeters.x << " " << j.RestOffsetMeters.y << " " << j.RestOffsetMeters.z << "\n";
    if (isRoot)
        out << indent << "  CHANNELS 6 Xposition Yposition Zposition Zrotation Xrotation Yrotation\n";
    else
        out << indent << "  CHANNELS 3 Zrotation Xrotation Yrotation\n";

    const std::vector<std::size_t> kids = ChildrenOf(table, static_cast<std::int32_t>(idx));
    if (kids.empty())
    {
        out << indent << "  End Site\n";
        out << indent << "  {\n";
        out << indent << "    OFFSET 0.0 0.0 0.0\n";
        out << indent << "  }\n";
    }
    else
    {
        for (std::size_t child : kids)
            WriteBvhJoint(out, table, child, depth + 1, emitOrder);
    }
    out << indent << "}\n";
}

struct ParsedBvhJoint
{
    HumanBone Bone = HumanBone::None;
    Vector3 Offset{0.0f, 0.0f, 0.0f};
    std::vector<std::string> Channels;
};

HumanBone ResolveBvhBone(std::string_view name, Animation::HumanoidNameMatcher& matcher)
{
    HumanBone bone = Animation::HumanBoneFromString(name);
    if (bone != HumanBone::None)
        return bone;
    // Exact case-insensitive match before fuzzy matching so camelCase "leftLowerArm" / "rightLowerArm"
    // do not get claimed by LeftUpperArm / RightUpperArm's generic "arm" alias.
    for (std::size_t i = 1u; i < static_cast<std::size_t>(HumanBone::Count); ++i)
    {
        const auto candidate = static_cast<HumanBone>(i);
        if (EqualsIgnoreCase(name, Animation::HumanBoneToString(candidate)))
            return candidate;
    }
    return matcher.Match(name);
}

std::string SplitCamelCaseTitle(std::string_view raw)
{
    std::string out;
    out.reserve(raw.size() + 6u);
    for (std::size_t i = 0; i < raw.size(); ++i)
    {
        const unsigned char c = static_cast<unsigned char>(raw[i]);
        if (c == '_' || c == '-')
        {
            if (!out.empty() && out.back() != ' ')
                out.push_back(' ');
            continue;
        }
        if (i > 0u && !out.empty() && out.back() != ' ')
        {
            const unsigned char prev = static_cast<unsigned char>(raw[i - 1u]);
            const bool isUpper = (c >= 'A' && c <= 'Z');
            const bool prevLower = (prev >= 'a' && prev <= 'z');
            const bool isDigit = (c >= '0' && c <= '9');
            const bool prevAlpha = (prev >= 'a' && prev <= 'z') || (prev >= 'A' && prev <= 'Z');
            if ((isUpper && prevLower) || (isDigit && prevAlpha))
                out.push_back(' ');
        }
        out.push_back(static_cast<char>(c));
    }
    return out;
}

std::vector<std::string> ParseCsvRow(std::string_view line)
{
    std::vector<std::string> cols;
    std::string cur;
    bool inQuotes = false;
    for (std::size_t i = 0; i < line.size(); ++i)
    {
        const char ch = line[i];
        if (inQuotes)
        {
            if (ch == '"')
            {
                if (i + 1u < line.size() && line[i + 1u] == '"')
                {
                    cur.push_back('"');
                    ++i;
                }
                else
                {
                    inQuotes = false;
                }
            }
            else
            {
                cur.push_back(ch);
            }
        }
        else if (ch == '"')
        {
            inQuotes = true;
        }
        else if (ch == ',')
        {
            cols.push_back(std::move(cur));
            cur.clear();
        }
        else
        {
            cur.push_back(ch);
        }
    }
    cols.push_back(std::move(cur));
    return cols;
}

bool ImportUpstreamPosesJson(const Json& doc, AjianMotionClip& outClip, std::string* outError)
{
    const auto& poses = doc["poses"];
    if (!poses.is_array() || poses.empty())
    {
        if (outError) *outError = "Upstream JSON poses array is empty.";
        return false;
    }

    const auto& table = JointTable51();
    const float duration = doc.value("duration", 0.0f);
    const std::size_t count = poses.size();
    const float safeDuration = (std::isfinite(duration) && duration > 0.0f)
                                   ? duration
                                   : static_cast<float>(std::max<std::size_t>(1u, count - 1u)) / 60.0f;
    const float dt = (count > 1u) ? (safeDuration / static_cast<float>(count - 1u)) : 0.0f;

    outClip.Name = doc.value("preset", doc.value("name", "ImportedUpstreamJson"));
    outClip.Looping = true;
    outClip.Frames.reserve(count);

    for (std::size_t f = 0; f < count; ++f)
    {
        const Json& row = poses[f];
        if (!row.is_array() || row.size() < kUpstreamPoseRowFloats)
        {
            if (outError) *outError = "Upstream pose row must contain at least 207 numeric values.";
            return false;
        }
        AjianMotionFrame frame;
        frame.TimeSeconds = static_cast<float>(f) * dt;
        frame.Pose.Reset();
        if (row[0].is_number() && row[1].is_number() && row[2].is_number())
            frame.Pose.SetRootTranslation(Vector3(row[0].get<float>(), row[1].get<float>(), row[2].get<float>()));

        for (std::size_t j = 0; j < kJointCount51; ++j)
        {
            const std::size_t base = 3u + j * 4u;
            if (!row[base + 0u].is_number() || !row[base + 1u].is_number() ||
                !row[base + 2u].is_number() || !row[base + 3u].is_number())
                continue;
            frame.Pose.SetRotation(
                table[j].Bone,
                Quaternion(row[base + 3u].get<float>(), row[base + 0u].get<float>(),
                           row[base + 1u].get<float>(), row[base + 2u].get<float>()));
        }
        frame.Pose.Sanitize();
        outClip.Frames.push_back(std::move(frame));
    }
    return true;
}

} // namespace

std::span<const AjianJointDescriptor> GetAjianJointTable51()
{
    return JointTable51();
}

std::string ExportClipToBvh(const AjianMotionClip& clip, float fps)
{
    const float safeFps = (std::isfinite(fps) && fps >= 1.0f) ? std::clamp(fps, 1.0f, 240.0f) : 30.0f;
    const auto& table = JointTable51();

    std::ostringstream out;
    out << std::fixed << std::setprecision(5);
    out << "HIERARCHY\n";
    std::vector<std::size_t> emitOrder;
    emitOrder.reserve(table.size());
    WriteBvhJoint(out, table, 0u, 0, emitOrder);

    std::vector<AjianMotionFrame> frames = clip.Frames;
    if (frames.empty())
    {
        AjianMotionFrame rest;
        rest.Pose.Reset();
        rest.Pose.SetRootTranslation(table[0].RestOffsetMeters);
        frames.push_back(std::move(rest));
    }

    float frameTime = 1.0f / safeFps;
    if (frames.size() >= 2u)
    {
        const float span = frames.back().TimeSeconds - frames.front().TimeSeconds;
        if (std::isfinite(span) && span > 1e-4f)
            frameTime = span / static_cast<float>(frames.size() - 1u);
    }

    out << "MOTION\n";
    out << "Frames: " << frames.size() << "\n";
    out << "Frame Time: " << std::setprecision(6) << frameTime << "\n";
    out << std::setprecision(5);

    for (const AjianMotionFrame& frame : frames)
    {
        for (std::size_t idx : emitOrder)
        {
            const AjianJointDescriptor& j = table[idx];
            const Vector3 euler = QuaternionToZxyDegrees(frame.Pose.GetRotation(j.Bone));
            if (j.ParentJointIndex < 0)
            {
                const Vector3 root = frame.Pose.HasRootTranslation ? frame.Pose.RootTranslation : j.RestOffsetMeters;
                out << root.x << " " << root.y << " " << root.z << " ";
            }
            out << euler.x << " " << euler.y << " " << euler.z << " ";
        }
        out << "\n";
    }
    return out.str();
}

bool ImportClipFromBvh(std::string_view bvhText,
                       AjianMotionClip& outClip,
                       std::string* outError)
{
    outClip = {};
    if (bvhText.empty())
    {
        if (outError) *outError = "BVH input is empty.";
        return false;
    }

    std::istringstream in{std::string(bvhText)};
    std::string token;
    if (!(in >> token) || token != "HIERARCHY")
    {
        if (outError) *outError = "Missing BVH HIERARCHY header.";
        return false;
    }

    std::vector<ParsedBvhJoint> joints;
    Animation::HumanoidNameMatcher matcher;
    float maxOffsetMag = 0.0f;
    bool mirrorX = false;
    float leftRestDropRad = 0.0f;
    float rightRestDropRad = 0.0f;
    int braceDepth = 0;
    bool inEndSite = false;
    int endSiteDepth = -1;

    while (in >> token)
    {
        if (token == "MOTION")
            break;
        if (token == "ROOT" || token == "JOINT")
        {
            std::string jointName;
            if (!(in >> jointName))
            {
                if (outError) *outError = "Unexpected end of BVH joint declaration.";
                return false;
            }
            ParsedBvhJoint pj;
            pj.Bone = ResolveBvhBone(jointName, matcher);
            joints.push_back(std::move(pj));
        }
        else if (token == "OFFSET" && !inEndSite && !joints.empty())
        {
            float ox = 0.0f, oy = 0.0f, oz = 0.0f;
            if (!(in >> ox >> oy >> oz))
            {
                if (outError) *outError = "Invalid BVH OFFSET vector.";
                return false;
            }
            joints.back().Offset = Vector3(ox, oy, oz);
            maxOffsetMag = std::max(maxOffsetMag, std::max({std::abs(ox), std::abs(oy), std::abs(oz)}));
            if (joints.back().Bone == HumanBone::LeftUpperArm && ox < -1e-4f)
                mirrorX = true;
        }
        else if (token == "End")
        {
            std::string site;
            if (!(in >> site))
                break;
            inEndSite = true;
            endSiteDepth = braceDepth;
        }
        else if (token == "{")
        {
            ++braceDepth;
        }
        else if (token == "}")
        {
            --braceDepth;
            if (inEndSite && braceDepth == endSiteDepth)
            {
                inEndSite = false;
                endSiteDepth = -1;
            }
        }
        else if (token == "CHANNELS" && !inEndSite && !joints.empty())
        {
            int count = 0;
            if (!(in >> count) || count < 0 || count > 9)
            {
                if (outError) *outError = "Invalid BVH CHANNELS count.";
                return false;
            }
            joints.back().Channels.reserve(static_cast<std::size_t>(count));
            for (int c = 0; c < count; ++c)
            {
                std::string ch;
                if (!(in >> ch))
                {
                    if (outError) *outError = "Unexpected end of BVH CHANNELS list.";
                    return false;
                }
                joints.back().Channels.push_back(std::move(ch));
            }
        }
    }

    if (token != "MOTION" || joints.empty())
    {
        if (outError) *outError = "Missing BVH MOTION section or joints.";
        return false;
    }

    std::size_t frameCount = 0u;
    float frameTime = 1.0f / 30.0f;
    std::string label;
    if (!(in >> label) || label != "Frames:" || !(in >> frameCount))
    {
        if (outError) *outError = "Invalid BVH Frames header.";
        return false;
    }
    if (!(in >> label) || label != "Frame" || !(in >> label) || label != "Time:" || !(in >> frameTime))
    {
        if (outError) *outError = "Invalid BVH Frame Time header.";
        return false;
    }
    if (!std::isfinite(frameTime) || frameTime <= 0.0f)
        frameTime = 1.0f / 30.0f;

    const float posScale = (maxOffsetMag > 5.0f) ? 0.01f : 1.0f;
    // Detect A-pose upper-arm rest slope so imported BVH poses map cleanly onto T-pose rigs.
    for (const ParsedBvhJoint& pj : joints)
    {
        const float horiz = std::abs(pj.Offset.x);
        if (pj.Bone == HumanBone::LeftLowerArm && horiz > 1e-4f && pj.Offset.y < -1e-4f)
            leftRestDropRad = std::atan2(-pj.Offset.y, horiz);
        else if (pj.Bone == HumanBone::RightLowerArm && horiz > 1e-4f && pj.Offset.y < -1e-4f)
            rightRestDropRad = std::atan2(-pj.Offset.y, horiz);
    }

    outClip.Name = "ImportedBvh";
    outClip.Looping = true;
    outClip.Frames.reserve(frameCount);

    for (std::size_t f = 0; f < frameCount; ++f)
    {
        AjianMotionFrame frame;
        frame.TimeSeconds = static_cast<float>(f) * frameTime;
        frame.Pose.Reset();

        for (const ParsedBvhJoint& pj : joints)
        {
            Vector3 pos{0.0f, 0.0f, 0.0f};
            bool hasPos = false;
            float rx = 0.0f;
            float ry = 0.0f;
            float rz = 0.0f;
            bool hasRot = false;
            for (const std::string& ch : pj.Channels)
            {
                float value = 0.0f;
                if (!(in >> value) || !std::isfinite(value))
                {
                    if (outError) *outError = "Malformed numeric value in BVH motion frame.";
                    return false;
                }
                if (ch == "Xposition") { pos.x = value; hasPos = true; }
                else if (ch == "Yposition") { pos.y = value; hasPos = true; }
                else if (ch == "Zposition") { pos.z = value; hasPos = true; }
                else if (ch == "Zrotation") { rz = value; hasRot = true; }
                else if (ch == "Xrotation") { rx = value; hasRot = true; }
                else if (ch == "Yrotation") { ry = value; hasRot = true; }
            }
            if (pj.Bone == HumanBone::Hips && hasPos)
            {
                const float sx = mirrorX ? -pos.x * posScale : pos.x * posScale;
                frame.Pose.SetRootTranslation(Vector3(sx, pos.y * posScale, pos.z * posScale));
            }
            if (pj.Bone != HumanBone::None && hasRot)
            {
                Quaternion q = ZxyDegreesToQuaternion(rz, rx, ry);
                if (mirrorX)
                {
                    const glm::quat g = q.GetGLM();
                    q = Quaternion(g.w, g.x, -g.y, -g.z).Normalized();
                }
                if (pj.Bone == HumanBone::LeftUpperArm && leftRestDropRad > 1e-4f)
                    q = (Quaternion::FromAxisAngle(Vector3(0.0f, 0.0f, 1.0f), -leftRestDropRad) * q).Normalized();
                else if (pj.Bone == HumanBone::RightUpperArm && rightRestDropRad > 1e-4f)
                    q = (Quaternion::FromAxisAngle(Vector3(0.0f, 0.0f, 1.0f), rightRestDropRad) * q).Normalized();
                frame.Pose.SetRotation(pj.Bone, q);
            }
        }

        frame.Pose.Sanitize();
        outClip.Frames.push_back(std::move(frame));
    }

    return true;
}

std::string ExportClipToJson51(const AjianMotionClip& clip, float fps)
{
    const float safeFps = (std::isfinite(fps) && fps >= 1.0f) ? std::clamp(fps, 1.0f, 240.0f) : 30.0f;
    const auto& table = JointTable51();

    Json doc;
    doc["schema"] = "lucia.ajian.motion.json51";
    doc["version"] = 1;
    doc["name"] = clip.Name.empty() ? "AjianClip" : clip.Name;
    doc["looping"] = clip.Looping;
    doc["fps"] = safeFps;
    doc["duration"] = clip.GetDurationSeconds();
    doc["jointCount"] = kJointCount51;

    Json jointsJson = Json::array();
    for (std::size_t i = 0; i < table.size(); ++i)
    {
        const AjianJointDescriptor& j = table[i];
        jointsJson.push_back({
            {"index", i},
            {"name", Animation::HumanBoneToString(j.Bone)},
            {"parent", j.ParentJointIndex},
            {"restOffset", {j.RestOffsetMeters.x, j.RestOffsetMeters.y, j.RestOffsetMeters.z}},
        });
    }
    doc["joints"] = std::move(jointsJson);

    Json framesJson = Json::array();
    for (const AjianMotionFrame& frame : clip.Frames)
    {
        Json rots = Json::array();
        for (const AjianJointDescriptor& j : table)
        {
            const glm::quat& g = frame.Pose.GetRotation(j.Bone).GetGLM();
            rots.push_back({g.x, g.y, g.z, g.w});
        }
        const Vector3 root = frame.Pose.HasRootTranslation ? frame.Pose.RootTranslation : table[0].RestOffsetMeters;
        framesJson.push_back({
            {"time", frame.TimeSeconds},
            {"rootTranslation", {root.x, root.y, root.z}},
            {"rotations", std::move(rots)},
        });
    }
    doc["frames"] = std::move(framesJson);
    return doc.dump(2) + "\n";
}

bool ImportClipFromJson51(std::string_view jsonText,
                          AjianMotionClip& outClip,
                          std::string* outError)
{
    outClip = {};
    Json doc;
    try
    {
        doc = Json::parse(jsonText.begin(), jsonText.end());
    }
    catch (const std::exception& e)
    {
        if (outError) *outError = std::string("Invalid JSON: ") + e.what();
        return false;
    }

    if (!doc.is_object())
    {
        if (outError) *outError = "Root JSON value must be an object.";
        return false;
    }

    // Support upstream MIT 207-float flat poses tracks alongside Lucia's json51 schema.
    if (doc.contains("poses") && doc["poses"].is_array() && !doc.contains("frames"))
        return ImportUpstreamPosesJson(doc, outClip, outError);

    if (!doc.contains("joints") || !doc["joints"].is_array() ||
        !doc.contains("frames") || !doc["frames"].is_array())
    {
        if (outError) *outError = "Missing joints or frames array in 51-joint JSON.";
        return false;
    }

    std::vector<HumanBone> jointBones;
    jointBones.reserve(doc["joints"].size());
    for (const Json& jObj : doc["joints"])
    {
        if (!jObj.is_object() || !jObj.contains("name") || !jObj["name"].is_string())
        {
            if (outError) *outError = "Invalid joint entry in 51-joint JSON.";
            return false;
        }
        jointBones.push_back(Animation::HumanBoneFromString(jObj["name"].get<std::string>()));
    }

    if (jointBones.size() != kJointCount51)
    {
        if (outError) *outError = "Expected exactly 51 joints in 51-joint JSON.";
        return false;
    }

    outClip.Name = doc.value("name", "ImportedJson51");
    outClip.Looping = doc.value("looping", true);
    outClip.Frames.reserve(doc["frames"].size());

    for (const Json& fObj : doc["frames"])
    {
        if (!fObj.is_object() || !fObj.contains("rotations") || !fObj["rotations"].is_array())
        {
            if (outError) *outError = "Invalid frame entry in 51-joint JSON.";
            return false;
        }

        AjianMotionFrame frame;
        frame.TimeSeconds = fObj.value("time", 0.0f);
        if (!std::isfinite(frame.TimeSeconds))
            frame.TimeSeconds = 0.0f;
        frame.Pose.Reset();

        if (fObj.contains("rootTranslation") && fObj["rootTranslation"].is_array() &&
            fObj["rootTranslation"].size() == 3u)
        {
            const auto& rt = fObj["rootTranslation"];
            if (rt[0].is_number() && rt[1].is_number() && rt[2].is_number())
                frame.Pose.SetRootTranslation(Vector3(rt[0].get<float>(), rt[1].get<float>(), rt[2].get<float>()));
        }

        const auto& rots = fObj["rotations"];
        const std::size_t count = std::min(rots.size(), jointBones.size());
        for (std::size_t i = 0; i < count; ++i)
        {
            const Json& qArr = rots[i];
            if (!qArr.is_array() || qArr.size() != 4u)
                continue;
            if (!qArr[0].is_number() || !qArr[1].is_number() || !qArr[2].is_number() || !qArr[3].is_number())
                continue;
            const HumanBone bone = jointBones[i];
            if (bone == HumanBone::None)
                continue;
            frame.Pose.SetRotation(bone, Quaternion(qArr[3].get<float>(), qArr[0].get<float>(),
                                                    qArr[1].get<float>(), qArr[2].get<float>()));
        }

        frame.Pose.Sanitize();
        outClip.Frames.push_back(std::move(frame));
    }

    outClip.SortFrames();
    return true;
}

bool LoadAjianClipFromFile(const std::filesystem::path& filePath,
                           AjianMotionClip& outClip,
                           std::string* outError)
{
    outClip = {};
    if (filePath.empty())
    {
        if (outError) *outError = "Motion file path is empty.";
        return false;
    }

    std::ifstream in(filePath, std::ios::binary);
    if (!in.is_open())
    {
        if (outError) *outError = "Could not open motion file: " + filePath.string();
        return false;
    }

    std::ostringstream buffer;
    buffer << in.rdbuf();
    const std::string payload = buffer.str();
    const std::string ext = filePath.extension().string();

    bool ok = false;
    if (EndsWithIgnoreCase(ext, ".bvh"))
        ok = ImportClipFromBvh(payload, outClip, outError);
    else if (EndsWithIgnoreCase(ext, ".json"))
        ok = ImportClipFromJson51(payload, outClip, outError);
    else
    {
        if (outError) *outError = "Unsupported motion extension (expected .json or .bvh): " + ext;
        return false;
    }

    if (ok && (outClip.Name.empty() || outClip.Name == "ImportedBvh" || outClip.Name == "ImportedJson51"))
        outClip.Name = filePath.stem().string();
    return ok;
}

bool SaveAjianClipToFile(const AjianMotionClip& clip,
                         const std::filesystem::path& filePath,
                         bool asJson,
                         float fps,
                         std::string* outError)
{
    if (filePath.empty())
    {
        if (outError) *outError = "Export file path is empty.";
        return false;
    }

    std::error_code ec;
    if (filePath.has_parent_path())
        std::filesystem::create_directories(filePath.parent_path(), ec);

    const std::string payload = asJson ? ExportClipToJson51(clip, fps) : ExportClipToBvh(clip, fps);
    std::ofstream out(filePath, std::ios::binary | std::ios::trunc);
    if (!out.is_open())
    {
        if (outError) *outError = "Could not open export file for writing: " + filePath.string();
        return false;
    }
    out.write(payload.data(), static_cast<std::streamsize>(payload.size()));
    if (!out.good())
    {
        if (outError) *outError = "Write error while saving " + filePath.string();
        return false;
    }
    return true;
}

std::vector<AjianCatalogMotion> ParseAjianCatalogCsv(std::string_view csvText)
{
    if (csvText.starts_with("\xEF\xBB\xBF"))
        csvText.remove_prefix(3);

    std::vector<AjianCatalogMotion> entries;
    std::size_t lineStart = 0;
    bool sawHeader = false;
    while (lineStart < csvText.size())
    {
        const std::size_t nl = csvText.find('\n', lineStart);
        std::string_view line = (nl == std::string_view::npos)
                                    ? csvText.substr(lineStart)
                                    : csvText.substr(lineStart, nl - lineStart);
        lineStart = (nl == std::string_view::npos) ? csvText.size() : (nl + 1u);
        if (!line.empty() && line.back() == '\r')
            line.remove_suffix(1);
        if (line.empty())
            continue;
        if (!sawHeader)
        {
            sawHeader = true;
            continue;
        }
        const std::vector<std::string> cols = ParseCsvRow(line);
        if (cols.size() < 10u || cols[0].empty())
            continue;
        AjianCatalogMotion item;
        item.Id = cols[0];
        const std::size_t slash = item.Id.find('/');
        if (slash != std::string::npos)
        {
            item.Category = item.Id.substr(0, slash);
            item.Title = SplitCamelCaseTitle(item.Id.substr(slash + 1u));
        }
        else
        {
            item.Category = "general";
            item.Title = SplitCamelCaseTitle(item.Id);
        }
        item.Description = cols[1];
        if (!cols[4].empty())
        {
            try { item.FeaturedRank = std::stoi(cols[4]); } catch (...) { item.FeaturedRank = 0; }
        }
        if (!cols[5].empty())
        {
            try { item.Frames = std::stoi(cols[5]); } catch (...) { item.Frames = 0; }
        }
        if (!cols[6].empty())
        {
            try { item.DurationSeconds = std::stof(cols[6]); } catch (...) { item.DurationSeconds = 0.0f; }
        }
        item.JsonRelPath = cols[8];
        item.BvhRelPath = cols[9];
        entries.push_back(std::move(item));
    }
    return entries;
}

std::vector<AjianCatalogMotion> LoadAjianCatalogFromFile(const std::filesystem::path& path)
{
    std::ifstream in(path, std::ios::binary);
    if (!in.is_open())
        return {};
    std::ostringstream buffer;
    buffer << in.rdbuf();
    return ParseAjianCatalogCsv(buffer.str());
}

std::string BuildAjianUpstreamRawUrl(std::string_view relPath)
{
    if (relPath.empty() || relPath.starts_with('/') || relPath.find("..") != std::string_view::npos ||
        relPath.find('\\') != std::string_view::npos)
        return {};
    return std::string("https://raw.githubusercontent.com/Ajian-Motion/ajian-motion/main/Motions/") +
           std::string(relPath);
}

} // namespace GameEngine::AjianMotion
