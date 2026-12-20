#pragma once

#include "CharacterDocument.h"
#include "../Native/ClothBody.h"
#include <cstring>
#include <limits>

namespace GameEngine::Humanoid
{
// Some game garments have end caps intended for use with a cut-away body.
// Only consider a watertight shell. Open connected transverse patches
// embedded in skin, leaving the original vertex and animation streams alone.
inline Vector<uint32> OpenGarmentCaps(const Mesh& mesh, const ClothBody& body)
{
    using Point = glm::vec3;
    struct Face
    {
        Point Normal;
        float Depth;
        float Alignment;
        bool Open = false, Visited = false;
    };
    std::vector<Face> faces;
    FastHashMap<uint64,uint32> edges;
    std::vector<std::pair<uint32,uint32>> neighbors;
    for (size_t i = 2; i < mesh.Indices.size(); i+=3)
    {
        const auto vertex = [&](size_t j) {
            return glm::make_vec3(mesh.Vertices[mesh.Indices[i-2+j]].Position);
        };
        const auto a = vertex(0), b = vertex(1), c = vertex(2);
        auto n = glm::cross(b-a,c-a);
        if (glm::length(n) > 1.e-10f)
            n = glm::normalize(n);
        const auto center = (a+b+c)/3.f;
        const auto [depth,alignment] = body.Measure(center,n);
        const auto index = static_cast<uint32>(faces.size());
        faces.push_back({n,depth,alignment});
        for (size_t j = 0; j < 3; ++j)
        {
            const auto v = mesh.Indices[i-2+j], w = mesh.Indices[i-2+(j+1)%3];
            const uint64 key = uint64(std::min(v,w))<<32 | std::max(v,w);
            auto [entry,added] = edges.try_emplace(key,index);
            if (!added)
            {
                neighbors.emplace_back(entry->second,index);
                edges.erase(key);
            }
        }
    }
    if (!edges.empty())
        return {};
    std::vector<std::vector<uint32>> adjacent(faces.size());
    for (auto [a,b] : neighbors)
        if (glm::dot(faces[a].Normal,faces[b].Normal) > .80f)
        {
            adjacent[a].push_back(b);
            adjacent[b].push_back(a);
        }
    std::vector<uint32> stack, patch;
    for (uint32 seed = 0; seed < faces.size(); ++seed)
    {
        if (faces[seed].Visited || faces[seed].Depth >= -.004f || std::abs(faces[seed].Alignment) >= .45f)
            continue;
        stack.push_back(seed);
        patch.clear();
        while (!stack.empty())
        {
            const auto i = stack.back();
            stack.pop_back();
            if (faces[i].Visited)
                continue;
            faces[i].Visited = true;
            patch.push_back(i);
            for (auto j : adjacent[i])
                if (faces[j].Alignment < .55f && faces[j].Depth < .006f)
                    stack.push_back(j);
        }
        // A few individual grazing faces are creases, not a closed end.
        if (patch.size() >= 12)
            for (auto i : patch)
                faces[i].Open = true;
    }
    // A bevel can turn more sharply than the flat center of a cap.
    // Grow only across embedded, transverse faces sharing the opening.
    for (int pass = 0; pass < 6; ++pass)
    {
        stack.clear();
        for (auto [a,b] : neighbors)
        {
            if (faces[a].Open == faces[b].Open)
                continue;
            const auto next = faces[a].Open ? b : a;
            if (faces[next].Depth < .0005f && faces[next].Alignment < .6f)
                stack.push_back(next);
        }
        for (auto i : stack)
            faces[i].Open = true;
    }
    Vector<uint32> result;
    for (size_t i = 0; i < faces.size(); ++i)
        if (!faces[i].Open)
            result.push_back(static_cast<uint32>(i));
    if (result.size() == faces.size() || result.size() < faces.size()*.8f)
        return {};
    return result;
}

// Exporters often name a mesh after the object number and put the
// clothing description on the material or the node instead.
inline std::string GarmentLabel(std::string_view label)
{
    std::string fallback;
    while (!label.empty())
    {
        const auto role = ImportedGarment(label);
        // A combined lower garment with a belt still has two moving legs.
        if (role == "22")
            fallback = role;
        else if (!role.empty())
            return role;
        const auto end = label.find_last_of("_ -.");
        if (end == std::string_view::npos)
            break;
        label = label.substr(0,end);
    }
    return fallback;
}

// For anonymous pieces require distributed contact with the torso or
// limbs. A nearby rigid prop, loose strand or facial accessory is not enough.
inline std::string GarmentShell(const Mesh& mesh, const ClothBody& body, float low, float high)
{
    const float height = high-low;
    if (height <= 0 || mesh.Indices.size() < 12)
        return {};
    float bottom = high, top = low;
    size_t near = 0, distinct = 0;
    for (const auto& v : mesh.Vertices)
    {
        const auto p = glm::make_vec3(v.Position);
        const auto [depth,alignment] = body.Measure(p,glm::make_vec3(v.Normal));
        if (depth < -.025f || depth > .065f || alignment < .4f)
            continue;
        ++near;
        if (std::abs(depth) > .001f)
            ++distinct;
        bottom = std::min(bottom,p.y);
        top = std::max(top,p.y);
    }
    if (near*3 < mesh.Vertices.size() || distinct*2 < near || bottom > low+.77f*height)
        return {};
    if (bottom < low+.055f*height && top < low+.18f*height && top-bottom >= .025f*height)
        return "20";
    if (top-bottom < .12f*height)
        return {};
    if (top < low+.63f*height)
        return "03";
    return bottom < low+.42f*height ? "14" : "11";
}

inline float MotionSetting(const CharacterDocument& doc, const char* property, float fallback)
{
    const auto& model = doc.Model;
    if (model.contains("asset") && model["asset"].contains("extras"))
    {
        const auto& extras = model["asset"]["extras"];
        if (extras.contains(property) && extras[property].is_number())
            return std::clamp(extras[property].get<float>(),0.f,1.f);
    }
    return fallback;
}

inline void PrepareOutfit(CharacterDocument& doc)
{
    auto& model = doc.Model;
    if (doc.Binary.size() < 8 || doc.Binary.substr(4,4) != std::string("BIN\0",4) ||
        !model.contains("skins") || model.at("skins").size() != 1 || !model.contains("bufferViews") ||
        !model.contains("buffers") || model.at("buffers").size() != 1)
        return;
    if (!model.contains("meshes") || !model["meshes"].is_array() ||
        !model.contains("accessors") || !model.at("accessors").is_array() ||
        !model.at("bufferViews").is_array() || model["buffers"][0].contains("uri"))
        return;
    auto& meshes = model["meshes"];
    for (const auto& mesh : meshes)
        if (!mesh.contains("primitives") || mesh.at("primitives").size() != 1)
            return;
    ModelAsset asset(GUID::Generate(),"Outfit.glb");
    const auto bytes = doc.Encode();
    if (!asset.LoadFromData({reinterpret_cast<const uint8*>(bytes.data()),bytes.size()}) ||
        asset.GetMeshCount() != meshes.size())
        return;
    ClothBody body;
    float low = std::numeric_limits<float>::max(), high = std::numeric_limits<float>::lowest();
    for (const auto& mesh : asset.GetMeshes())
        if (IsBodySurface(mesh))
        {
            body.Add(mesh,{});
            for (const auto& v : mesh.Vertices)
            {
                low = std::min(low,v.Position[1]);
                high = std::max(high,v.Position[1]);
            }
        }
    if (body.Empty())
        return;

    const auto addTargets = [&](auto& prim, size_t count, int channels) {
        const size_t size = count*12;
        const auto view = model["bufferViews"].size(), zero = model["accessors"].size();
        model["bufferViews"].push_back({{"buffer",0},{"byteOffset",doc.Binary.size()-8},{"byteLength",size}});
        model["accessors"].push_back({{"bufferView",view},{"componentType",5126},{"count",count},
            {"type","VEC3"},{"min",{0,0,0}},{"max",{0,0,0}}});
        doc.Binary.append(size,'\0');
        for (int channel = 0; channel < channels; ++channel)
            prim["targets"].push_back({{"POSITION",zero}});
    };
    bool clothed = false;
    for (size_t i = 0; i < meshes.size(); ++i)
    {
        auto& m = meshes.at(i);
        const auto& mesh = asset.GetMesh(i);
        if (!mesh.IsSkinned() || IsBodySurface(mesh))
            continue;
        auto& prim = m["primitives"][0];
        if (prim.contains("extensions") || prim.value("mode",4) != 4 ||
            !prim.contains("indices") || !prim.at("attributes").contains("POSITION"))
            continue;
        const auto count = model["accessors"].at(prim["attributes"]["POSITION"].get<size_t>()).at("count").get<size_t>();
        if (count != mesh.Vertices.size())
            continue;
        if (m.contains("extras") && !m["extras"].is_object())
            continue;
        if (!prim.contains("targets"))
        {
            auto role = GarmentLabel(mesh.Name);
            if (role.empty() && model.contains("nodes"))
                for (const auto& node : model["nodes"])
                    if (node.contains("mesh") && node["mesh"] == i && node.contains("name") && node["name"].is_string())
                    {
                        role = GarmentLabel(node["name"].get_ref<const std::string&>());
                        if (!role.empty())
                            break;
                    }
            if (role.empty() && prim.contains("material") && prim["material"].is_number_integer() &&
                model.contains("materials") && model["materials"].is_array())
            {
                const auto index = prim["material"].get<size_t>();
                const auto& materials = model["materials"];
                if (index < materials.size() && materials[index].contains("name") && materials[index]["name"].is_string())
                    role = GarmentLabel(materials[index]["name"].get_ref<const std::string&>());
            }
            if (role.empty())
                role = GarmentShell(mesh,body,low,high);
            if (role.empty() || m.contains("weights") ||
                (m.contains("extras") && m.at("extras").contains("targetNames")))
                continue;
            addTargets(prim,count,4);
            m["extras"]["targetNames"] = {"Cloth stiffness","Cloth retention","Cloth wind","Humanoid.Cloth."+role};
            m["weights"] = {.93f,.36f,0.f,1.f};
        }
        else if (mesh.MorphTargets.empty() || !mesh.MorphTargets.back().Name.starts_with("Humanoid.Cloth."))
            continue;
        clothed = true;
        const auto retained = OpenGarmentCaps(mesh,body);
        if (!retained.empty())
        {
            // Copy complete triangles in file order. Imported mesh indices
            // may have reversed winding to match the runtime coordinate frame.
            const auto& input = model["accessors"].at(prim.at("indices").get<size_t>());
            if (input.contains("bufferView") && !input.contains("sparse"))
            {
                const auto& src = model["bufferViews"].at(input.at("bufferView").get<size_t>());
                const int type = input.value("componentType",0);
                const size_t width = type == 5125 ? 4 : type == 5123 ? 2 : type == 5121 ? 1 : 0;
                const auto offset = src.value("byteOffset",size_t{})+input.value("byteOffset",size_t{});
                const auto countIn = input.value("count",size_t{});
                if (width && countIn == mesh.Indices.size() && !src.contains("byteStride") &&
                    offset <= doc.Binary.size()-8 && countIn <= (doc.Binary.size()-8-offset)/width)
                {
                    std::string data;
                    for (auto face : retained)
                        data.append(doc.Binary,8+offset+3*face*width,3*width);
                    const auto view = model["bufferViews"].size();
                    model["bufferViews"].push_back({{"buffer",0},{"byteOffset",doc.Binary.size()-8},{"byteLength",data.size()}});
                    prim["indices"] = model["accessors"].size();
                    model["accessors"].push_back({{"bufferView",view},{"componentType",type},{"count",retained.size()*3},{"type","SCALAR"}});
                    doc.Binary += data;
                    while (doc.Binary.size()%4)
                        doc.Binary.push_back(0);
                }
            }
        }
        // A nonzero channel with zero authored deltas gives the morph
    // uploader a private vertex buffer for each dressed instance.
    const float chest = MotionSetting(doc,"luciaChest",0);
    const float glutes = MotionSetting(doc,"luciaGlutes",0);
    const float damping = MotionSetting(doc,"luciaDamping",.5f);
    const bool secondary = chest > 0 || glutes > 0;
    if (clothed || secondary)
        for (size_t i = 0; i < meshes.size(); ++i)
        {
            auto& m = meshes[i];
            const auto& mesh = asset.GetMesh(i);
            auto& prim = m["primitives"][0];
            if (IsBodySurface(mesh) && !mesh.MorphTargets.empty() &&
                mesh.MorphTargets.front().Name == "Humanoid.Contact" && prim.contains("targets"))
            {
                if (mesh.MorphTargets.size() == 1 && secondary)
                {
                    const auto zero = prim["targets"][0];
                    for (int j = 0; j < 3; ++j)
                        prim["targets"].push_back(zero);
                    m["extras"]["targetNames"] = {"Humanoid.Contact","Humanoid.Chest","Humanoid.Glutes","Humanoid.Damping"};
                }
                if (prim["targets"].size() == 4 && m["extras"]["targetNames"][1] == "Humanoid.Chest")
                    m["weights"] = {1.f,chest,glutes,damping};
                continue;
            }
            if (!IsBodySurface(mesh) || SurfaceToken(mesh.Name).starts_with("face") ||
                prim.contains("targets") || prim.contains("extensions") || m.contains("weights") ||
                (m.contains("extras") && (!m["extras"].is_object() || m["extras"].contains("targetNames"))))
                continue;
            const size_t position = prim.at("attributes").at("POSITION").get<size_t>();
            const auto count = model["accessors"].at(position).at("count").get<size_t>();
            if (count != mesh.Vertices.size())
                continue;
            if (secondary)
            {
                addTargets(prim,count,4);
                m["extras"]["targetNames"] = {"Humanoid.Contact","Humanoid.Chest","Humanoid.Glutes","Humanoid.Damping"};
                m["weights"] = {1.f,chest,glutes,damping};
                continue;
            }
            addTargets(prim,count,1);
            m["extras"]["targetNames"] = {"Humanoid.Contact"};
            m["weights"] = {1.f};
        }
    const auto length = static_cast<uint32>(doc.Binary.size()-8);
        std::memcpy(doc.Binary.data(),&length,4);
        model["buffers"][0]["byteLength"] = length;
    }
}
}
