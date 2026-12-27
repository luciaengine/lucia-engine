#include "Localization/LocalizationDocument.h"

#include "Types/ParseNumber.h"

#include <algorithm>
#include <cctype>
#include <iterator>
#include <set>
#include <sstream>
#include <stdexcept>
#include <vector>

namespace GameEngine::Localization
{
namespace
{
std::string EscapeCsvField(std::string_view value)
{
    const bool needsQuotes = value.find_first_of(",\"\r\n") != std::string_view::npos;
    if (!needsQuotes) return std::string(value);
    std::string out;
    out.reserve(value.size() + 2);
    out.push_back('"');
    for (char c : value)
    {
        if (c == '"') out.push_back('"');
        out.push_back(c);
    }
    out.push_back('"');
    return out;
}

std::vector<std::vector<std::string>> ParseCsvRows(std::string_view input)
{
    if (input.size() >= 3 && static_cast<unsigned char>(input[0]) == 0xEF &&
        static_cast<unsigned char>(input[1]) == 0xBB && static_cast<unsigned char>(input[2]) == 0xBF)
        input.remove_prefix(3);

    std::vector<std::vector<std::string>> rows;
    std::vector<std::string> row;
    std::string field;
    bool inQuotes = false;
    bool fieldStarted = false;

    for (size_t i = 0; i < input.size(); ++i)
    {
        const char c = input[i];
        if (inQuotes)
        {
            if (c == '"')
            {
                if (i + 1 < input.size() && input[i + 1] == '"')
                {
                    field.push_back('"');
                    ++i;
                }
                else
                {
                    inQuotes = false;
                }
            }
            else
            {
                field.push_back(c);
            }
        }
        else if (c == '"' && !fieldStarted)
        {
            inQuotes = true;
            fieldStarted = true;
        }
        else if (c == ',')
        {
            row.push_back(std::move(field));
            field.clear();
            fieldStarted = false;
        }
        else if (c == '\n' || c == '\r')
        {
            if (c == '\r' && i + 1 < input.size() && input[i + 1] == '\n')
                ++i;
            row.push_back(std::move(field));
            field.clear();
            fieldStarted = false;
            if (!(row.size() == 1 && row.front().empty()))
                rows.push_back(std::move(row));
            row.clear();
        }
        else
        {
            if (c == '"')
                throw std::runtime_error("Unexpected quote inside unquoted CSV field.");
            field.push_back(c);
            fieldStarted = true;
        }
    }
    if (inQuotes)
        throw std::runtime_error("Unterminated quoted field in CSV.");
    if (fieldStarted || !row.empty())
    {
        row.push_back(std::move(field));
        rows.push_back(std::move(row));
    }
    return rows;
}

std::string EscapeXml(std::string_view value)
{
    std::string out;
    out.reserve(value.size());
    for (char c : value)
    {
        switch (c)
        {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&apos;"; break;
        default: out.push_back(c); break;
        }
    }
    return out;
}

std::string UnescapeXml(std::string_view value)
{
    std::string out;
    out.reserve(value.size());
    for (size_t i = 0; i < value.size(); ++i)
    {
        if (value[i] != '&')
        {
            out.push_back(value[i]);
            continue;
        }
        const size_t semi = value.find(';', i + 1);
        if (semi == std::string_view::npos)
            throw std::runtime_error("Unterminated XML entity.");
        const std::string_view ent = value.substr(i + 1, semi - i - 1);
        if (ent == "amp") out.push_back('&');
        else if (ent == "lt") out.push_back('<');
        else if (ent == "gt") out.push_back('>');
        else if (ent == "quot") out.push_back('"');
        else if (ent == "apos") out.push_back('\'');
        else if (ent.size() >= 2 && ent[0] == '#')
        {
            size_t pos = 1;
            int base = 10;
            if (ent[1] == 'x' || ent[1] == 'X')
            {
                base = 16;
                pos = 2;
            }
            if (pos >= ent.size())
                throw std::runtime_error("Empty numeric XML entity.");
            const auto codePoint = ParseUnsigned(ent.substr(pos), base);
            if (!codePoint || *codePoint > 0x10FFFFu)
                throw std::runtime_error("Invalid numeric XML entity.");
            const auto cp = static_cast<uint32_t>(*codePoint);
            if ((cp < 0x20 && cp != '\t' && cp != '\n' && cp != '\r') ||
                (cp >= 0xD800 && cp <= 0xDFFF) || cp == 0xFFFE || cp == 0xFFFF)
                throw std::runtime_error("Invalid XML character.");
            if (cp <= 0x7Ful)
                out.push_back(static_cast<char>(cp));
            else if (cp <= 0x7FFul)
            {
                out.push_back(static_cast<char>(0xC0u | (cp >> 6)));
                out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
            }
            else if (cp <= 0xFFFFul)
            {
                out.push_back(static_cast<char>(0xE0u | (cp >> 12)));
                out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
                out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
            }
            else
            {
                out.push_back(static_cast<char>(0xF0u | (cp >> 18)));
                out.push_back(static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu)));
                out.push_back(static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu)));
                out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
            }
        }
        else
        {
            throw std::runtime_error("Unsupported XML entity: &" + std::string(ent) + ";");
        }
        i = semi;
    }
    return out;
}

