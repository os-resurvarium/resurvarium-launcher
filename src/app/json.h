// The few JSON pieces the launcher needs: reading a field by its key assumes the key is unique.
#pragma once
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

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

// {"type":<type>,"<key>":<text as a JSON string, null when empty>}: a server's body reaches the page as text, so no
// body can add fields (another "type") to the message.
inline std::string text_message(const std::string& type, const std::string& key, const std::string& text) {
    return "{\"type\":" + quote(type) + ",\"" + key + "\":" + (text.empty() ? std::string("null") : quote(text)) + "}";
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

// The index of the bracket that closes the '[' or '{' at `open`, or npos: nested ones are counted, strings skipped.
inline size_t closing(const std::string& text, size_t open) {
    int depth = 0;
    bool in_string = false;
    for (size_t index = open; index < text.size(); index++) {
        char character = text[index];
        if (in_string) {
            if (character == '\\') {
                index++;
            } else if (character == '"') {
                in_string = false;
            }
        } else if (character == '"') {
            in_string = true;
        } else if (character == '[' || character == '{') {
            depth++;
        } else if (character == ']' || character == '}') {
            depth--;
            if (depth == 0) {
                return index;
            }
        }
    }
    return std::string::npos;
}

// The array or object of `key` with its brackets, or empty when the key holds none.
inline std::string nested_field(const std::string& text, const std::string& key) {
    size_t at = value_at(text, key);
    if (at == std::string::npos || (text[at] != '[' && text[at] != '{')) {
        return "";
    }
    size_t end = closing(text, at);
    return end == std::string::npos ? "" : text.substr(at, end - at + 1);
}

// The objects directly inside an array's text, each with its braces.
inline std::vector<std::string> objects(const std::string& array) {
    std::vector<std::string> found;
    size_t at = array.find('{');
    while (at != std::string::npos) {
        size_t end = closing(array, at);
        if (end == std::string::npos) {
            break;
        }
        found.push_back(array.substr(at, end - at + 1));
        at = array.find('{', end + 1);
    }
    return found;
}

// The whole numbers of `key`'s array: [65002,65004]. Anything else in it ends the list.
inline std::vector<long long> int_list(const std::string& text, const std::string& key) {
    std::vector<long long> numbers;
    std::string array = nested_field(text, key);
    size_t at = array.empty() || array[0] != '[' ? std::string::npos : 1;
    while (at != std::string::npos && at < array.size()) {
        at = array.find_first_not_of(" \t\r\n,", at);
        if (at == std::string::npos || array[at] < '0' || array[at] > '9') {
            break;
        }
        numbers.push_back(strtoll(array.c_str() + at, nullptr, 10));
        at = array.find_first_not_of("0123456789", at);
    }
    return numbers;
}

}  // namespace json
