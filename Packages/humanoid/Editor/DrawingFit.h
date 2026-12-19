#pragma once

#include "CharacterDocument.h"
#include "Image/PixelImage.h"

#include <glm/gtc/quaternion.hpp>
#include <array>
#include <algorithm>
#include <vector>

namespace GameEngine::Humanoid
{
/// Silhouette measurements in the starter's bind space. Each view has its
/// own origin and pixels per meter, so the drawings need not share a canvas.
struct DrawingFit
{
    struct Measurement
    {
        float Total = 0;
        int Count = 0;
        void Add(float x) { Total += x; ++Count; }
        float Mean() const { return Total / std::max(1,Count); }
    };
    Measurement Face, Chest, Waist, Hips, Nose, Lean;
    std::array<Measurement,2> Arms, Legs;

    static bool Foreground(const Image::Image8& image, size_t index)
    {
        const auto* corner = image.Pixels.data();
        const auto* p = corner + 4*index;
        return p[3] > 16 && (corner[3] <= 16 || std::abs(int(p[0])-corner[0]) +
            std::abs(int(p[1])-corner[1]) + std::abs(int(p[2])-corner[2]) > 50);
    }

    void Measure(const Image::Image8& image, int view, float crown, float floor)
    {
        if (!image.Valid || image.Width < 4 || image.Height < 8 ||
            image.Pixels.size() != size_t(image.Width)*image.Height*4)
            return;
        struct Row { int Left, Right; };
        std::vector<Row> rows(image.Height,{int(image.Width),-1});
        int top = int(image.Height), bottom = -1;
        const int first = int(crown*(image.Height-1));
        const int last = int(floor*(image.Height-1));
        for (int y = first; y <= last; ++y)
            for (int x = 0; x < int(image.Width); ++x)
                if (Foreground(image,size_t(y)*image.Width+x))
                {
                    auto& row = rows[y];
                    row.Left = std::min(row.Left,x);
                    row.Right = x;
                    top = std::min(top,y);
                    bottom = y;
                }
        if (bottom < top)
            return;
        if (crown > 0)
            top = first;
        if (floor < 1)
            bottom = last;
        if (bottom-top < 7)
            return;
        const float unit = 1.75f / (bottom-top+1);
        auto at = [&](float height) { return rows[bottom-int(height/unit)]; };
        const auto belt = at(.9f);
        if (belt.Right < belt.Left)
            return;
        const float center = (belt.Left+ belt.Right)*.5f;
        const bool profile = view == 2;
        auto radius = [&](float height) {
            const auto row = at(height);
            return .5f * unit * (row.Right-row.Left+1);
        };
        auto shape = [&](Measurement& dimension, float y, float front, float depth, float dx, float dz) {
            const float size = radius(y);
            const float mix = profile ? 1.f : view == 1 ? .5f : 0.f;
            const float base = std::sqrt(glm::mix(front*front,depth*depth,mix));
            const float span = glm::mix(dx,dz,mix);
            if (size > .01f && span > .001f)
                dimension.Add(glm::clamp((size-base)/span,0.f,1.f));
        };
        shape(Face,1.56f,.161f,.158f,.025f,0);
        shape(Chest,1.14f,.24f,.15f,.046f,.04f);
        shape(Waist,.98f,.205f,.146f,.04f,.02f);
        shape(Hips,.82f,.211f,.143f,.035f,.024f);
        if (profile)
        {
            const auto head = at(1.56f);
            if (head.Right >= head.Left)
            {
                Lean.Add(glm::clamp(std::atan2(((head.Left+head.Right)*.5f-center)*unit,.58f),-.45f,.45f));
                Nose.Add(glm::clamp((2.f*radius(1.54f)-.327f)/.016f,0.f,1.f));
            }
            return;
        }
        if (view == 1)
            return;
        for (int side = 0; side < 2; ++side)
        {
            const int index = view == 3 ? 1-side : side;
            auto edge = [&](Row r) { return unit*(side ? r.Right-center : center-r.Left); };
            float reach = .26f, height = .55f;
            for (int y = top; y <= bottom; ++y)
            {
                const float h = (bottom-y)*unit;
                if (h < .6f || h > 1.74f || edge(rows[y]) <= reach)
                    continue;
                reach = edge(rows[y]);
                height = h;
            }
            Arms[index].Add(std::atan2(1.27f-height,reach-.23f));
            const float foot = edge(at(.12f));
            if (foot > 0)
                Legs[index].Add(glm::clamp(std::atan2(foot-.2f,.72f),-.2f,.85f));
        }
    }

    bool Apply(CharacterDocument& doc, bool pose) const
    {
        if (!Chest.Count && !Face.Count && !Hips.Count)
            return false;
        for (auto& mesh : doc.Model["meshes"])
        {
            const auto name = mesh.value("name","");
            const auto* value = name == "Face" ? &Face : name == "Jacket" ? &Chest :
                name == "Waist" ? &Waist : name == "Pants" ? &Hips : name == "Nose" ? &Nose : nullptr;
            if (value && value->Count)
                mesh["weights"][0] = value->Mean();
        }
        if (!pose)
            return true;
        for (auto& node : doc.Model["nodes"])
        {
            const auto name = node.value("name","");
            const int side = name.starts_with("Right") ? 0 : 1;
            const float sign = side ? -1.f : 1.f;
            glm::vec3 angle(0);
            if (name.ends_with("UpperArm") && Arms[side].Count)
                angle.z = sign * Arms[side].Mean();
            else if (name.ends_with("UpperLeg") && Legs[side].Count)
                angle.z = -sign * Legs[side].Mean();
            else if (name == "Spine" && Lean.Count)
                angle.x = Lean.Mean();
            else
                continue;
            const glm::quat q(angle);
            node["rotation"] = {q.x,q.y,q.z,q.w};
        }
        doc.Model["asset"]["extras"].erase("posePreset");
        return true;
    }
};
}
