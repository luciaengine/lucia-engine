// (c) Eduardo Doria and contributors
// SPDX-License-Identifier: MIT
// Dialogue graph, expression evaluator, variable store, and runner adapted in design
// from Arakuma-Studio/JasperEngine engine/core/dialogue.

#pragma once

#include "Types/FlatMap.h"
#include "Types/Types.h"

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace GameEngine::Dialogue
{

using DialogueValue = std::variant<std::monostate, bool, int64, float64, std::string>;

/// Typed variable store backing dialogue conditions and assignments.
class DialogueVariables
{
  public:
    void Set(std::string_view name, DialogueValue value);
    bool TryGet(std::string_view name, DialogueValue& outValue) const;
    bool GetBool(std::string_view name, bool defaultValue = false) const;
    int64 GetInt(std::string_view name, int64 defaultValue = 0) const;
    float64 GetNumber(std::string_view name, float64 defaultValue = 0.0) const;
    std::string GetString(std::string_view name, std::string_view defaultValue = {}) const;
    bool Contains(std::string_view name) const;
    void Clear();

    const FlatMap<std::string, DialogueValue>& All() const { return m_Values; }

  private:
    FlatMap<std::string, DialogueValue> m_Values;
};

/// Evaluates boolean, numeric, and string expressions against a DialogueVariables store.
/// Supports literals, variable identifiers, unary `!`/`-`, arithmetic `+ - * /`,
/// comparisons `== != < <= > >=`, logical `&& ||`, and parenthesized grouping.
class DialogueExpression
{
  public:
    static bool Evaluate(std::string_view expression,
                         const DialogueVariables& vars,
                         DialogueValue& outResult,
                         std::string* outError = nullptr);

    static bool EvaluateBool(std::string_view expression,
                             const DialogueVariables& vars,
                             bool defaultOnError = false,
                             std::string* outError = nullptr);
};

struct DialogueAction
{
    std::string VariableName;
    std::string ValueExpression;
    std::string Command; // optional host event/command name
};

struct DialogueChoice
{
    std::string Text;
    std::string LocalizationKey;
    std::string Condition; // empty = always available
    std::string NextNodeId;
    std::vector<DialogueAction> Actions;
};

struct DialogueNode
{
    std::string Id;
    std::string Speaker;
    std::string Text;
    std::string LocalizationKey;
    std::string NextNodeId; // used when Choices is empty
    std::vector<DialogueAction> OnEnterActions;
    std::vector<DialogueChoice> Choices;
};

struct DialogueProgram
{
    static constexpr uint32 kFormatVersion = 1;

    std::string Title;
    std::string StartNodeId;
    std::vector<DialogueNode> Nodes;

    const DialogueNode* FindNode(std::string_view nodeId) const;
    std::string ToJsonString() const;
    static bool FromJsonString(std::string_view jsonText,
                               DialogueProgram& outProgram,
                               std::string* outError = nullptr);
};

struct DialogueStepView
{
    bool Finished = true;
    std::string NodeId;
    std::string Speaker;
    std::string Text;
    std::string LocalizationKey;
    std::vector<DialogueChoice> AvailableChoices;
};

/// Stateful dialogue runtime evaluating conditions, mutating variables, and emitting host commands.
class DialogueRunner
{
  public:
    using CommandCallback = std::function<void(const std::string& command)>;

    void SetCommandCallback(CommandCallback callback) { m_OnCommand = std::move(callback); }
    bool Start(const DialogueProgram* program, DialogueVariables* variables);
    bool Advance();
    bool Choose(size_t visibleChoiceIndex);
    void Stop();

    bool IsActive() const { return m_Active; }
    const DialogueStepView& CurrentView() const { return m_View; }
    int32 GetVisitCount(std::string_view nodeId) const;

  private:
    bool EnterNode(std::string_view nodeId);
    void ExecuteActions(const std::vector<DialogueAction>& actions);

    const DialogueProgram* m_Program = nullptr;
    DialogueVariables* m_Variables = nullptr;
    CommandCallback m_OnCommand;
    bool m_Active = false;
    std::string m_CurrentNodeId;
    DialogueStepView m_View{};
    FlatMap<std::string, int32> m_VisitCounts;
};

} // namespace GameEngine::Dialogue
