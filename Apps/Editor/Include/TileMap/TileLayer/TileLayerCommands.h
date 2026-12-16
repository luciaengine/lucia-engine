#pragma once

#include "TileMap/TileLayer/TileLayerEdits.h"
#include "UndoRedo/IEditorCommand.h"

namespace GameEngine
{
namespace Editor
{

/**
 * @brief Reversible existence command for deleting or duplicating a layer (inverted Do/Undo).
 * Resolves the world and runtime store when run so undo stays valid across panel rebuilds.
 */
class TileLayerExistenceCommand final : public IEditorCommand
{
public:
    TileLayerExistenceCommand(const char* name, bool createsOnDo,
                              TileLayerEdits::LayerRestoreData data);

    const char* GetName() const override { return m_Name; }
    const char* GetTypeName() const override { return "TileLayerExistence"; }
    void Do() override;
    void Undo() override;

private:
    void Create();
    void Destroy();

    const char* m_Name;
    bool m_CreatesOnDo;
    TileLayerEdits::LayerRestoreData m_Data;
};

/**
 * @brief A before/after pair of every layer's editable state. One command
 * shape covers rename, lock, visibility and reorder.
 */
class TileLayerStateCommand final : public IEditorCommand
{
public:
    TileLayerStateCommand(const char* name, TileLayerEdits::LayerStateSnapshot before,
                          TileLayerEdits::LayerStateSnapshot after);

    const char* GetName() const override { return m_Name; }
    const char* GetTypeName() const override { return "TileLayerState"; }
    void Do() override;
    void Undo() override;

private:
    const char* m_Name;
    TileLayerEdits::LayerStateSnapshot m_Before;
    TileLayerEdits::LayerStateSnapshot m_After;
};

} // namespace Editor
} // namespace GameEngine
