#pragma once
#include <string>
#include <atomic>
#include <vector>

namespace syncflow {
struct SandboxResult {
    int exitCode = -1;
    bool timedOut = false;
    bool cancelled = false;
    std::string standardOutput;
    std::string standardError;
};
class SandboxRunner {
public:
    bool isAvailable() const;
    std::string backendName() const;
    SandboxResult run(const std::string& workspace, const std::string& program,
                      const std::vector<std::string>& arguments,
                      int timeoutMs = 120000, std::size_t outputLimit = 64*1024,
                      const std::atomic<bool>* cancelFlag = nullptr) const;
    static const std::vector<std::string>& defaultAllowedPrograms();
private:
    SandboxResult runProcess(const std::vector<std::string>& argv,
                             const std::vector<std::string>& environment,
                             int timeoutMs, std::size_t outputLimit, const std::atomic<bool>* cancelFlag) const;
};
}
