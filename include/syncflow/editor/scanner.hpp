#pragma once
#include <cstddef>
#include <string>
#include <unordered_map>
#include <vector>

namespace syncflow::editor {
struct Token {
    std::size_t start = 0, end = 0;
    int line = 1;
    std::string type, language;
};
struct Fold {
    std::size_t start = 0, end = 0;
    int startLine = 1, endLine = 1, depth = 0;
    std::string kind, label, id;
};
struct Symbol {
    std::string name, kind, language, file;
    std::size_t start = 0;
    int line = 1;
};
struct ScanResult {
    std::vector<Token> tokens;
    std::vector<Fold> folds;
    std::vector<Symbol> symbols;
    std::vector<std::size_t> lineStarts{0};
    std::unordered_map<std::size_t, std::size_t> matchingPairs;
    std::unordered_map<std::string, std::vector<std::string>> searchables;
    std::vector<std::string> diagnostics;
    int lineCount = 1;
};
class Scanner {
public:
    static std::string normalizeLanguage(std::string language);
    static ScanResult scan(const std::string& source, const std::string& language);
};
}
