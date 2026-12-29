#pragma once

#include "Types/Types.h"
#include "UI/Controls/Dropdown.h"

namespace GameEngine
{
namespace Components
{
struct FilmSimulationEffect;
}

struct InspectorContext;

// Resolve a project stock and its print together. No asset or UI pointers
// survive an inspector rebuild.
class FilmStockPicker
{
public:
    explicit FilmStockPicker(const Components::FilmSimulationEffect& film);
    void AddRows(const InspectorContext& context) const;

private:
    Vector<Dropdown::Option> m_Stocks;
    Vector<Dropdown::Option> m_Processes;
    int m_SelectedStock{0};
    int m_SelectedProcess{0};
    float32 m_StockMix;
};
} // namespace GameEngine
