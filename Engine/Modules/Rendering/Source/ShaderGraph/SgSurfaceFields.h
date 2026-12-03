#pragma once

namespace GameEngine::ShaderGraph
{

struct SgSurfaceField
{
    const char* Port;
    const char* Label;
    const char* Member;
    const char* GlslType;
    const char* Variant;
};

inline constexpr SgSurfaceField kSurfaceFields[] = {
    {"BaseColor", "Base Color", "baseColor", "vec3", ""},
    {"Metallic", "Metallic", "metallic", "float", ""},
    {"Roughness", "Roughness", "roughness", "float", ""},
    {"Normal", "Normal", "normalWS", "vec3", ""},
    {"Emissive", "Emissive", "emissive", "vec3", ""},
    {"Opacity", "Opacity", "opacity", "float", ""},
    {"AmbientOcclusion", "Ambient Occlusion", "ao", "float", ""},
    {"SpecularWeight", "Specular Weight", "specularWeight", "float", ""},
    {"SpecularColor", "Specular Color", "specularColor", "vec3", ""},
    {"SpecularIor", "Specular IOR", "specularIor", "float", ""},
    {"DiffuseRoughness", "Diffuse Roughness", "diffuseRoughness", "float", ""},
    {"ClearCoat", "Clear Coat", "clearCoat", "float", "GE_CLEARCOAT_ENABLED"},
    {"ClearCoatRoughness", "Clear Coat Roughness", "clearCoatRoughness", "float", "GE_CLEARCOAT_ENABLED"},
    {"ClearCoatIor", "Clear Coat IOR", "clearCoatIor", "float", "GE_CLEARCOAT_ENABLED"},
    {"CoatDarkening", "Coat Darkening", "coatDarkening", "float", "GE_CLEARCOAT_ENABLED"},
    {"CoatColor", "Coat Color", "coatColor", "vec3", "GE_CLEARCOAT_ENABLED"},
    {"CoatNormal", "Coat Normal", "coatNormalWS", "vec3", "GE_COAT_NORMAL_ENABLED"},
    {"SheenColor", "Sheen Color", "sheenColor", "vec3", "GE_SHEEN_ENABLED"},
    {"SheenRoughness", "Sheen Roughness", "sheenRoughness", "float", "GE_SHEEN_ENABLED"},
    {"FuzzColor", "Fuzz Color", "fuzzColor", "vec3", "GE_FUZZ_ENABLED"},
    {"FuzzRoughness", "Fuzz Roughness", "fuzzRoughness", "float", "GE_FUZZ_ENABLED"},
    {"Anisotropy", "Anisotropy", "anisotropy", "float", "GE_ANISOTROPY_ENABLED"},
    {"AnisotropyRotation", "Anisotropy Rotation", "anisotropyRotation", "float", "GE_ANISOTROPY_ENABLED"},
    {"SubsurfaceColor", "Subsurface Color", "subsurfaceColor", "vec3", "GE_SUBSURFACE_ENABLED"},
    {"Thickness", "Thickness", "thickness", "float", "GE_SUBSURFACE_ENABLED"},
    {"DiffuseTransmission", "Diffuse Transmission", "diffuseTransmission", "float", "GE_DIFFUSE_TRANSMISSION_ENABLED"},
    {"DiffuseTransmissionAlbedo", "Diffuse Transmission Albedo", "diffuseTransmissionAlbedo", "vec3", "GE_DIFFUSE_TRANSMISSION_ENABLED"},
    {"TransmissionWeight", "Transmission Weight", "transmissionWeight", "float", "GE_TRANSMISSION_ENABLED"},
    {"TransmissionColor", "Transmission Color", "transmissionColor", "vec3", "GE_TRANSMISSION_ENABLED"},
    {"TransmissionRefractionStrength", "Transmission Refraction Strength", "transmissionRefractionStrength", "float", "GE_TRANSMISSION_ENABLED"},
    {"TransmissionBlur", "Transmission Blur", "transmissionBlur", "float", "GE_TRANSMISSION_ENABLED"},
    {"RefractionDistance", "Refraction Distance", "refractionDistance", "float", "GE_TRANSMISSION_ENABLED"},
    {"AttenuationColor", "Attenuation Color", "attenuationColor", "vec3", "GE_TRANSMISSION_ENABLED"},
    {"AttenuationDistance", "Attenuation Distance", "attenuationDistance", "float", "GE_TRANSMISSION_ENABLED"},
    {"ThinFilmWeight", "Thin Film Weight", "thinFilmWeight", "float", "GE_IRIDESCENCE_ENABLED"},
    {"ThinFilmThickness", "Thin Film Thickness", "thinFilmThickness", "float", "GE_IRIDESCENCE_ENABLED"},
    {"ThinFilmIor", "Thin Film IOR", "thinFilmIor", "float", "GE_IRIDESCENCE_ENABLED"},
};

} // namespace GameEngine::ShaderGraph
