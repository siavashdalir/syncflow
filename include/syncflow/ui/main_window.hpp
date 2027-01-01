#pragma once
#include "syncflow/core/chat_store.hpp"
#include "syncflow/core/file_service.hpp"
#include "syncflow/core/llm_client.hpp"
#include "syncflow/core/sandbox.hpp"
#include "syncflow/editor/editor_document.hpp"
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <memory>
#include <string>
#include <vector>

namespace ui { class Canvas; }
namespace syncflow::ui_native {
class WorkspaceSurface;
class MainWindow {
public:
    MainWindow();
    ~MainWindow();
    int run();
private:
    bool initialize();
    void handleEvent(XEvent& event);
    void handleLlmEvents();
    bool saveDraft();
    void sendPrompt();
    void refreshFileList();
    void switchProject(const std::string& canonicalRoot, bool bypassDirtyPrompt = false, bool forceReload = false);
    void relinkProject(const std::string& oldCanonicalRoot, const std::string& newCanonicalRoot,
                       bool bypassDirtyPrompt = false);
    void saveEditor();
    void saveEditorState();
    void saveProjectSettings();
    void openFile(const std::string& relativePath, bool textOverride = false, bool bypassDirtyPrompt = false);
    void selectChat(const std::string& groupId, const std::string& chatId);
    void createGroup();
    void createChat(const std::string& groupId);
    void approveWrite(bool approved);
    void activatePendingWrite();
    void approveCommand(bool approved);
    bool recordRunEvent(const std::string& eventType, const std::string& payload);
    std::string databasePath() const;
    Display* display_ = nullptr;
    Window window_ = 0;
    Atom wmDelete_ = None;
    XIM inputMethod_ = nullptr;
    XIC inputContext_ = nullptr;
    std::unique_ptr<::ui::Canvas> canvas_;
    WorkspaceSurface* surface_ = nullptr;
    FileService files_;
    ChatStore store_;
    SandboxRunner sandbox_;
    LlmClient llm_;
    editor::EditorDocument editor_;
    std::vector<ChatGroup> groups_;
    std::string activeGroupId_, activeChatId_, activeFile_, pendingTextOverridePath_, pendingOpenPath_, pendingProjectPath_, pendingRelinkPath_, status_;
    std::string modelAlias_ = "hydrogen", thinkLevel_ = "medium", pendingChatId_;
    std::string pendingPath_, pendingContent_, pendingOldContent_, pendingReason_;
    bool pendingBaseExisted_ = true;
    std::vector<WriteProposalRecord> pendingWriteQueue_;
    int pendingCommandId_ = -1;
    std::string pendingCommandText_, pendingCommandProgram_;
    std::string editorBaseContent_, editorRecoveryPath_;
    std::string pendingRunId_, pendingApprovalId_, activeApprovalId_;
    std::int64_t runEventSequence_ = 0;
    std::vector<std::string> pendingCommandArgs_;
    CommandClassification pendingCommandClassification_;
    std::vector<std::string> attachedFiles_, fileList_;
    bool fileListTruncated_ = false;
    bool pendingOpenTextOverride_ = false, pendingClose_ = false;
    int instanceLockFd_ = -1;
    bool running_ = false, llmBusy_ = false, hasPendingWrite_ = false, hasPendingCommand_ = false;
    bool draftDirty_ = false, editorRecoveryPending_ = false, editorRecoveryConflict_ = false;
    bool projectTrusted_ = true, editorConflict_ = false;
    long long draftDeadlineMs_ = 0, editorRecoveryDeadlineMs_ = 0;
    std::uint64_t editorRecoveryStateId_ = 0;
    int width_ = 1500, height_ = 950;
    int editorScrollLine_ = 0;
    int mapperMode_ = 2;
    friend class WorkspaceSurface;
};
}
