#pragma once

#include "CharacterDocument.h"
#include "Image/PixelImage.h"

#include <glm/gtc/quaternion.hpp>
#include <array>
#include <algorithm>
#include <cmath>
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
    std::array<Measurement,2> Arms, Legs, Elbows, Knees;
    using Pins = std::array<std::array<float,2>,8>;
    static constexpr std::array Labels{"R elbow","R wrist","L elbow","L wrist","R knee","R ankle","L knee","L ankle"};

    // Flood from outside the canvas so closed line drawings work as well as
    // solid shapes. Work in a bounded grid independent of source resolution.
    struct Silhouette
    {
        static constexpr int Size = 384;
        std::vector<uint8_t> Mask = std::vector<uint8_t>(Size*Size);
        float X = 1, Y = 1;
        Silhouette(const Image::Image8& image,int first,int last)
        {
            X = float(Size-2)/image.Width;
            Y = float(Size-2)/image.Height;
            for (int y = first; y <= last; ++y)
                for (int x = 0; x < int(image.Width); ++x)
                    if (Foreground(image,size_t(y)*image.Width+x))
                        Mask[(1+int(y*Y))*Size+1+int(x*X)] = 1;
            // Fill the footprint of each pixel on small canvases.
            if (X > 1 || Y > 1)
                for (int y = 1; y < Size-1; ++y)
                    for (int x = 1; x < Size-1; ++x)
                    {
                        const int v = int((y-1)/Y), u = int((x-1)/X);
                        if (v >= first && v <= last && Foreground(image,size_t(v)*image.Width+u))
                            Mask[y*Size+x] = 1;
                    }
            std::vector<int> stack{0};
            Mask[0] = 2;
            while (!stack.empty())
            {
                const int i = stack.back();
                stack.pop_back();
                for (int j : {i-1,i+1,i-Size,i+Size})
                    if (j >= 0 && j < Size*Size && !Mask[j])
                    {
                        Mask[j] = 2;
                        stack.push_back(j);
                    }
            }
        }
        bool Inside(float x,float y) const
        {
            const int a = static_cast<int>(std::floor(x * X)) + 1;
            const int b = static_cast<int>(std::floor(y * Y)) + 1;
            return a > 0 && a < Size-1 && b > 0 && b < Size-1 && Mask[b*Size+a] != 2;
        }
    };

    static bool Foreground(const Image::Image8& image, size_t index)
    {
        const auto* corner = image.Pixels.data();
        const auto* p = corner + 4*index;
        return p[3] > 16 && (corner[3] <= 16 || std::abs(int(p[0])-corner[0]) +
            std::abs(int(p[1])-corner[1]) + std::abs(int(p[2])-corner[2]) > 50);
    }

    void Measure(const Image::Image8& image, int view, float crown, float floor, const Pins& pins = {})
    {
        if (!image.Valid || image.Width < 4 || image.Height < 8 ||
            image.Pixels.size() != size_t(image.Width)*image.Height*4)
            return;
        struct Row { int Left, Right; };
        std::vector<Row> rows(image.Height,{int(image.Width),-1});
        int top = int(image.Height), bottom = -1;
        const int first = int(crown*(image.Height-1));
        const int last = int(floor*(image.Height-1));
        const Silhouette outline(image,first,last);
        for (int y = first; y <= last; ++y)
            for (int x = 0; x < int(image.Width); ++x)
                if (outline.Inside(float(x),float(y)) && (outline.Inside(float(x-1),float(y)) || outline.Inside(float(x+1),float(y)) ||
                    outline.Inside(float(x),float(y-1)) || outline.Inside(float(x),float(y+1))))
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
        float center = (belt.Left+belt.Right)*.5f;
        const auto skull = at(1.59f);
        if (skull.Left <= skull.Right)
        {
            const int middle = (skull.Left+skull.Right)/2;
            const int y = bottom-int(.9f/unit);
            if (outline.Inside(float(middle),float(y)))
            {
                int left = middle, right = middle;
                while (outline.Inside(float(left-1),float(y))) --left;
                while (outline.Inside(float(right+1),float(y))) ++right;
                center = .5f*(left+right);
            }
        }
        const bool profile = view == 2;
        auto radius = [&](float height) {
            const auto row = at(height);
            const int y = bottom-int(height/unit);
            if (!outline.Inside(center,float(y)))
                return .5f * unit * (row.Right-row.Left+1);
            int left = int(center), right = left;
            while (outline.Inside(float(left-1),float(y))) --left;
            while (outline.Inside(float(right+1),float(y))) ++right;
            return .5f*unit*(right-left+1);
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
            const float direction = side ? 1.f : -1.f;
            auto inside = [&](glm::vec2 p) { return outline.Inside(center+direction*p.x/unit,bottom-p.y/unit); };
            auto fit = [&](bool arm, Measurement& upper, Measurement& lower) {
                const glm::vec2 root = arm ? glm::vec2(.23f,1.27f) : glm::vec2(.11f,.84f);
                const int start = (arm ? 0 : 4)+index*2;
                auto constraint = [&](int i,glm::vec2 p) {
                    const auto& pin = pins[start+i];
                    if (pin[0] == 0 && pin[1] == 0)
                        return 0.f;
                    const glm::vec2 target(direction*(pin[0]*image.Width-center)*unit,
                                           (bottom-pin[1]*image.Height)*unit);
                    return -150.f*glm::distance(p,target);
                };
                auto axis = [arm](float angle) {
                    return arm ? glm::vec2(std::cos(angle),-std::sin(angle)) :
                                 glm::vec2(std::sin(angle),-std::cos(angle));
                };
                auto coverage = [&](glm::vec2 a,glm::vec2 b,float radius) {
                    const auto span = b-a;
                    const auto normal = radius*glm::normalize(glm::vec2(-span.y,span.x));
                    float score = 0;
                    for (int i = 1; i <= 7; ++i)
                    {
                        const auto p = glm::mix(a,b,float(i)/7);
                        score += inside(p) ? 1.f : -2.f;
                        score += .35f*(inside(p+normal)+inside(p-normal));
                        score -= .25f*(inside(p+2.f*normal)+inside(p-2.f*normal));
                        if (p.x < (arm ? .17f : .03f))
                            score -= 2.f;
                    }
                    return score;
                };
                float best = -1.e9f, firstAngle = 0, secondAngle = 0;
                for (int a = arm ? -90 : -20; a <= (arm ? 105 : 70); a += 5)
                {
                    const auto firstAxis = axis(glm::radians(float(a)));
                    const auto mid = root+(arm ? .26f : .38f)*firstAxis;
                    const float base = coverage(root,mid,arm ? .052f : .064f)+constraint(0,mid);
                    for (int b = -130; b <= 130; b += 5)
                    {
                        const auto end = mid+(arm ? .23f : .34f)*axis(glm::radians(float(a+b)));
                        const float score = base+coverage(mid,end,arm ? .042f : .052f)+constraint(1,end)
                            -.009f*std::abs(b)-.003f*std::abs(a);
                        if (score > best)
                        {
                            best = score;
                            firstAngle = glm::radians(float(a));
                            secondAngle = glm::radians(float(b));
                        }
                    }
                }
                upper.Add(firstAngle);
                lower.Add(secondAngle);
            };
            fit(true,Arms[index],Elbows[index]);
            fit(false,Legs[index],Knees[index]);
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
            else if (name.ends_with("LowerArm") && Elbows[side].Count)
                angle.z = sign * Elbows[side].Mean();
            else if (name.ends_with("LowerLeg") && Knees[side].Count)
                angle.z = -sign * Knees[side].Mean();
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
