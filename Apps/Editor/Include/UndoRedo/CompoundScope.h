#pragma once

#include "UndoRedo/UndoRedoService.h"

#include <string>
#include <utility>

namespace GameEngine::Editor
{
/// Closes the undo group when an edit returns or throws.
class CompoundScope
{
public:
    CompoundScope(UndoRedoService* undo, std::string name) : m_Undo(undo)
    {
        if (m_Undo)
            m_Undo->BeginCompound(std::move(name));
    }
    ~CompoundScope()
    {
        if (m_Undo)
            m_Undo->EndCompound();
    }
    CompoundScope(const CompoundScope&) = delete;
    CompoundScope& operator=(const CompoundScope&) = delete;

private:
    UndoRedoService* m_Undo = nullptr;
};
} // namespace GameEngine::Editor
