#pragma once

namespace GameEngine
{

// The same fields travel through the model warm-up cache, the cluster payload and the
// cluster texture dependency walk. Preserve absent lobes separately from zero weights.
template<class Material, class Visit>
void VisitImportedMaterialExtensions(Material& material, Visit&& visit)
{
    visit("sheen", material.Sheen, [](auto& value, auto&& field) {
        field("colorFactor", value.ColorFactor);
        field("roughnessFactor", value.RoughnessFactor);
        field("colorTexture", value.ColorTexture);
        field("roughnessTexture", value.RoughnessTexture);
    });
    visit("clearcoat", material.Clearcoat, [](auto& value, auto&& field) {
        field("factor", value.Factor);
        field("roughnessFactor", value.RoughnessFactor);
        field("normalScale", value.NormalScale);
        field("texture", value.Texture);
        field("roughnessTexture", value.RoughnessTexture);
        field("normalTexture", value.NormalTexture);
    });
    visit("anisotropy", material.Anisotropy, [](auto& value, auto&& field) {
        field("strength", value.Strength);
        field("rotation", value.Rotation);
        field("texture", value.Texture);
    });
    visit("iridescence", material.Iridescence, [](auto& value, auto&& field) {
        field("factor", value.Factor);
        field("ior", value.Ior);
        field("thicknessMinimum", value.ThicknessMinimum);
        field("thicknessMaximum", value.ThicknessMaximum);
        field("texture", value.Texture);
        field("thicknessTexture", value.ThicknessTexture);
    });
    visit("transmission", material.Transmission, [](auto& value, auto&& field) {
        field("factor", value.Factor);
        field("texture", value.Texture);
    });
    visit("volume", material.Volume, [](auto& value, auto&& field) {
        field("thicknessFactor", value.ThicknessFactor);
        field("attenuationColor", value.AttenuationColor);
        field("attenuationDistance", value.AttenuationDistance);
        field("thicknessTexture", value.ThicknessTexture);
    });
}

} // namespace GameEngine
