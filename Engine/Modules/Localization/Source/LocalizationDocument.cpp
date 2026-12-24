#include "Localization/LocalizationDocument.h"
#include "Localization/MessageCheck.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <cctype>
#include <iterator>
#include <set>
#include <sstream>

namespace GameEngine::Localization
{
namespace
{
bool IsMissing(const TranslationEntry& entry, const std::string& locale, const std::string& sourceLocale)
{
    if (!entry.Translations.contains(sourceLocale)) return false;
    const auto text = entry.Translations.find(locale);
    if (text == entry.Translations.end() || text->second.empty()) return true;
    // The source locale is never missing; plural categories are checked on translations.
    return locale != sourceLocale && !MissingPluralCategories(text->second, locale).empty();
}

std::string LowerAscii(std::string_view text)
{
    std::string result(text);
    std::transform(result.begin(), result.end(), result.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return result;
}

std::string JoinList(const std::vector<std::string>& items)
{
    std::string out;
    for (const auto& item : items)
        out += (out.empty() ? "" : ", ") + item;
    return out;
}
}

bool LocalizationDocument::Load(std::istream& input, std::string& error)
{
    try
    {
        const std::string bytes{std::istreambuf_iterator<char>(input), {}};
        LocalizationCatalog catalog;
        std::istringstream validation(bytes);
        if (!catalog.Load(validation, error)) return false;
        const auto json = nlohmann::json::parse(bytes);
        LocalizationDocument candidate;
        candidate.m_SourceLocale = catalog.GetSourceLocale();
        candidate.m_Locales.clear();
        for (const auto& [locale, entries] : json.items())
        {
            if (locale == "$metadata" || locale == "$sourceLocale") continue;
            if (!catalog.SetLocale(locale, error)) return false;
            const auto normalized = catalog.GetLocale();
            candidate.m_Locales.push_back(normalized);
            for (const auto& [key, value] : entries.items())
            {
                auto& entry = candidate.m_Entries[HashStringId(key)];
                entry.Key = key;
                entry.Translations[normalized] = value.get<std::string>();
            }
        }
        if (json.contains("$metadata"))
            for (const auto& [key, metadata] : json.at("$metadata").items())
            {
                const auto found = candidate.m_Entries.find(HashStringId(key));
                if (found == candidate.m_Entries.end()) throw std::runtime_error("Metadata references unknown key: " + key);
                found->second.Context = metadata.value("context", std::string{});
                found->second.Notes = metadata.value("notes", std::string{});
            }
        *this = std::move(candidate);
        error.clear();
        return true;
    }
    catch (const std::exception& exception) { error = exception.what(); return false; }
}
bool LocalizationDocument::Write(std::ostream& output, std::string& error) const
{
    try
    {
        auto json = nlohmann::json::object();
        if (m_SourceLocale != "en") json["$sourceLocale"] = m_SourceLocale;
        for (const auto& locale : m_Locales) json[locale] = nlohmann::json::object();
        for (const auto& [id, entry] : m_Entries)
        {
            for (const auto& [locale, text] : entry.Translations) json[locale][entry.Key] = text;
            if (!entry.Context.empty()) json["$metadata"][entry.Key]["context"] = entry.Context;
            if (!entry.Notes.empty()) json["$metadata"][entry.Key]["notes"] = entry.Notes;
        }
        output << json.dump(2) << '\n';
        if (!output) throw std::runtime_error("Could not write catalog.");
        error.clear(); return true;
    }
    catch (const std::exception& exception) { error = exception.what(); return false; }
}
bool LocalizationDocument::Validate(std::string& error) const
{
    std::ostringstream bytes;
    if (!Write(bytes, error)) return false;
    std::istringstream input(bytes.str());
    LocalizationCatalog catalog;
    return catalog.Load(input, error);
}
bool LocalizationDocument::Update(TranslationEntry entry, std::string& error)
{
    const auto id = HashStringId(entry.Key);
    if (const auto found = m_Entries.find(id); found != m_Entries.end() && found->second.Key != entry.Key)
    { error = "Translation key hash collision."; return false; }
    if (!entry.Translations.contains(m_SourceLocale))
    {
        error = m_SourceLocale == "en"
            ? "Provide English source text."
            : "Provide source text for " + m_SourceLocale + ".";
        return false;
    }
    for (const auto& [locale, text] : entry.Translations)
        if (std::find(m_Locales.begin(), m_Locales.end(), locale) == m_Locales.end())
        { error = "Add the locale before editing its translations: " + locale; return false; }
    auto candidate = *this;
    candidate.m_Entries[id] = std::move(entry);
    if (!candidate.Validate(error)) return false;
    *this = std::move(candidate); return true;
}
bool LocalizationDocument::Remove(std::string_view key, std::string& error)
{
    const auto id = HashStringId(key);
    const auto found = m_Entries.find(id);
    if (found == m_Entries.end() || found->second.Key != key)
    {
        error = "Translation key does not exist: " + std::string(key);
        return false;
    }
    auto candidate = *this;
    candidate.m_Entries.erase(id);
    if (!candidate.Validate(error)) return false;
    *this = std::move(candidate);
    error.clear();
    return true;
}
bool LocalizationDocument::Rename(std::string_view oldKey, std::string newKey, std::string& error)
{
    if (newKey.empty())
    {
        error = "New translation key must not be empty.";
        return false;
    }
    const auto oldId = HashStringId(oldKey);
    const auto found = m_Entries.find(oldId);
    if (found == m_Entries.end() || found->second.Key != oldKey)
    {
        error = "Translation key does not exist: " + std::string(oldKey);
        return false;
    }
    if (oldKey == newKey)
    {
        error.clear();
        return true;
    }
    const auto newId = HashStringId(newKey);
    if (const auto existing = m_Entries.find(newId); existing != m_Entries.end())
    {
        error = existing->second.Key == newKey
            ? "Translation key already exists: " + newKey
            : "Translation key hash collision: " + newKey;
        return false;
    }
    auto candidate = *this;
    auto entry = std::move(candidate.m_Entries.at(oldId));
    candidate.m_Entries.erase(oldId);
    entry.Key = std::move(newKey);
    candidate.m_Entries.emplace(newId, std::move(entry));
    if (!candidate.Validate(error)) return false;
    *this = std::move(candidate);
    error.clear();
    return true;
}
bool LocalizationDocument::AddLocale(const std::string& locale, std::string& error)
{
    LocalizationCatalog catalog;
    if (!catalog.SetLocale(locale, error)) return false;
    const auto normalized = catalog.GetLocale();
    if (std::find(m_Locales.begin(), m_Locales.end(), normalized) == m_Locales.end())
        m_Locales.push_back(normalized);
    return true;
}
bool LocalizationDocument::RemoveLocale(const std::string& locale, std::string& error)
{
    if (locale == m_SourceLocale)
    {
        error = "Cannot remove the source locale: " + locale;
        return false;
    }
    const auto found = std::find(m_Locales.begin(), m_Locales.end(), locale);
    if (found == m_Locales.end())
    {
        error = "Locale is not in the catalog: " + locale;
        return false;
    }
    auto candidate = *this;
    candidate.m_Locales.erase(std::find(candidate.m_Locales.begin(), candidate.m_Locales.end(), locale));
    for (auto& [id, entry] : candidate.m_Entries)
        entry.Translations.erase(locale);
    if (!candidate.Validate(error)) return false;
    *this = std::move(candidate);
    error.clear();
    return true;
}
bool LocalizationDocument::SetSourceLocale(const std::string& locale, std::string& error)
{
    LocalizationCatalog catalog;
    if (!catalog.SetLocale(locale, error)) return false;
    const auto normalized = catalog.GetLocale();
    auto candidate = *this;
    if (std::find(candidate.m_Locales.begin(), candidate.m_Locales.end(), normalized) == candidate.m_Locales.end())
        candidate.m_Locales.push_back(normalized);
    candidate.m_SourceLocale = normalized;
    if (!candidate.Validate(error)) return false;
    *this = std::move(candidate);
    error.clear();
    return true;
}
std::vector<StringId> LocalizationDocument::Missing(const std::string& locale) const
{
    std::vector<StringId> result;
    for (const auto& [id, entry] : m_Entries)
        if (IsMissing(entry, locale, m_SourceLocale)) result.push_back(id);
    return result;
}
std::vector<CatalogIssue> LocalizationDocument::ValidateCatalog(const std::string& locale) const
{
    std::vector<CatalogIssue> issues;
    for (const auto& [id, entry] : m_Entries)
    {
        const auto sourceIt = entry.Translations.find(m_SourceLocale);
        if (sourceIt == entry.Translations.end() || sourceIt->second.empty())
        {
            issues.push_back({id, entry.Key, m_SourceLocale, "Missing source text."});
            continue;
        }
        const std::string& source = sourceIt->second;
        if (const auto problem = CheckMessage(source, m_SourceLocale))
            issues.push_back({id, entry.Key, m_SourceLocale, problem->Problem});
        if (locale == m_SourceLocale)
            continue;
        const auto targetIt = entry.Translations.find(locale);
        if (targetIt == entry.Translations.end() || targetIt->second.empty())
            continue;
        const std::string& translation = targetIt->second;
        if (const auto problem = CheckMessage(translation, locale))
        {
            issues.push_back({id, entry.Key, locale, problem->Problem});
            continue;
        }
        const auto wanted = MessageArgumentNames(source);
        const auto used = MessageArgumentNames(translation);
        if (wanted != used)
        {
            std::vector<std::string> extra;
            std::vector<std::string> missing;
            std::set_difference(used.begin(), used.end(), wanted.begin(), wanted.end(), std::back_inserter(extra));
            std::set_difference(wanted.begin(), wanted.end(), used.begin(), used.end(), std::back_inserter(missing));
            std::string msg = !extra.empty()
                ? "Extra argument(s): " + JoinList(extra)
                : "Missing argument(s): " + JoinList(missing);
            issues.push_back({id, entry.Key, locale, std::move(msg)});
        }
        const auto missingPlurals = MissingPluralCategories(translation, locale);
        if (!missingPlurals.empty())
            issues.push_back({id, entry.Key, locale, "Missing plural case(s): " + JoinList(missingPlurals)});
    }
    return issues;
}
std::vector<StringId> LocalizationDocument::FindKeys(std::string_view filter, const std::string& locale, bool missingOnly) const
{
    return FindKeys(filter, locale, missingOnly ? KeySearchScope::MissingOnly : KeySearchScope::KeysOnly);
}
std::vector<StringId> LocalizationDocument::FindKeys(std::string_view filter, const std::string& locale, KeySearchScope scope) const
{
    const auto needle = LowerAscii(filter);
    std::set<StringId> issueIds;
    if (scope == KeySearchScope::IssuesOnly)
    {
        for (const auto& issue : ValidateCatalog(locale))
            issueIds.insert(issue.Id);
    }
    const bool searchAllFields = (scope == KeySearchScope::AllText || scope == KeySearchScope::IssuesOnly);
    std::vector<std::pair<std::string, StringId>> found;
    for (const auto& [id, entry] : m_Entries)
    {
        if (scope == KeySearchScope::MissingOnly && !IsMissing(entry, locale, m_SourceLocale)) continue;
        if (scope == KeySearchScope::IssuesOnly && !issueIds.contains(id)) continue;
        auto key = LowerAscii(entry.Key);
        bool matches = needle.empty() || key.find(needle) != std::string::npos;
        if (!matches && searchAllFields)
        {
            if (const auto src = entry.Translations.find(m_SourceLocale);
                src != entry.Translations.end() && LowerAscii(src->second).find(needle) != std::string::npos)
                matches = true;
            else if (const auto tgt = entry.Translations.find(locale);
                     tgt != entry.Translations.end() && LowerAscii(tgt->second).find(needle) != std::string::npos)
                matches = true;
            else if (LowerAscii(entry.Context).find(needle) != std::string::npos ||
                     LowerAscii(entry.Notes).find(needle) != std::string::npos)
                matches = true;
        }
        if (!matches) continue;
        found.emplace_back(std::move(key), id);
    }
    // Case-insensitive order, ties broken by the exact key so the order is total.
    std::sort(found.begin(), found.end(), [this](const auto& left, const auto& right)
    {
        if (left.first != right.first) return left.first < right.first;
        return m_Entries.at(left.second).Key < m_Entries.at(right.second).Key;
    });
    std::vector<StringId> result;
    result.reserve(found.size());
    for (const auto& item : found) result.push_back(item.second);
    return result;
}
std::shared_ptr<LocalizationCatalog> LocalizationDocument::CreatePreview(const std::string& locale, std::string& error) const
{
    std::ostringstream bytes;
    if (!Write(bytes, error)) return {};
    std::istringstream input(bytes.str());
    auto catalog = std::make_shared<LocalizationCatalog>();
    if (!catalog->Load(input, error) || !catalog->SetLocale(locale, error)) return {};
    return catalog;
}
std::string Pseudolocalize(std::string_view text)
{
    std::string result = "[!! ";
    size_t letters = 0;
    for (const unsigned char character : text)
    {
        switch (character)
        {
        case 'a': result += "á"; break; case 'e': result += "ë"; break;
        case 'i': result += "ï"; break; case 'o': result += "ö"; break;
        case 'u': result += "ü"; break; case 'A': result += "Á"; break;
        case 'E': result += "Ë"; break; case 'I': result += "Ï"; break;
        case 'O': result += "Ö"; break; case 'U': result += "Ü"; break;
        default: result += static_cast<char>(character); break;
        }
        if ((character & 0xc0) != 0x80) ++letters;
    }
    result += std::string((letters + 2) / 3, '~');
    return result + " !!]";
}
}