bool ExtractXmlAttribute(std::string_view tag, std::string_view name, std::string& outValue)
{
    std::string needle = std::string(name) + "=";
    size_t pos = 0;
    while ((pos = tag.find(needle, pos)) != std::string_view::npos)
    {
        if (pos > 0 && !std::isspace(static_cast<unsigned char>(tag[pos - 1])))
        {
            pos += needle.size();
            continue;
        }
        const size_t qPos = pos + needle.size();
        if (qPos >= tag.size() || (tag[qPos] != '"' && tag[qPos] != '\''))
        {
            pos += needle.size();
            continue;
        }
        const char quote = tag[qPos];
        const size_t endQ = tag.find(quote, qPos + 1);
        if (endQ == std::string_view::npos)
            throw std::runtime_error("Unterminated XML attribute value.");
        outValue = UnescapeXml(tag.substr(qPos + 1, endQ - qPos - 1));
        return true;
    }
    return false;
}

bool ExtractXmlElementText(std::string_view block, std::string_view tagName, std::string& outText)
{
    const std::string openPrefix = "<" + std::string(tagName);
    const std::string closeTag = "</" + std::string(tagName) + ">";
    size_t start = 0;
    while ((start = block.find(openPrefix, start)) != std::string_view::npos)
    {
        const size_t after = start + openPrefix.size();
        if (after < block.size() && block[after] != '>' && block[after] != '/' &&
            !std::isspace(static_cast<unsigned char>(block[after])))
        {
            start = after;
            continue;
        }
        const size_t openEnd = block.find('>', after);
        if (openEnd == std::string_view::npos)
            throw std::runtime_error("Unterminated XML tag <" + std::string(tagName) + ">.");
        if (openEnd > 0 && block[openEnd - 1] == '/')
        {
            outText.clear();
            return true;
        }
        const size_t closeStart = block.find(closeTag, openEnd + 1);
        if (closeStart == std::string_view::npos)
            throw std::runtime_error("Missing closing XML tag " + closeTag + ".");
        outText = UnescapeXml(block.substr(openEnd + 1, closeStart - openEnd - 1));
        return true;
    }
    return false;
}
} // namespace

bool LocalizationDocument::ExportCsv(std::ostream& output, std::string& error) const
{
    output << "key,context,notes";
    for (const auto& locale : m_Locales)
        output << ',' << EscapeCsvField(locale);
    output << '\n';

    std::vector<const TranslationEntry*> sorted;
    sorted.reserve(m_Entries.size());
    for (const auto& [id, entry] : m_Entries)
        sorted.push_back(&entry);
    std::sort(sorted.begin(), sorted.end(), [](const TranslationEntry* a, const TranslationEntry* b) {
        return a->Key < b->Key;
    });

    for (const TranslationEntry* entry : sorted)
    {
        output << EscapeCsvField(entry->Key)
               << ',' << EscapeCsvField(entry->Context)
               << ',' << EscapeCsvField(entry->Notes);
        for (const auto& locale : m_Locales)
        {
            const auto found = entry->Translations.find(locale);
            output << ',' << EscapeCsvField(found == entry->Translations.end() ? std::string_view{} : std::string_view(found->second));
        }
        output << '\n';
    }
    if (!output)
    {
        error = "Could not write CSV file.";
        return false;
    }
    error.clear();
    return true;
}

