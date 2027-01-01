#include "syncflow/ui/main_window.hpp"

#include "framework.hpp"
#include "theme.hpp"
#include "widgets.hpp"
#include "syncflow/editor/scanner.hpp"

#include <X11/Xatom.h>
#include <X11/keysym.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cctype>
#include <ctime>
#include <clocale>
#include <cstdlib>
#include <sys/file.h>
#include <fcntl.h>
#include <cstring>
#include <cstdio>
#include <cerrno>
#include <filesystem>
#include <poll.h>
#include <json-c/json.h>
#include <sys/stat.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace syncflow::ui_native {
namespace {
using ui::Color;
using ui::Rect;

Color token(const char* key) {
    const auto& t = theme::active_tokens();
    const std::string k(key);
    if (k == "bg") return t.window_bg;
    if (k == "panel") return t.surface_base;
    if (k == "header") return t.surface_elevated;
    if (k == "hover") return t.surface_hover;
    if (k == "border") return t.border;
    if (k == "text") return t.text_primary;
    if (k == "muted") return t.text_muted;
    return t.accent;
}

std::string extension(const std::string& path) {
    auto p = path.find_last_of('.');
    if (p == std::string::npos) return "text";
    return editor::Scanner::normalizeLanguage(path.substr(p + 1));
}

std::string makeId(const char* prefix) {
    static unsigned long serial = 0;
    return std::string(prefix) + "-" + std::to_string((unsigned long)time(nullptr)) + "-" + std::to_string(++serial);
}

std::string jsonStringArray(const std::vector<std::string>& values) {
    json_object* array = json_object_new_array();
    if (!array) return "[]";
    for (const auto& value : values) {
        json_object_array_add(array, json_object_new_string_len(value.data(), static_cast<int>(value.size())));
    }
    const char* encoded = json_object_to_json_string_ext(array, JSON_C_TO_STRING_PLAIN);
    std::string result = encoded ? encoded : "[]";
    json_object_put(array);
    return result;
}

std::size_t lineOffset(const editor::ScanResult& scan, int line) {
    if (scan.lineStarts.empty()) return 0;
    const auto index = (std::size_t)std::clamp(line - 1, 0, (int)scan.lineStarts.size() - 1);
    return scan.lineStarts[index];
}

int lineForOffset(const editor::ScanResult& scan, std::size_t offset) {
    auto it = std::upper_bound(scan.lineStarts.begin(), scan.lineStarts.end(), offset);
    return std::max(1, (int)std::distance(scan.lineStarts.begin(), it));
}

std::string languageFor(const std::string& path) { return extension(path); }

Color syntaxColor(const std::string& type, const std::string& context) {
    if (type == "comment") return Color::hex(0x999999);
    if (type == "string" || type == "escape") return type == "escape" ? Color::hex(0x19CFB0) : Color::hex(0xED8A18);
    if (type == "number" || type == "boolean") return type == "boolean" ? Color::hex(0xFF2F00) : Color::hex(0x19CFB0);
    if (type == "function") return Color::hex(0x29A6FF);
    if (type == "variableName" || type == "property" || type == "tag") return Color::hex(0x13B7ED);
    if (type == "keyword" || type == "declarator" || type == "preprocessor") return Color::hex(0x5B9FE3);
    if (type == "punctuation" || type == "operator") return Color::hex(0xADB3DB);
    if (context == "html" || context == "xml") return Color::hex(0xD4D4D4);
    return Color::hex(0xD4D4D4);
}

std::string tokenText(const editor::Token& t, const std::string& text, std::size_t from, std::size_t to) {
    const std::size_t a = std::max(from, t.start), b = std::min(to, t.end);
    if (b <= a || a >= text.size()) return {};
    return text.substr(a, b - a);
}

struct PaneRect { Rect outer{}, body{}; std::string module; };
}

class WorkspaceSurface final : public ui::Widget {
public:
    explicit WorkspaceSurface(MainWindow* owner) : owner_(owner) {
        interactive = true;
        chatInput_.set_placeholder("Ask the selected model about the attached project files…");
        chatInput_.on_change = [this](const std::string& v) {
            if (!owner_) return;
            if (auto* chat = activeChat()) chat->draft = v;
            owner_->draftDirty_ = true;
            owner_->draftDeadlineMs_ = (long long)anim::now_ms() + 350;
            if (owner_->canvas_) owner_->canvas_->invalidate_all();
        };
        chatInput_.on_submit = [this](const std::string&) { if (owner_) owner_->sendPrompt(); };
        chatInput_.on_redraw = [this]() { if (owner_ && owner_->canvas_) owner_->canvas_->invalidate_all(); };
        searchInput_.set_placeholder("Filter project files…");
        searchInput_.on_change = [this](const std::string& v) { filter_ = v; if (owner_ && owner_->canvas_) owner_->canvas_->invalidate_all(); };
        searchInput_.on_redraw = [this]() { if (owner_ && owner_->canvas_) owner_->canvas_->invalidate_all(); };
        projectPathInput_.set_placeholder("Absolute project folder path…");
        projectPathInput_.on_submit = [this](const std::string& path) {
            if (!owner_ || path.empty()) return;
            projectMenuOpen_ = false;
            projectPathEntryOpen_ = false;
            projectPathInput_.set_focused(false);
            owner_->switchProject(path);
        };
        projectPathInput_.on_redraw = [this]() { if (owner_ && owner_->canvas_) owner_->canvas_->invalidate_all(); };
    }

    void setBounds(int w, int h) { width_ = w; height_ = h; r={0,0,w,h}; invalidate(); }
    void refresh() { invalidate(); }
    void setComposerText(const std::string& s) { chatInput_.set_text(s); }
    void clearComposer() { chatInput_.set_text(""); }

