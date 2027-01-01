#pragma once

#include <cstdint>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

namespace GameEngine
{
class UIElement;
}

namespace GameEngine::ProcThreeTreeEditor
{

/// Edits a draft. Only the studio's scene commands write a component.
class VegetationPage final
{
public:
    explicit VegetationPage(UIElement& panel);
    void Bind();
    void Load(std::string_view recipe);
    std::string Recipe() const;
    std::string Species() const;
    void SetStatus(const std::string& message);

private:
    enum class ExportFormat { Sheet, AnimatedGlb, Texture };

    void BindTextureExport();
    void BindSpecimens(int habitat, int slot);
    void BindScale(const std::string& key);
    void BindInteger(const std::string& key, int minimum, int maximum);
    void ShowTiming(float maturity);
    void ChooseReference();
    void ShowReference();
    void Export(ExportFormat format);

    UIElement& m_Panel;
    nlohmann::json m_Draft;
    std::string m_PendingReference;
    uint64_t m_ReferenceRequest = 0;
};

} // namespace GameEngine::ProcThreeTreeEditor
