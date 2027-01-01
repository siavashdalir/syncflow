#include "syncflow/core/file_service.hpp"
#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstring>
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
    if (value.empty() || value.find('\\0') != std::string::npos) return true;
    fs::path p(value);
    if (p.is_absolute() || p.has_root_name()) return true;
    for (const auto& part : p) if (part == "..") return true;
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
std::vector<std::string> FileService::listFiles(std::string* error) const {
    std::vector<std::string> out;
    if (root_.empty() || rootFd_ < 0) { setError(error, "Open a project folder first."); return out; }
    std::error_code ec;
    fs::recursive_directory_iterator it(root_, fs::directory_options::skip_permission_denied, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
        const auto name = it->path().filename().string();
        if (it->is_directory(ec) && (name == ".git" || name == "build" || name == ".syncflow" || name == "node_modules")) {
            it.disable_recursion_pending(); continue;
        }
        if (it->is_symlink(ec)) { if (it->is_directory(ec)) it.disable_recursion_pending(); continue; }
        if (!it->is_regular_file(ec)) continue;
        auto rel = fs::relative(it->path(), root_, ec);
        if (!ec && !badRelative(rel.generic_string())) out.push_back(rel.generic_string());
    }
    if (ec) setError(error, "Some project entries could not be listed: " + ec.message());
    std::sort(out.begin(), out.end());
    return out;
}
std::optional<std::string> FileService::readFile(const std::string& relativePath, std::string* error) const {
    if (rootFd_ < 0) { setError(error, "Open a project folder first."); return std::nullopt; }
    int fd = openRegularFile(rootFd_, relativePath, error);
    if (fd < 0) return std::nullopt;
    std::string data;
    char buffer[16384];
    while (true) {
        ssize_t n = ::read(fd, buffer, sizeof(buffer));
        if (n > 0) data.append(buffer, static_cast<std::size_t>(n));
        else if (n == 0) break;
        else if (errno != EINTR) { const int e = errno; ::close(fd); setError(error, "Project file read failed: " + std::string(std::strerror(e))); return std::nullopt; }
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
}
