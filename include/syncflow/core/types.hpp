#pragma once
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
struct FileSnapshot {
    std::string relativePath;
    std::string content;
    std::string sha256;
};
}