bool LocalizationDocument::ImportCsv(std::istream& input, std::string& error)
{
    try
    {
        const std::string bytes{std::istreambuf_iterator<char>(input), {}};
        if (input.bad())
            throw std::runtime_error("Could not read CSV file.");
        const auto rows = ParseCsvRows(bytes);
        if (rows.empty() || rows.front().size() < 4)
            throw std::runtime_error("CSV must start with header: key,context,notes,<locales...>.");
        const auto& header = rows.front();
        if (header[0] != "key" || header[1] != "context" || header[2] != "notes")
            throw std::runtime_error("CSV header must begin with key,context,notes.");

        auto candidate = *this;
        std::vector<std::string> columns;
        columns.reserve(header.size() - 3);
        for (size_t col = 3; col < header.size(); ++col)
        {
            LocalizationCatalog norm;
            if (!norm.SetLocale(header[col], error))
                return false;
            const std::string normalized = norm.GetLocale();
            if (std::find(columns.begin(), columns.end(), normalized) != columns.end())
                throw std::runtime_error("Duplicate locale column in CSV: " + normalized);
            if (!candidate.AddLocale(normalized, error))
                return false;
            columns.push_back(normalized);
        }

        std::set<StringId> seen;
        for (size_t r = 1; r < rows.size(); ++r)
        {
            const auto& row = rows[r];
            if (row.size() != header.size())
                throw std::runtime_error("CSV row " + std::to_string(r + 1) + " has " +
                                         std::to_string(row.size()) + " columns; expected " +
                                         std::to_string(header.size()) + ".");
            const std::string& key = row[0];
            if (key.empty())
                throw std::runtime_error("CSV row " + std::to_string(r + 1) + " has an empty key.");
            const StringId id = HashStringId(key);
            if (!seen.insert(id).second)
                throw std::runtime_error("Duplicate key in CSV: " + key);
            auto& entry = candidate.m_Entries[id];
            if (!entry.Key.empty() && entry.Key != key)
                throw std::runtime_error("Translation key hash collision: " + key);
            entry.Key = key;
            entry.Context = row[1];
            entry.Notes = row[2];
            for (size_t i = 0; i < columns.size(); ++i)
            {
                const std::string& loc = columns[i];
                const std::string& val = row[3 + i];
                if (val.empty() && loc != candidate.m_SourceLocale)
                    entry.Translations.erase(loc);
                else if (!val.empty())
                    entry.Translations[loc] = val;
            }
        }
        if (!candidate.Validate(error))
            return false;
        *this = std::move(candidate);
        error.clear();
        return true;
    }
    catch (const std::exception& exception)
    {
        error = std::string("CSV import: ") + exception.what();
        return false;
    }
}

bool LocalizationDocument::ExportXliff(std::ostream& output, const std::string& locale, std::string& error) const
{
    if (std::find(m_Locales.begin(), m_Locales.end(), locale) == m_Locales.end())
    {
        error = "Add the target locale before exporting.";
        return false;
    }
    output << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
           << "<xliff version=\"1.2\" xmlns=\"urn:oasis:names:tc:xliff:document:1.2\">\n"
           << "  <file source-language=\"" << EscapeXml(m_SourceLocale)
           << "\" target-language=\"" << EscapeXml(locale)
           << "\" datatype=\"plaintext\" original=\"catalog.localization\">\n"
           << "    <body>\n";

    std::vector<const TranslationEntry*> sorted;
    sorted.reserve(m_Entries.size());
    for (const auto& [id, entry] : m_Entries)
        sorted.push_back(&entry);
    std::sort(sorted.begin(), sorted.end(), [](const TranslationEntry* a, const TranslationEntry* b) {
        return a->Key < b->Key;
    });

    for (const TranslationEntry* entry : sorted)
    {
        const auto sourceIt = entry->Translations.find(m_SourceLocale);
        if (sourceIt == entry->Translations.end())
            continue;
        const auto targetIt = entry->Translations.find(locale);
        output << "      <trans-unit id=\"" << EscapeXml(entry->Key) << "\">\n"
               << "        <source>" << EscapeXml(sourceIt->second) << "</source>\n"
               << "        <target>" << EscapeXml(targetIt == entry->Translations.end() ? std::string_view{} : std::string_view(targetIt->second)) << "</target>\n";
        if (!entry->Context.empty())
            output << "        <note from=\"context\">" << EscapeXml(entry->Context) << "</note>\n";
        if (!entry->Notes.empty())
            output << "        <note from=\"translator\">" << EscapeXml(entry->Notes) << "</note>\n";
        output << "      </trans-unit>\n";
    }
    output << "    </body>\n  </file>\n</xliff>\n";
    if (!output)
    {
        error = "Could not write XLIFF file.";
        return false;
    }
    error.clear();
    return true;
}

