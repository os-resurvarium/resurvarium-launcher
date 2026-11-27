// The few JSON pieces the launcher needs: reading a field by its key assumes the key is unique.
#pragma once
#include <cstdio>
#include <cstdlib>
#include <string>

namespace json {

inline std::string quote(const std::string& text) {
    std::string out = "\"";
    for (unsigned char character : text) {
        if (character == '"' || character == '\\') {
            out += '\\';
            out += (char)character;
        } else if (character < 0x20) {
            char escaped[8];
            snprintf(escaped, sizeof(escaped), "\\u%04x", character);
            out += escaped;
        } else {
            out += (char)character;
        }
    }
    return out + "\"";
}

inline size_t value_at(const std::string& text, const std::string& key) {
    size_t at = text.find("\"" + key + "\"");
    if (at == std::string::npos) {
        return at;
    }
    at = text.find(':', at + key.size() + 2);
    if (at == std::string::npos) {
        return at;
    }
    return text.find_first_not_of(" \t\r\n", at + 1);
}

// Decodes simple escapes and \uXXXX below 0x80 only.
inline std::string string_field(const std::string& text, const std::string& key, const std::string& fallback = "") {
    size_t at = value_at(text, key);
    if (at == std::string::npos || text[at] != '"') {
        return fallback;
    }
    std::string out;
    for (size_t index = at + 1; index < text.size(); index++) {
        char character = text[index];
        if (character == '"') {
            return out;
        }
        if (character != '\\' || index + 1 >= text.size()) {
            out += character;
            continue;
        }
        char next = text[++index];
        if (next == 'n') {
            out += '\n';
        } else if (next == 't') {
            out += '\t';
        } else if (next == 'u' && index + 4 < text.size()) {
            int code = (int)strtol(text.substr(index + 1, 4).c_str(), nullptr, 16);  // no throw on bad input
            out += code < 0x80 ? (char)code : '?';
            index += 4;
        } else {
            out += next;
        }
    }
    return fallback;
}

inline long long int_field(const std::string& text, const std::string& key, long long fallback) {
    size_t at = value_at(text, key);
    if (at == std::string::npos || (text[at] != '-' && (text[at] < '0' || text[at] > '9'))) {
        return fallback;
    }
    return strtoll(text.c_str() + at, nullptr, 10);
}

inline bool bool_field(const std::string& text, const std::string& key, bool fallback) {
    size_t at = value_at(text, key);
    if (at == std::string::npos) {
        return fallback;
    }
    return text.compare(at, 4, "true") == 0 ? true : text.compare(at, 5, "false") == 0 ? false : fallback;
}

}  // namespace json
