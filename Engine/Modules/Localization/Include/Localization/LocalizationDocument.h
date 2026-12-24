#pragma once
#include "Localization/LocalizationCatalog.h"
#include <string_view>
#include <vector>

namespace GameEngine::Localization
{
struct TranslationEntry
{
    std::string Key;
    std::string Context;
    std::string Notes;
    std::map<std::string, std::string> Translations;
};

enum class KeySearchScope
{
    KeysOnly,
    AllText,
    MissingOnly,
    IssuesOnly,
};

struct CatalogIssue
{
    StringId Id = 0;
    std::string Key;
    std::string Locale;
    std::string Message;
};

// Editable catalog on the editor thread. Mutations validate a complete candidate
// before adoption; runtime catalogs remain independent snapshots.
class LocalizationDocument
{
public:
    bool Load(std::istream& input, std::string& error);
    bool Write(std::ostream& output, std::string& error) const;
    bool Update(TranslationEntry entry, std::string& error);
    bool Remove(std::string_view key, std::string& error);
    bool Rename(std::string_view oldKey, std::string newKey, std::string& error);
    bool AddLocale(const std::string& locale, std::string& error);
    bool RemoveLocale(const std::string& locale, std::string& error);
    const std::string& SourceLocale() const { return m_SourceLocale; }
    bool SetSourceLocale(const std::string& locale, std::string& error);
    const std::map<StringId, TranslationEntry>& Entries() const { return m_Entries; }
    const std::vector<std::string>& Locales() const { return m_Locales; }
    // The entries with a source translation whose `locale` translation is absent, empty, or (for a
    // translation locale) has a plural without a case for one of its plural categories; sorted by id.
    std::vector<StringId> Missing(const std::string& locale) const;
    // Returns every syntax, placeholder-parity, and missing-plural issue for the source locale and `locale`.
    std::vector<CatalogIssue> ValidateCatalog(const std::string& locale) const;
    // The entries whose key contains `filter` (case-insensitive, ASCII letters), sorted by key;
    // with `missingOnly`, only those Missing(locale) lists. An empty filter matches every key.
    std::vector<StringId> FindKeys(std::string_view filter, const std::string& locale, bool missingOnly) const;
    std::vector<StringId> FindKeys(std::string_view filter, const std::string& locale, KeySearchScope scope) const;
    std::shared_ptr<LocalizationCatalog> CreatePreview(const std::string& locale, std::string& error) const;
    bool ExportPo(std::ostream& output, const std::string& locale, std::string& error) const;
    bool ImportPo(std::istream& input, const std::string& locale, std::string& error);
    bool ExportCsv(std::ostream& output, std::string& error) const;
    bool ImportCsv(std::istream& input, std::string& error);
    bool ExportXliff(std::ostream& output, const std::string& locale, std::string& error) const;
    bool ImportXliff(std::istream& input, const std::string& locale, std::string& error);
private:
    bool Validate(std::string& error) const;
    std::map<StringId, TranslationEntry> m_Entries;
    std::string m_SourceLocale = "en";
    std::vector<std::string> m_Locales = {"en"};
};
// Preview-only transformation of formatted text: no mutation of ICU patterns or
// shipping translations. Accents, padding and boundary markers expose clipping.
std::string Pseudolocalize(std::string_view formattedText);
}
