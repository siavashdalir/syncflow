#pragma once
#include "syncflow/core/types.hpp"
#include <sqlite3.h>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace syncflow {
class ChatStore {
public:
    ChatStore() = default;
    ~ChatStore();
    ChatStore(const ChatStore&) = delete;
    ChatStore& operator=(const ChatStore&) = delete;
    bool open(const std::string& databasePath, std::string* error = nullptr);
    void close();
    bool ensureSchema(std::string* error = nullptr);
    bool ensureProject(const std::string& canonicalRoot, std::string* projectId = nullptr, std::string* error = nullptr);
    std::vector<std::pair<std::string, std::string>> listProjects(std::string* error = nullptr) const;
    std::string activeProjectId() const { return activeProjectId_; }
    bool activeProjectTrusted(std::string* error = nullptr) const;
    bool setActiveProjectTrusted(bool trusted, std::string* error = nullptr);
    bool relinkProject(const std::string& oldCanonicalRoot, const std::string& newCanonicalRoot,
                       std::string* error = nullptr);
    bool saveEditorState(const ProjectEditorState& state, std::string* error = nullptr);
    std::optional<ProjectEditorState> loadEditorState(std::string* error = nullptr) const;
    bool saveProjectSettings(const ProjectSettings& settings, std::string* error = nullptr);
    std::optional<ProjectSettings> loadProjectSettings(std::string* error = nullptr) const;
    std::vector<ChatGroup> loadGroups(std::string* error = nullptr) const;
    bool saveGroup(const ChatGroup& group, std::string* error = nullptr);
    bool saveChat(const Chat& chat, std::string* error = nullptr);
    bool saveDraft(const std::string& chatId, const std::string& draft,
                   const std::vector<std::string>& files, std::string* error = nullptr);
    bool appendMessage(const std::string& chatId, const ChatMessage& message, std::string* error = nullptr);
    bool createRun(const AgentRunRecord& run, std::string* error = nullptr);
    bool updateRun(const std::string& runId, const std::string& status,
                   std::int64_t finishedAt = 0, const std::string& errorText = {},
                   std::string* error = nullptr);
    std::optional<AgentRunRecord> loadRun(const std::string& runId,
                                          std::string* error = nullptr) const;
    bool appendRunEvent(const RunEventRecord& event, std::string* error = nullptr);
    std::vector<RunEventRecord> loadRunEvents(const std::string& runId,
                                               std::string* error = nullptr) const;
    bool createCommandApproval(const CommandApprovalRecord& approval, std::string* error = nullptr);
    bool resolveCommandApproval(const std::string& approvalId, const std::string& decision,
                                std::int64_t decidedAt, std::string* error = nullptr);
    bool completeCommandExecution(const std::string& approvalId, int exitCode, bool timedOut, bool cancelled,
                                  const std::string& standardOutput, const std::string& standardError,
                                  std::int64_t completedAt, std::string* error = nullptr);
    bool recoverInterruptedState(RecoverySummary* summary, std::string* error = nullptr);
    std::vector<CommandApprovalRecord> loadCommandApprovals(const std::string& runId,
                                                             std::string* error = nullptr) const;
    bool saveAppState(const std::string& key, const std::string& value, std::string* error = nullptr);
    std::string loadAppState(const std::string& key, std::string* error = nullptr) const;
    bool saveEditorRecovery(const std::string& filePath, const std::string& bufferContent,
                            const std::string& baseContent, bool baseExisted = true,
                            std::string* error = nullptr);
    std::optional<EditorRecoveryRecord> loadEditorRecovery(std::string* error = nullptr) const;
    bool clearEditorRecovery(std::string* error = nullptr);
    bool createWriteProposal(const WriteProposalRecord& proposal, std::string* error = nullptr);
    bool resolveWriteProposal(const std::string& proposalId, const std::string& status,
                              std::string* error = nullptr);
    std::vector<WriteProposalRecord> loadPendingWriteProposals(std::string* error = nullptr) const;
    std::string databasePath() const { return path_; }
private:
    sqlite3* db_ = nullptr;
    std::string path_;
    std::string activeProjectId_ = "default";
};
}
