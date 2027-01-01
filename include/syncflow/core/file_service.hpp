#pragma once
#include <filesystem>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace syncflow {
struct FileReadOptions {
    std::size_t maxBytes = 1024 * 1024;
    bool allowBinary = false;
};

class FileService {
public:
    explicit FileService(std::filesystem::path workspaceRoot = {});
    ~FileService();
    FileService(const FileService&) = delete;
    FileService& operator=(const FileService&) = delete;
    bool setWorkspaceRoot(const std::filesystem::path& path, std::string* error = nullptr);
    std::filesystem::path workspaceRoot() const;
    std::vector<std::string> listFiles(std::string* error = nullptr, bool* truncated = nullptr,
                                      std::size_t maxEntries = 10000, std::size_t maxDepth = 32) const;
    std::optional<std::string> readFile(const std::string& relativePath, std::string* error = nullptr,
                                        FileReadOptions options = {}) const;
    bool writeFile(const std::string& relativePath, const std::string& contents, std::string* error = nullptr) const;
    bool writeFileIfUnchanged(const std::string& relativePath, const std::string& contents,
                              const std::string& expectedBase, bool expectedExists,
                              std::string* error = nullptr) const;
    bool pathIsAllowed(const std::string& relativePath, bool mustExist,
                       std::filesystem::path* resolved = nullptr, std::string* error = nullptr) const;
private:
    std::filesystem::path root_;
    int rootFd_ = -1;
};
}
