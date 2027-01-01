#pragma once
#include <string>
#include <vector>

namespace syncflow {
struct CommandClassification {
    std::string riskLevel = "medium";
    bool destructive = false;
    bool networkCapable = false;
    bool credentialSensitive = false;
    bool longRunning = false;
    std::vector<std::string> reasons;
};

CommandClassification classifyCommand(const std::string& program,
                                      const std::vector<std::string>& arguments,
                                      const std::string& sandboxBackend);
}
