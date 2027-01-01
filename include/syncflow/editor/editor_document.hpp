#pragma once
#include "syncflow/editor/scanner.hpp"
#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace syncflow::editor {
struct EditRecord { std::string before, after; std::size_t caretBefore=0, caretAfter=0; std::uint64_t stateBefore=0, stateAfter=0; };
class EditorDocument {
public:
    void setText(std::string text, std::string language);
    bool isDirty() const { return currentStateId_ != savedStateId_; }
    void markSaved() { savedStateId_ = currentStateId_; }
    void markDirty() { savedStateId_ = 0; }
    std::uint64_t stateId() const { return currentStateId_; }
    const std::string& text() const { return text_; }
    const std::string& language() const { return language_; }
    const ScanResult& scanMap() const { return scan_; }
    std::size_t caret() const { return caret_; }
    std::size_t selectionAnchor() const { return anchor_; }
    void setCaret(std::size_t position, bool extend = false);
    void insert(const std::string& value);
    void backspace();
    void eraseForward();
    void undo();
    void redo();
    void replace(std::string text, std::size_t cursorPosition);
    void toggleFold(std::size_t foldIndex);
    void unfoldAll();
    bool folded(std::size_t foldIndex) const;
    std::vector<int> visibleLines() const;
    std::pair<std::size_t,std::size_t> selection() const;
    void selectAll();
private:
    void applyEdit(std::string next, std::size_t caretAfter);
    static std::size_t previousUtf8(const std::string& s, std::size_t at);
    static std::size_t nextUtf8(const std::string& s, std::size_t at);
    std::string text_, language_="text";
    ScanResult scan_;
    std::size_t caret_=0, anchor_=0;
    std::uint64_t currentStateId_=0, savedStateId_=0, nextStateId_=0;
    std::vector<EditRecord> undo_, redo_;
    std::set<std::size_t> folded_;
};
}
