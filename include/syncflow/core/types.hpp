#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace syncflow {
struct ChatMessage {
    std::int64_t id = 0;
    std::string role;
    std::string text;
    std::vector<std::string> attachedFiles;
    std::vector<std::string> toolCalls;
    std::vector<std::string> changedFiles;
    std::int64_t createdAt = 0;
};
struct Chat {
    std::string id;
    std::string groupId;
    std::string title;
    std::string draft;
    std::vector<std::string> attachedFiles;
    std::vector<ChatMessage> messages;
};
struct ChatGroup {
    std::string id;
    std::string name;
    bool expanded = false;
    std::vector<Chat> chats;
};
struct LlmSettings {
    std::string provider = "gemini";
    std::string modelAlias = "hydrogen";
    std::string modelId;
    std::string thinkLevel = "medium";
    std::string apiKeyEnvironment = "GEMINI_API_KEY";
};
struct AgentRunRecord {
    std::string id;
    std::string chatId;
    std::string projectId;
    std::string modelAlias;
    std::string status = "queued";
    std::int64_t startedAt = 0;
    std::int64_t finishedAt = 0;
    std::string error;
};
struct RunEventRecord {
    std::int64_t id = 0;
    std::string runId;
    std::int64_t sequence = 0;
    std::string eventType;
    std::string payload;
    std::int64_t createdAt = 0;
};
struct RecoverySummary {
    std::size_t interruptedRuns = 0;
    std::size_t cancelledApprovals = 0;
    std::size_t unknownCommandResults = 0;
    std::size_t unknownWriteProposals = 0;
};

struct CommandApprovalRecord {
    std::string id;
    std::string runId;
    int commandId = -1;
    std::string program;
    std::string argumentsJson = "[]";
    std::string workingDirectory;
    std::string sandboxProfile;
    std::string decision = "pending";
    std::string riskLevel = "medium";
    std::string riskReasons;
    bool destructive = false;
    bool networkCapable = false;
    bool credentialSensitive = false;
    bool longRunning = false;
    std::string executionStatus = "not_started";
    int exitCode = -1;
    bool timedOut = false;
    std::string standardOutput;
    std::string standardError;
    std::int64_t requestedAt = 0;
    std::int64_t decidedAt = 0;
    std::int64_t completedAt = 0;
};
struct ProjectSettings {
    std::string modelAlias = "hydrogen";
    std::string thinkLevel = "medium";
    std::int64_t updatedAt = 0;
};
struct ProjectEditorState {
    std::string activeFile;
    std::int64_t caretOffset = 0;
    std::int64_t scrollLine = 0;
    std::int64_t updatedAt = 0;
};
struct WriteProposalRecord {
    std::string id;
    std::string runId;
    std::string chatId;
    std::string filePath;
    std::string proposedContent;
    std::string baseContent;
    std::string reason;
    std::string status = "pending";
    bool baseExisted = true;
    std::int64_t createdAt = 0;
    std::int64_t resolvedAt = 0;
};
struct EditorRecoveryRecord {
    std::string filePath;
    std::string bufferContent;
    std::string baseContent;
    bool baseExisted = true;
    std::int64_t updatedAt = 0;
};
struct FileSnapshot {
    std::string relativePath;
    std::string content;
    std::string sha256;
};
}
