// The game's bridge to its Scaleform movies, exported by vostok_scaleform.dll as member functions with `this` first.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace runtime::flash {

// The game's flash_value size, so an array of these has the game's layout.
struct alignas(16) Value {
    uint8_t storage[0x30];
};
static_assert(sizeof(Value) == 0x30, "flash_value size");

struct Functions {
    void (*construct)(Value*) = nullptr;
    void (*destroy)(Value*) = nullptr;
    void (*set_string)(Value*, const char*) = nullptr;
    bool (*is_undefined)(const Value*) = nullptr;
    bool (*is_object)(const Value*) = nullptr;
    void (*set_boolean)(Value*, bool) = nullptr;
    bool (*invoke_self)(Value*, Value* arguments, unsigned count) = nullptr;
    void (*get_member)(const Value*, const char* name, Value* out) = nullptr;
    const char* (*get_string)(const Value*) = nullptr;
    void (*set_member)(Value*, const char* name, Value* value) = nullptr;
    void (*get_variable)(void* movie, Value* out, const char* path) = nullptr;
    bool (*invoke)(void* movie, const char* path, Value* result, const Value* arguments, unsigned count) = nullptr;
    const char* (*get_file_url)(void* movie) = nullptr;
    // optional: checked before each use
    bool (*get_bool)(const Value*) = nullptr;
    unsigned (*get_uint)(const Value*) = nullptr;
    void (*set_uint)(Value*, unsigned) = nullptr;
    float (*get_number)(const Value*) = nullptr;
    void (*set_number)(Value*, float) = nullptr;
    int (*get_int)(const Value*) = nullptr;
    void (*set_int)(Value*, int) = nullptr;
    unsigned (*array_size)(const Value*) = nullptr;
    void (*get_element)(const Value*, unsigned, Value*) = nullptr;
    void (*create_object)(void* movie, Value* out) = nullptr;
    void (*push_back)(Value* array, Value* element) = nullptr;
};

extern Functions api;

// True when every function above the optional ones is there.
bool resolve();

// The helpers below assume resolve() succeeded.
bool defined(void* movie, const char* path);
std::string read_string(void* movie, const char* path);

bool call_with_strings(void* movie, const char* path, const std::vector<std::string>& texts);

// Class paths do not resolve through GetVariable, so the class comes from getDefinition. `boolean` 0 / 1 adds a
// Boolean after the strings.
bool call_static(void* movie, const char* class_name, const char* method, const std::vector<std::string>& texts,
                 int boolean = -1);

std::string read_static(void* movie, const char* class_name, const char* field);

void set_text(void* movie, const char* path, const char* member, const std::string& text);

}  // namespace runtime::flash
