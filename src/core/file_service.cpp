#include "syncflow/core/file_service.hpp"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <cstdint>
#include <cctype>
#include <fnmatch.h>
#include <sstream>
#include <fcntl.h>
#include <fstream>
#include <sys/stat.h>
#include <unistd.h>
#ifdef __linux__
#include <linux/openat2.h>
#include <sys/syscall.h>
#endif

namespace syncflow {
namespace fs = std::filesystem;
namespace {
void setError(std::string* out, const std::string& message) { if (out) *out = message; }
bool isWithin(const fs::path& root, const fs::path& candidate) {
    auto r = root.begin(), c = candidate.begin();
    for (; r != root.end() && c != candidate.end(); ++r, ++c) if (*r != *c) return false;
    return r == root.end();
}
bool badRelative(const std::string& value) {
    if (value.empty() || value.find('\0') != std::string::npos) return true;
    fs::path p(value);
    if (p.is_absolute() || p.has_root_name()) return true;
    for (const auto& part : p) if (part == "..") return true;
    return false;
}

struct IgnoreRule {
    std::string pattern;
    bool negated = false;
    bool directoryOnly = false;
    bool anchored = false;
};
void appendIgnoreRules(const std::string& contents, std::vector<IgnoreRule>& rules) {
    std::istringstream input(contents);
    std::string line;
    while (std::getline(input, line)) {
        while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) line.pop_back();
        auto first = std::find_if_not(line.begin(), line.end(),
            [](unsigned char ch) { return std::isspace(ch); });
        line.erase(line.begin(), first);
        if (line.empty() || line[0] == '#') continue;
        IgnoreRule rule;
        if (line[0] == '!') { rule.negated = true; line.erase(line.begin()); }
        if (line.empty()) continue;
        if (line[0] == '/') { rule.anchored = true; line.erase(line.begin()); }
        if (!line.empty() && line.back() == '/') { rule.directoryOnly = true; line.pop_back(); }
        if (!line.empty()) { rule.pattern = std::move(line); rules.push_back(std::move(rule)); }
    }
}
bool ignoreRuleMatches(const IgnoreRule& rule, const std::string& relativePath, bool isDirectory) {
    const bool hasSlash = rule.pattern.find('/') != std::string::npos;
    fs::path relative(relativePath);
    std::string prefix;
    std::vector<std::string> parts;
    for (const auto& part : relative) parts.push_back(part.string());
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (!prefix.empty()) prefix += '/';
        prefix += parts[i];
        const bool componentIsDirectory = i + 1 < parts.size() || isDirectory;
        if (rule.directoryOnly && !componentIsDirectory) continue;
        if (hasSlash || rule.anchored) {
            if (::fnmatch(rule.pattern.c_str(), prefix.c_str(), FNM_PATHNAME) == 0) return true;
        } else if (::fnmatch(rule.pattern.c_str(), parts[i].c_str(), 0) == 0) {
            return true;
        }
    }
    return false;
}
bool isIgnoredPath(const std::vector<IgnoreRule>& rules, const std::string& path, bool isDirectory) {
    bool ignored = false;
    for (const auto& rule : rules) {
        if (ignoreRuleMatches(rule, path, isDirectory)) ignored = !rule.negated;
    }
    return ignored;
}
bool mayBeReincludedBelow(const std::vector<IgnoreRule>& rules, const std::string& directory) {
    for (const auto& rule : rules) {
        if (!rule.negated) continue;
        const auto slash = rule.pattern.find('/');
        if (slash == std::string::npos) return true;
        if (rule.pattern == directory || rule.pattern.rfind(directory + "/", 0) == 0) return true;
    }
    return false;
}
bool componentsFor(const std::string& raw, std::vector<std::string>& parts) {
    if (badRelative(raw)) return false;
    for (const auto& part : fs::path(raw).lexically_normal()) {
        const auto name = part.string();
        if (name.empty() || name == "." || name == ".." || name == "/") return false;
        parts.push_back(name);
    }
    return !parts.empty();
}
int openParent(int rootFd, const std::vector<std::string>& parts, std::string* error) {
    int current = ::dup(rootFd);
    if (current < 0) { setError(error, "Unable to duplicate project root descriptor: " + std::string(std::strerror(errno))); return -1; }
    for (std::size_t i = 0; i + 1 < parts.size(); ++i) {
        int next = ::openat(current, parts[i].c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
        if (next < 0) { const int e = errno; ::close(current); setError(error, "Unsafe or unavailable parent directory: " + std::string(std::strerror(e))); return -1; }
        ::close(current);
        current = next;
    }
    return current;
}
int openRegularFile(int rootFd, const std::string& raw, std::string* error) {
    std::vector<std::string> parts;
    if (!componentsFor(raw, parts)) { setError(error, "Invalid project-relative file path."); return -1; }
#ifdef __linux__
#ifdef SYS_openat2
    struct open_how how{};
    how.flags = O_RDONLY | O_CLOEXEC | O_NOFOLLOW;
    how.resolve = RESOLVE_BENEATH | RESOLVE_NO_SYMLINKS | RESOLVE_NO_MAGICLINKS;
    int secureFd = static_cast<int>(::syscall(SYS_openat2, rootFd, raw.c_str(), &how, sizeof(how)));
    if (secureFd >= 0) {
        struct stat st{};
        if (::fstat(secureFd, &st) == 0 && S_ISREG(st.st_mode)) return secureFd;
        ::close(secureFd); setError(error, "File is not a regular file."); return -1;
    }
    if (errno != ENOSYS && errno != EINVAL && errno != E2BIG) {
        setError(error, "Secure project file open failed: " + std::string(std::strerror(errno)));
        return -1;
    }
#endif
#endif
    int parent = openParent(rootFd, parts, error);
    if (parent < 0) return -1;
    int fd = ::openat(parent, parts.back().c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    const int saved = errno;
    ::close(parent);
    if (fd < 0) { setError(error, "Unable to open project file: " + std::string(std::strerror(saved))); return -1; }
    struct stat st{};
    if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        const int e = errno; ::close(fd); setError(error, "File is not a regular file: " + std::string(std::strerror(e))); return -1;
    }
    return fd;
}
}
FileService::FileService(fs::path root) { if (!root.empty()) setWorkspaceRoot(root); }
FileService::~FileService() { if (rootFd_ >= 0) ::close(rootFd_); }
bool FileService::setWorkspaceRoot(const fs::path& path, std::string* error) {
    std::error_code ec;
    auto canonical = fs::canonical(path, ec);
    if (ec || !fs::is_directory(canonical, ec)) { setError(error, "Project root must be an existing directory."); return false; }
    int fd = ::open(canonical.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) { setError(error, "Unable to open project root: " + std::string(std::strerror(errno))); return false; }
    if (rootFd_ >= 0) ::close(rootFd_);
    rootFd_ = fd;
    root_ = std::move(canonical);
    return true;
}
fs::path FileService::workspaceRoot() const { return root_; }
bool FileService::pathIsAllowed(const std::string& relativePath, bool mustExist,
                                fs::path* resolved, std::string* error) const {
    if (root_.empty() || rootFd_ < 0) { setError(error, "Open a project folder first."); return false; }
    if (badRelative(relativePath)) { setError(error, "Absolute paths, empty paths and parent traversal are not allowed."); return false; }
    std::error_code ec;
    fs::path candidate = root_ / fs::path(relativePath).lexically_normal();
    fs::path canonical;
    if (mustExist) canonical = fs::canonical(candidate, ec);
    else {
        fs::path parent = fs::canonical(candidate.parent_path(), ec);
        if (!ec) canonical = parent / candidate.filename();
    }
    if (ec || canonical.empty() || !isWithin(root_, canonical)) {
        setError(error, "Path escapes the selected project root or resolves through an unsafe symlink.");
        return false;
    }
    if (mustExist) {
        auto st = fs::symlink_status(candidate, ec);
        if (ec || fs::is_symlink(st) || !fs::is_regular_file(st)) {
            setError(error, "File does not exist or is not a regular, non-symlink file."); return false;
        }
    }
    if (resolved) *resolved = canonical;
    return true;
}
std::vector<std::string> FileService::listFiles(std::string* error, bool* truncated,
                                                       std::size_t maxEntries, std::size_t maxDepth) const {
    std::vector<std::string> out;
    if (truncated) *truncated = false;
    if (root_.empty() || rootFd_ < 0) { setError(error, "Open a project folder first."); return out; }

    std::vector<IgnoreRule> rules;
    appendIgnoreRules(".git/\n.syncflow/\nbuild/\nnode_modules/\nvendor/\ndist/\ntarget/\n.cache/\n.venv/\nvenv/\n__pycache__/\n.idea/\n.vscode/\nout/\ncoverage/\n*.swp\n*.tmp\n*~\n", rules);
    std::string ignoreError;
    if (auto gitIgnore = readFile(".gitignore", &ignoreError)) appendIgnoreRules(*gitIgnore, rules);
    ignoreError.clear();
    if (auto syncflowIgnore = readFile(".syncflowignore", &ignoreError)) appendIgnoreRules(*syncflowIgnore, rules);
    std::error_code ec;
    fs::recursive_directory_iterator it(root_, fs::directory_options::skip_permission_denied, ec), end;
    std::size_t visited = 0;
    while (!ec && it != end) {
        if (visited >= maxEntries) {
            if (truncated) *truncated = true;
            break;
        }
        ++visited;
        const bool symlink = it->is_symlink(ec);
        if (ec) break;
        if (symlink) {
            if (it->is_directory(ec)) it.disable_recursion_pending();
        } else if (it->path().filename() == ".git" || it->path().filename() == ".syncflow") {
            if (it->is_directory(ec)) it.disable_recursion_pending();
        } else {
            const bool directory = it->is_directory(ec);
            if (ec) break;
            const fs::path relativePath = it->path().lexically_relative(root_);
            const std::string relative = relativePath.generic_string();
            const bool ignored = badRelative(relative) || isIgnoredPath(rules, relative, directory);
            if (directory) {
                if (ignored && !mayBeReincludedBelow(rules, relative)) {
                    it.disable_recursion_pending();
                } else if (static_cast<std::size_t>(it.depth()) >= maxDepth) {
                    it.disable_recursion_pending();
                    if (truncated) *truncated = true;
                }
            } else if (!ignored && it->is_regular_file(ec)) {
                if (ec) break;
                out.push_back(relative);
            }
        }
        it.increment(ec);
    }
    if (ec) setError(error, "Some project entries could not be listed: " + ec.message());
    std::sort(out.begin(), out.end());
    return out;
}
std::optional<std::string> FileService::readFile(const std::string& relativePath, std::string* error,
                                                   FileReadOptions options) const {
    if (rootFd_ < 0) { setError(error, "Open a project folder first."); return std::nullopt; }
    int fd = openRegularFile(rootFd_, relativePath, error);
    if (fd < 0) return std::nullopt;
    struct stat fileStat{};
    if (::fstat(fd, &fileStat) != 0) {
        const int e = errno;
        ::close(fd);
        setError(error, "Unable to inspect project file: " + std::string(std::strerror(e)));
        return std::nullopt;
    }
    if (fileStat.st_size < 0 || static_cast<std::uint64_t>(fileStat.st_size) > options.maxBytes) {
        ::close(fd);
        setError(error, "Project file exceeds the configured read limit (" +
                        std::to_string(options.maxBytes) + " bytes).");
        return std::nullopt;
    }
    std::string data;
    data.reserve(static_cast<std::size_t>(fileStat.st_size));
    char buffer[16384];
    while (true) {
        const ssize_t n = ::read(fd, buffer, sizeof(buffer));
        if (n > 0) {
            const auto count = static_cast<std::size_t>(n);
            if (count > options.maxBytes - data.size()) {
                ::close(fd);
                setError(error, "Project file grew beyond the configured read limit.");
                return std::nullopt;
            }
            if (!options.allowBinary && std::memchr(buffer, '\0', count) != nullptr) {
                ::close(fd);
                setError(error, "File appears to contain binary data; use an explicit text override to read it.");
                return std::nullopt;
            }
            data.append(buffer, count);
        } else if (n == 0) {
            break;
        } else if (errno != EINTR) {
            const int e = errno;
            ::close(fd);
            setError(error, "Project file read failed: " + std::string(std::strerror(e)));
            return std::nullopt;
        }
    }
    ::close(fd);
    return data;
}
bool FileService::writeFile(const std::string& relativePath, const std::string& contents, std::string* error) const {
    if (rootFd_ < 0) { setError(error, "Open a project folder first."); return false; }
    std::vector<std::string> parts;
    if (!componentsFor(relativePath, parts)) { setError(error, "Invalid project-relative file path."); return false; }
    int parent = openParent(rootFd_, parts, error);
    if (parent < 0) return false;
    struct stat destinationStat{};
    bool preserveMode = false;
    if (::fstatat(parent, parts.back().c_str(), &destinationStat, AT_SYMLINK_NOFOLLOW) == 0) {
        if (!S_ISREG(destinationStat.st_mode)) { ::close(parent); setError(error, "Destination exists and is not a regular, non-symlink file."); return false; }
        preserveMode = true;
    } else if (errno != ENOENT) {
        const int e = errno; ::close(parent); setError(error, "Unable to inspect destination: " + std::string(std::strerror(e))); return false;
    }
    static std::atomic<unsigned long long> serial{0};
    std::string tempName;
    int fd = -1;
    for (int attempt = 0; attempt < 32 && fd < 0; ++attempt) {
        tempName = ".syncflow-" + std::to_string(::getpid()) + "-" + std::to_string(serial.fetch_add(1));
        fd = ::openat(parent, tempName.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (fd < 0 && errno != EEXIST) break;
    }
    if (fd < 0) { const int e = errno; ::close(parent); setError(error, "Unable to create atomic temporary file: " + std::string(std::strerror(e))); return false; }
    bool ok = true;
    int savedErrno = 0;
    if (preserveMode && ::fchmod(fd, destinationStat.st_mode & 07777) != 0) { ok = false; savedErrno = errno; }
    std::size_t offset = 0;
    while (ok && offset < contents.size()) {
        ssize_t n = ::write(fd, contents.data() + offset, contents.size() - offset);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { ok = false; savedErrno = errno; break; }
        offset += static_cast<std::size_t>(n);
    }
    if (ok && ::fsync(fd) != 0) { ok = false; savedErrno = errno; }
    if (::close(fd) != 0 && ok) { ok = false; savedErrno = errno; }
    if (ok && ::renameat(parent, tempName.c_str(), parent, parts.back().c_str()) != 0) { ok = false; savedErrno = errno; }
    if (ok && ::fsync(parent) != 0) { ok = false; savedErrno = errno; }
    if (!ok) {
        ::unlinkat(parent, tempName.c_str(), 0);
        ::close(parent);
        setError(error, "Atomic file write failed: " + std::string(std::strerror(savedErrno)));
        return false;
    }
    ::close(parent);
    return true;
}
bool FileService::writeFileIfUnchanged(const std::string& relativePath, const std::string& contents,
                                       const std::string& expectedBase, bool expectedExists,
                                       std::string* error) const {
    constexpr std::size_t maxCompareBytes = 16 * 1024 * 1024;
    if (rootFd_ < 0) { setError(error, "Open a project folder first."); return false; }
    if (contents.size() > maxCompareBytes || expectedBase.size() > maxCompareBytes) {
        setError(error, "Proposal content exceeds the 16 MiB safety limit."); return false;
    }
    std::vector<std::string> parts;
    if (!componentsFor(relativePath, parts)) {
        setError(error, "Invalid project-relative file path."); return false;
    }
    int parent = openParent(rootFd_, parts, error);
    if (parent < 0) return false;

    struct stat baseStat{};
    bool preserveMode = false;
    if (expectedExists) {
        if (::fstatat(parent, parts.back().c_str(), &baseStat, AT_SYMLINK_NOFOLLOW) != 0) {
            const int e = errno; ::close(parent);
            setError(error, "Proposal is stale: target file no longer exists or cannot be inspected (" +
                            std::string(std::strerror(e)) + ").");
            return false;
        }
        if (!S_ISREG(baseStat.st_mode)) {
            ::close(parent); setError(error, "Proposal is stale: target is not a regular non-symlink file.");
            return false;
        }
        int baseFd = ::openat(parent, parts.back().c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
        if (baseFd < 0) {
            const int e = errno; ::close(parent);
            setError(error, "Proposal is stale: target cannot be safely opened (" +
                            std::string(std::strerror(e)) + ").");
            return false;
        }
        struct stat openedStat{};
        if (::fstat(baseFd, &openedStat) != 0 || !S_ISREG(openedStat.st_mode) ||
            openedStat.st_dev != baseStat.st_dev || openedStat.st_ino != baseStat.st_ino ||
            openedStat.st_size < 0 || static_cast<std::uint64_t>(openedStat.st_size) > maxCompareBytes) {
            ::close(baseFd); ::close(parent);
            setError(error, "Proposal is stale: target identity or size changed.");
            return false;
        }
        std::string current;
        current.reserve(static_cast<std::size_t>(openedStat.st_size));
        char buffer[16384];
        while (true) {
            const ssize_t n = ::read(baseFd, buffer, sizeof(buffer));
            if (n > 0) current.append(buffer, static_cast<std::size_t>(n));
            else if (n == 0) break;
            else if (errno != EINTR) {
                const int e = errno; ::close(baseFd); ::close(parent);
                setError(error, "Unable to verify proposal base content: " + std::string(std::strerror(e)));
                return false;
            }
            if (current.size() > maxCompareBytes) {
                ::close(baseFd); ::close(parent);
                setError(error, "Proposal is stale: target grew beyond the 16 MiB comparison limit.");
                return false;
            }
        }
        struct stat afterRead{};
        const bool stableRead = ::fstat(baseFd, &afterRead) == 0 &&
            afterRead.st_dev == openedStat.st_dev && afterRead.st_ino == openedStat.st_ino &&
            afterRead.st_size == openedStat.st_size &&
            afterRead.st_mtim.tv_sec == openedStat.st_mtim.tv_sec &&
            afterRead.st_mtim.tv_nsec == openedStat.st_mtim.tv_nsec &&
            afterRead.st_ctim.tv_sec == openedStat.st_ctim.tv_sec &&
            afterRead.st_ctim.tv_nsec == openedStat.st_ctim.tv_nsec;
        ::close(baseFd);
        if (!stableRead || current != expectedBase) {
            ::close(parent); setError(error, "Proposal is stale: target content changed after proposal creation.");
            return false;
        }
        baseStat = openedStat;
        preserveMode = true;
    } else {
        if (::fstatat(parent, parts.back().c_str(), &baseStat, AT_SYMLINK_NOFOLLOW) == 0) {
            ::close(parent); setError(error, "Proposal is stale: target file was created after proposal creation.");
            return false;
        }
        if (errno != ENOENT) {
            const int e = errno; ::close(parent);
            setError(error, "Unable to inspect new proposal target: " + std::string(std::strerror(e)));
            return false;
        }
    }

    static std::atomic<unsigned long long> serial{0};
    std::string tempName;
    int fd = -1;
    for (int attempt = 0; attempt < 32 && fd < 0; ++attempt) {
        tempName = ".syncflow-proposal-" + std::to_string(::getpid()) + "-" +
                   std::to_string(serial.fetch_add(1));
        fd = ::openat(parent, tempName.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (fd < 0 && errno != EEXIST) break;
    }
    if (fd < 0) {
        const int e = errno; ::close(parent);
        setError(error, "Unable to create proposal temporary file: " + std::string(std::strerror(e)));
        return false;
    }
    bool ok = true;
    int savedErrno = 0;
    if (preserveMode && ::fchmod(fd, baseStat.st_mode & 07777) != 0) { ok = false; savedErrno = errno; }
    std::size_t offset = 0;
    while (ok && offset < contents.size()) {
        const ssize_t n = ::write(fd, contents.data() + offset, contents.size() - offset);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { ok = false; savedErrno = errno; break; }
        offset += static_cast<std::size_t>(n);
    }
    if (ok && ::fsync(fd) != 0) { ok = false; savedErrno = errno; }
    if (::close(fd) != 0 && ok) { ok = false; savedErrno = errno; }
    if (!ok) {
        ::unlinkat(parent, tempName.c_str(), 0); ::close(parent);
        setError(error, "Proposal write preparation failed: " + std::string(std::strerror(savedErrno)));
        return false;
    }

    if (expectedExists) {
        struct stat currentStat{};
        if (::fstatat(parent, parts.back().c_str(), &currentStat, AT_SYMLINK_NOFOLLOW) != 0 ||
            !S_ISREG(currentStat.st_mode) || currentStat.st_dev != baseStat.st_dev ||
            currentStat.st_ino != baseStat.st_ino || currentStat.st_size != baseStat.st_size ||
            currentStat.st_mtim.tv_sec != baseStat.st_mtim.tv_sec ||
            currentStat.st_mtim.tv_nsec != baseStat.st_mtim.tv_nsec ||
            currentStat.st_ctim.tv_sec != baseStat.st_ctim.tv_sec ||
            currentStat.st_ctim.tv_nsec != baseStat.st_ctim.tv_nsec) {
            ::unlinkat(parent, tempName.c_str(), 0); ::close(parent);
            setError(error, "Proposal is stale: target changed during approval.");
            return false;
        }
        if (::renameat(parent, tempName.c_str(), parent, parts.back().c_str()) != 0) {
            const int e = errno; ::unlinkat(parent, tempName.c_str(), 0); ::close(parent);
            setError(error, "Atomic proposal replacement failed: " + std::string(std::strerror(e)));
            return false;
        }
    } else {
        if (::linkat(parent, tempName.c_str(), parent, parts.back().c_str(), 0) != 0) {
            const int e = errno; ::unlinkat(parent, tempName.c_str(), 0); ::close(parent);
            if (e == EEXIST) setError(error, "Proposal is stale: target file was created during approval.");
            else setError(error, "Atomic new-file proposal failed: " + std::string(std::strerror(e)));
            return false;
        }
        ::unlinkat(parent, tempName.c_str(), 0);
    }
    if (::fsync(parent) != 0) {
        const int e = errno; ::close(parent);
        setError(error, "Proposal saved but parent directory sync failed: " + std::string(std::strerror(e)));
        return false;
    }
    ::close(parent);
    return true;
}

}
