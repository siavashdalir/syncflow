#include "syncflow/core/command_policy.hpp"
#include <algorithm>
#include <cctype>
#include <sstream>

namespace syncflow {
namespace {
std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}
bool containsAny(const std::string& value, const std::vector<std::string>& needles) {
    for (const auto& needle : needles) if (value.find(needle) != std::string::npos) return true;
    return false;
}
void addReason(CommandClassification& result, const std::string& reason) {
    if (std::find(result.reasons.begin(), result.reasons.end(), reason) == result.reasons.end())
        result.reasons.push_back(reason);
}
}

CommandClassification classifyCommand(const std::string& rawProgram,
                                      const std::vector<std::string>& arguments,
                                      const std::string& rawBackend) {
    CommandClassification result;
    const std::string program = lower(rawProgram);
    const std::string backend = lower(rawBackend);
    std::string joined;
    for (const auto& argument : arguments) {
        if (!joined.empty()) joined.push_back(' ');
        joined += lower(argument);
    }

    if (program == "rm" || program == "mv" || program == "cp" || program == "tar" ||
        program == "7z") {
        result.destructive = true;
        addReason(result, "Command can delete, replace or overwrite project files.");
    }
    if (program == "git" &&
        (containsAny(joined, {"reset --hard", "clean -f", "clean -d", "branch -d",
                              "branch -D", "checkout --", "restore ", "rebase --onto"}) ||
         containsAny(joined, {"push --force", "push -f"}))) {
        result.destructive = true;
        addReason(result, "Git arguments can discard local changes or rewrite repository history.");
    }
    if (program == "git" &&
        containsAny(joined, {" clone", "clone ", "fetch", "pull", "push", "submodule"})) {
        result.networkCapable = true;
        addReason(result, backend == "bubblewrap"
            ? "Git can use the network, but the bubblewrap profile disables networking."
            : "Git can use the network; the selected Incus instance network policy must be checked.");
    }
    if (program == "npm" || program == "pnpm" || program == "yarn" ||
        program == "cargo" || program == "go") {
        result.networkCapable = true;
        addReason(result, backend == "bubblewrap"
            ? "This tool may download dependencies, but the bubblewrap profile disables networking."
            : "This tool may download dependencies; the selected Incus instance network policy must be checked.");
    }
    bool arbitraryCodeExecution = false;
    if (program == "python" || program == "python3" || program == "node" || program == "php") {
        arbitraryCodeExecution = true;
        result.networkCapable = backend != "bubblewrap";
        addReason(result, "Interpreter execution can run arbitrary project code.");
        if (result.networkCapable)
            addReason(result, "The selected Incus instance may permit interpreter code to access the network.");
    }

    const std::vector<std::string> sensitiveMarkers = {
        ".env", ".ssh", ".aws", ".gnupg", ".kube", ".azure",
        ".pem", ".key", ".p12", ".pfx", "id_rsa", "id_ed25519",
        "credential", "secret", "token"
    };
    if (containsAny(joined, sensitiveMarkers)) {
        result.credentialSensitive = true;
        addReason(result, "Arguments reference a path or name commonly used for credentials or secrets.");
    }

    if (program == "cmake" || program == "make" || program == "ninja" ||
        program == "pytest" || program == "ctest" || program == "cargo" ||
        program == "go" || program == "npm" || program == "pnpm" || program == "yarn") {
        result.longRunning = true;
        addReason(result, "Command may run for an extended period and consume significant resources.");
    }

    const bool historyRewrite = program == "git" &&
        containsAny(joined, {"reset --hard", "clean -f", "push --force", "push -f", "branch -d", "branch -D"});
    if (historyRewrite || (result.destructive && result.credentialSensitive)) {
        result.riskLevel = "critical";
    } else if (result.destructive || result.networkCapable || result.credentialSensitive || arbitraryCodeExecution) {
        result.riskLevel = "high";
    } else if (result.longRunning || containsAny(joined, {"--privileged", "sudo"})) {
        result.riskLevel = "medium";
    } else {
        result.riskLevel = "low";
    }
    return result;
}
}
