#include "syncflow/core/file_service.hpp"
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <sys/stat.h>
#include <unistd.h>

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
}
FileService::FileService(fs::path root) { if (!root.empty()) setWorkspaceRoot(root); }
bool FileService::setWorkspaceRoot(const fs::path& path, std::string* error) {
    std::error_code ec;
    auto canonical = fs::canonical(path, ec);
    if (ec || !fs::is_directory(canonical, ec)) { setError(error, "Project root must be an existing directory."); return false; }
    root_ = std::move(canonical);
    return true;
}
fs::path FileService::workspaceRoot() const { return root_; }
bool FileService::pathIsAllowed(const std::string& relativePath, bool mustExist,
                                fs::path* resolved, std::string* error) const {
    if (root_.empty()) { setError(error, "Open a project folder first."); return false; }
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
    if (root_.empty()) { setError(error, "Open a project folder first."); return out; }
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
    fs::path path;
    if (!pathIsAllowed(relativePath, true, &path, error)) return std::nullopt;
    std::ifstream in(path, std::ios::binary);
    if (!in) { setError(error, "Unable to open file: " + std::string(std::strerror(errno))); return std::nullopt; }
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}
bool FileService::writeFile(const std::string& relativePath, const std::string& contents, std::string* error) const {
    fs::path path;
    if (!pathIsAllowed(relativePath, false, &path, error)) return false;
    // Preserve existing regular-file permissions across atomic replacement.
    // New files intentionally retain mkstemp's private 0600 mode.
    struct stat destinationStat{};
    const bool preserveMode = (::lstat(path.c_str(), &destinationStat) == 0 &&
                               S_ISREG(destinationStat.st_mode));
    const mode_t destinationMode = destinationStat.st_mode & 07777;
    std::string temp = (path.parent_path() / ("." + path.filename().string() + ".syncflow-XXXXXX")).string();
    std::vector<char> name(temp.begin(), temp.end()); name.push_back('\0');
    int fd = ::mkstemp(name.data());
    if (fd < 0) { setError(error, "Unable to create temporary file: " + std::string(std::strerror(errno))); return false; }
    bool ok = true;
    int savedErrno = 0;
    if (preserveMode && ::fchmod(fd, destinationMode) != 0) {
        ok = false;
        savedErrno = errno;
    }
    size_t offset = 0;
    while (ok && offset < contents.size()) {
        ssize_t n = ::write(fd, contents.data() + offset, contents.size() - offset);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            ok = false;
            savedErrno = errno;
            break;
        }
        offset += static_cast<size_t>(n);
    }
    if (ok && ::fsync(fd) != 0) {
        ok = false;
        savedErrno = errno;
    }
    ::close(fd);
    if (ok && ::rename(name.data(), path.c_str()) != 0) {
        ok = false;
        savedErrno = errno;
    }
    if (!ok) { ::unlink(name.data()); setError(error, "Atomic file write failed: " + std::string(std::strerror(savedErrno))); return false; }
    return true;
}
}
