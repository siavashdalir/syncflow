#pragma once
#include "syncflow/core/types.hpp"
#include "syncflow/core/command_policy.hpp"
#include <atomic>
#include <deque>
#include <mutex>
#include <condition_variable>
#include <functional>
#include <string>
#include <thread>
#include <vector>
#include <utility>

namespace syncflow {
class FileService;
class SandboxRunner;
enum class LlmEventType { Progress, Response, Error, WriteProposal, CommandApproval, CommandResult };
struct LlmEvent {
    LlmEventType type = LlmEventType::Progress;
    std::string text, path, content, oldContent, reason, program;
    int commandId = -1;
    int exitCode = -1;
    bool timedOut = false;
    bool baseExisted = true;
    bool cancelled = false;
    std::string standardOutput, standardError;
    std::vector<std::string> arguments;
    CommandClassification commandClassification;
    std::vector<std::string> toolCalls, changedFiles;

    LlmEvent() = default;
    LlmEvent(LlmEventType eventType, std::string message)
        : type(eventType), text(std::move(message)) {}
};
class LlmClient {
public:
    LlmClient(FileService* files, SandboxRunner* sandbox);
    ~LlmClient();
    LlmClient(const LlmClient&) = delete;
    LlmClient& operator=(const LlmClient&) = delete;
    bool sendMessage(const std::string& prompt, const std::vector<ChatMessage>& history,
                     const std::vector<std::string>& attachedFiles,
                     const std::string& modelAlias, const std::string& thinkLevel,
                     bool allowProjectTools = false, std::string* error = nullptr);
    void cancel();
    bool resolveCommandApproval(int commandId, bool approved,
                                const std::function<bool()>& beforeRelease = {});
    int wakeFd() const { return wakePipe_[0]; }
    std::vector<LlmEvent> drainEvents();
private:
    void worker(std::string prompt, std::vector<ChatMessage> history,
                std::vector<std::string> files, std::string alias, std::string think, bool allowProjectTools);
    void post(LlmEvent event);
    FileService* files_ = nullptr;
    SandboxRunner* sandbox_ = nullptr;
    std::thread thread_;
    std::atomic<bool> busy_{false}, cancel_{false};
    std::atomic<int> nextCommandId_{1};
    std::mutex approvalMutex_;
    std::condition_variable approvalCv_;
    int pendingCommandId_ = -1;
    bool commandResolved_ = false, commandApproved_ = false;
    mutable std::mutex mutex_;
    std::deque<LlmEvent> events_;
    int wakePipe_[2]{-1,-1};
};
}