bool LocalizationDocument::ImportXliff(std::istream& input, const std::string& locale, std::string& error)
{
    try
    {
        const std::string bytes{std::istreambuf_iterator<char>(input), {}};
        if (input.bad())
            throw std::runtime_error("Could not read XLIFF file.");
        auto candidate = *this;
        if (!candidate.AddLocale(locale, error))
            return false;
        LocalizationCatalog normalizer;
        if (!normalizer.SetLocale(locale, error))
            return false;
        const std::string target = normalizer.GetLocale();
        if (target == candidate.m_SourceLocale)
        {
            error = "Import into a translation locale, not the source locale (" + candidate.m_SourceLocale + ").";
            return false;
        }

        const std::string_view doc(bytes);
        const size_t fileTagStart = doc.find("<file");
        if (fileTagStart == std::string_view::npos)
            throw std::runtime_error("Missing <file> element.");
        const size_t fileTagEnd = doc.find('>', fileTagStart);
        if (fileTagEnd == std::string_view::npos)
            throw std::runtime_error("Unterminated <file> tag.");
        const std::string_view fileTag = doc.substr(fileTagStart, fileTagEnd - fileTagStart + 1);
        std::string fileTarget;
        if (ExtractXmlAttribute(fileTag, "target-language", fileTarget) && !fileTarget.empty())
        {
            if (!normalizer.SetLocale(fileTarget, error) || normalizer.GetLocale() != target)
                throw std::runtime_error("XLIFF target-language differs from selected locale.");
        }

        std::set<StringId> seen;
        size_t pos = fileTagEnd + 1;
        size_t unitCount = 0;
        while ((pos = doc.find("<trans-unit", pos)) != std::string_view::npos)
        {
            const size_t tagEnd = doc.find('>', pos);
            if (tagEnd == std::string_view::npos)
                throw std::runtime_error("Unterminated <trans-unit> tag.");
            const std::string_view openTag = doc.substr(pos, tagEnd - pos + 1);
            const size_t closePos = doc.find("</trans-unit>", tagEnd + 1);
            if (closePos == std::string_view::npos)
                throw std::runtime_error("Missing </trans-unit> closing tag.");
            const std::string_view body = doc.substr(tagEnd + 1, closePos - tagEnd - 1);

            std::string key;
            if (!ExtractXmlAttribute(openTag, "id", key) || key.empty())
                throw std::runtime_error("<trans-unit> is missing a non-empty id attribute.");
            const StringId id = HashStringId(key);
            if (!seen.insert(id).second)
                throw std::runtime_error("Duplicate XLIFF key: " + key);
            const auto found = candidate.m_Entries.find(id);
            if (found == candidate.m_Entries.end() || found->second.Key != key)
                throw std::runtime_error("Unknown translation key in XLIFF: " + key);

            std::string sourceText;
            if (!ExtractXmlElementText(body, "source", sourceText))
                throw std::runtime_error("Missing <source> for key: " + key);
            const auto expected = found->second.Translations.find(candidate.m_SourceLocale);
            if (expected == found->second.Translations.end() || expected->second != sourceText)
                throw std::runtime_error("Source text changed; re-export before importing key: " + key);

            std::string targetText;
            if (ExtractXmlElementText(body, "target", targetText) && !targetText.empty())
                found->second.Translations[target] = std::move(targetText);

            ++unitCount;
            pos = closePos + 13;
        }
        if (unitCount == 0)
            throw std::runtime_error("XLIFF file contains no <trans-unit> entries.");
        if (!candidate.Validate(error))
            return false;
        *this = std::move(candidate);
        error.clear();
        return true;
    }
    catch (const std::exception& exception)
    {
        error = std::string("XLIFF import: ") + exception.what();
        return false;
    }
}
} // namespace GameEngine::Localization
