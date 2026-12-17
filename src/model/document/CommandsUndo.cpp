#include "model/document/Commands.h"
#include <QUndoCommand>

#include <memory>
#include <vector>

namespace {

// Edits made under one key, one after another: one step of undo.
class KeyedCommand : public QUndoCommand {
public:
    KeyedCommand(QString key, QUndoCommand* first) : QUndoCommand(first->text()), m_key(std::move(key)) { m_steps.emplace_back(first); }
    static constexpr int kId = 0x4b45;  // ("KE")
    int id() const override { return kId; }
    void redo() override
    {
        for (auto& step : m_steps)
            step->redo();
    }
    void undo() override
    {
        for (auto it = m_steps.rbegin(); it != m_steps.rend(); ++it)
            (*it)->undo();
    }
    bool mergeWith(QUndoCommand const* other) override
    {
        auto* next = const_cast<KeyedCommand*>(static_cast<KeyedCommand const*>(other));
        if (other->id() != kId || next->m_key != m_key)
            return false;
        for (auto& step : next->m_steps)
            m_steps.push_back(std::move(step));
        next->m_steps.clear();
        return true;
    }

private:
    QString m_key;
    std::vector<std::unique_ptr<QUndoCommand>> m_steps;
};

} // namespace

void Document::beginMacro(QString const& text)
{
    m_editGroups.push_back({text, false});
}

void Document::endMacro()
{
    if (m_editGroups.isEmpty())
        return;
    bool const opened = m_editGroups.last().opened;
    m_editGroups.removeLast();
    if (opened)
        m_undo.endMacro();
}

void Document::pushUndo(QUndoCommand* command)
{
    for (EditGroup& group : m_editGroups)
        if (!group.opened) {
            m_undo.beginMacro(group.text);
            group.opened = true;
        }
    if (!m_editKey.isEmpty() && m_editGroups.isEmpty())
        command = new KeyedCommand(m_editKey, command);
    m_undo.push(command);
}
