#include "Localization/LocalizationScriptApi.h"

#include "Core/Engine.h"
#include "Engine/GameUI/GameplayUI.h"
#include "Localization/LocalizationCatalog.h"
#include "Types/StringId.h"
#include "UI/UIManager.h"

#include <istream>
#include <memory>
#include <streambuf>

namespace GameEngine::Localization::Script
{
namespace
{

class StringViewStreamBuf final : public std::streambuf
{
public:
    explicit StringViewStreamBuf(std::string_view text)
    {
        if (!text.empty())
        {
            char* begin = const_cast<char*>(text.data());
            setg(begin, begin, begin + text.size());
        }
    }
};

std::shared_ptr<LocalizationCatalog> ResolveCatalog()
{
    auto& engine = EngineCore::GetInstance();
    if (UIManager* ui = GameUI::GetUIManager())
    {
        if (const auto& existing = ui->GetLocalizationCatalog())
            return existing;
        auto fallback = engine.GetLocalizationCatalog();
        ui->SetLocalizationCatalog(fallback);
        return fallback;
    }
    return engine.GetLocalizationCatalog();
}

} // namespace

bool LoadJson(std::string_view utf8Json)
{
    auto catalog = ResolveCatalog();
    if (!catalog)
        return false;
    StringViewStreamBuf buffer{utf8Json};
    std::istream stream{&buffer};
    std::string error;
    const bool ok = catalog->Load(stream, error);
    if (ok)
    {
        if (UIManager* ui = GameUI::GetUIManager())
            ui->SetLocalizationCatalog(catalog);
    }
    return ok;
}

bool SetLocale(std::string_view locale)
{
    auto catalog = ResolveCatalog();
    if (!catalog)
        return false;
    std::string error;
    return catalog->SetLocale(std::string(locale), error);
}

std::string GetLocale()
{
    auto catalog = ResolveCatalog();
    return catalog ? catalog->GetLocale() : std::string{};
}

bool SetSystemLocale()
{
    auto catalog = ResolveCatalog();
    if (!catalog)
        return false;
    std::string error;
    return catalog->SetSystemLocale(error);
}

std::string Resolve(StringId key, std::string_view fallback)
{
    auto catalog = ResolveCatalog();
    if (!catalog)
        return std::string(fallback);
    return catalog->Resolve(key, fallback);
}

std::string ResolveKey(std::string_view key, std::string_view fallback)
{
    return Resolve(HashStringId(key), fallback);
}

std::string GetLanguageDisplayName(std::string_view locale)
{
    return LanguageDisplayName(locale);
}

} // namespace GameEngine::Localization::Script
