#include "MappingConfig.h"

#include "Config.h" // homeDirectory()

#include <cctype>
#include <fstream>
#include <sstream>

namespace {

// Minimal recursive-descent parser for exactly the restricted grammar this
// file format needs: an object whose values are either strings or one more
// level of string-valued objects. Not a general JSON parser.
class JsonReader {
public:
    explicit JsonReader(const std::string& text) : text_(text) {}

    bool parseTopLevel(MappingConfig& out) {
        skipWs();
        if (!expect('{')) return false;
        skipWs();
        if (peek() == '}') { pos_++; return true; }

        for (;;) {
            skipWs();
            std::string key;
            if (!parseString(key)) return false;
            skipWs();
            if (!expect(':')) return false;
            skipWs();

            std::unordered_map<std::string, std::string>* target = nullptr;
            if (key == "bashToPowerShell") target = &out.bashToPowerShell;
            else if (key == "powerShellToBash") target = &out.powerShellToBash;

            if (!parseStringObject(target)) return false;

            skipWs();
            if (peek() == ',') { pos_++; continue; }
            if (peek() == '}') { pos_++; break; }
            return false;
        }
        return true;
    }

private:
    const std::string& text_;
    size_t pos_ = 0;

    char peek() const { return pos_ < text_.size() ? text_[pos_] : '\0'; }
    bool expect(char c) {
        if (peek() != c) return false;
        ++pos_;
        return true;
    }
    void skipWs() {
        while (pos_ < text_.size() && std::isspace(static_cast<unsigned char>(text_[pos_]))) ++pos_;
    }

    bool parseString(std::string& out) {
        if (!expect('"')) return false;
        out.clear();
        while (pos_ < text_.size() && text_[pos_] != '"') {
            char c = text_[pos_++];
            if (c == '\\' && pos_ < text_.size()) {
                char esc = text_[pos_++];
                out += (esc == 'n') ? '\n' : (esc == 't') ? '\t' : esc;
            } else {
                out += c;
            }
        }
        return expect('"');
    }

    // Parses a `{ "k": "v", ... }` object of string->string entries into
    // `target` (may be nullptr to just validate/skip an unrecognized key).
    bool parseStringObject(std::unordered_map<std::string, std::string>* target) {
        if (!expect('{')) return false;
        skipWs();
        if (peek() == '}') { pos_++; return true; }

        for (;;) {
            skipWs();
            std::string key, value;
            if (!parseString(key)) return false;
            skipWs();
            if (!expect(':')) return false;
            skipWs();
            if (!parseString(value)) return false;
            if (target) (*target)[key] = value;

            skipWs();
            if (peek() == ',') { pos_++; continue; }
            if (peek() == '}') { pos_++; break; }
            return false;
        }
        return true;
    }
};

void mergeInto(MappingConfig& base, const MappingConfig& overlay) {
    for (const auto& [k, v] : overlay.bashToPowerShell) base.bashToPowerShell[k] = v;
    for (const auto& [k, v] : overlay.powerShellToBash) base.powerShellToBash[k] = v;
}

} // namespace

bool parseMappingFile(const std::string& path, MappingConfig& out) {
    std::ifstream file(path);
    if (!file) return false;

    std::ostringstream buffer;
    buffer << file.rdbuf();
    std::string content = buffer.str(); // named lvalue: JsonReader only keeps a reference to this

    MappingConfig parsed;
    JsonReader reader(content);
    if (!reader.parseTopLevel(parsed)) return false;

    out = std::move(parsed);
    return true;
}

MappingConfig loadMappingConfig() {
    MappingConfig merged;

    MappingConfig sideFile;
    if (parseMappingFile("polyshell_mappings.json", sideFile)) mergeInto(merged, sideFile);

    std::string home = homeDirectory();
    if (!home.empty()) {
        MappingConfig userFile;
        if (parseMappingFile(home + "/.polyshell_mappings.json", userFile)) mergeInto(merged, userFile);
    }

    return merged;
}
