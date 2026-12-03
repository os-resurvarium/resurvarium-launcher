#include "bridge.h"

#include <windows.h>

#include "../core/log.h"

namespace runtime::flash {

Functions api;

namespace {

template <typename Function>
void find(HMODULE module, Function& function, const char* export_name) {
    function = (Function)GetProcAddress(module, export_name);
}

}  // namespace

bool resolve() {
    HMODULE module = GetModuleHandleW(L"vostok_scaleform.dll");
    if (!module) {
        return false;
    }
    find(module, api.construct, "??0flash_value@survarium@@QEAA@XZ");
    find(module, api.destroy, "??1flash_value@survarium@@QEAA@XZ");
    find(module, api.set_string, "?SetString@flash_value@survarium@@QEAAXPEBD@Z");
    find(module, api.is_undefined, "?IsUndefined@flash_value@survarium@@QEBA_NXZ");
    find(module, api.is_object, "?IsObject@flash_value@survarium@@QEBA_NXZ");
    find(module, api.set_boolean, "?SetBoolean@flash_value@survarium@@QEAAX_N@Z");
    find(module, api.invoke_self, "?InvokeSelf@flash_value@survarium@@QEAA_NPEAU12@I@Z");
    find(module, api.get_member, "?GetMember@flash_value@survarium@@QEBAXPEBDPEAU12@@Z");
    find(module, api.get_string, "?GetString@flash_value@survarium@@QEBAPEBDXZ");
    find(module, api.set_member, "?SetMember@flash_value@survarium@@QEAAXPEBDAEAU12@@Z");
    find(module, api.get_variable, "?GetVariable@flash_movie@survarium@@QEAAXPEAUflash_value@2@PEBD@Z");
    find(module, api.invoke, "?Invoke@flash_movie@survarium@@QEAA_NPEBDPEAUflash_value@2@PEBU32@I@Z");
    find(module, api.get_file_url, "?GetFileURL@flash_movie@survarium@@QEAAPEBDXZ");
    find(module, api.get_bool, "?GetBool@flash_value@survarium@@QEBA_NXZ");
    find(module, api.get_uint, "?GetUInt@flash_value@survarium@@QEBAIXZ");
    find(module, api.set_uint, "?SetUInt@flash_value@survarium@@QEAAXI@Z");
    find(module, api.get_number, "?GetNumber@flash_value@survarium@@QEBAMXZ");
    find(module, api.set_number, "?SetNumber@flash_value@survarium@@QEAAXM@Z");
    find(module, api.get_int, "?GetInt@flash_value@survarium@@QEBAHXZ");
    find(module, api.set_int, "?SetInt@flash_value@survarium@@QEAAXH@Z");
    find(module, api.array_size, "?GetArraySize@flash_value@survarium@@QEBAIXZ");
    find(module, api.get_element, "?GetElement@flash_value@survarium@@QEBAXIPEAU12@@Z");
    find(module, api.create_object, "?CreateObject@flash_movie@survarium@@QEAAXPEAUflash_value@2@@Z");
    find(module, api.push_back, "?PushBack@flash_value@survarium@@QEAAXAEAU12@@Z");
    return api.construct && api.destroy && api.set_string && api.is_undefined && api.is_object && api.set_boolean &&
           api.invoke_self && api.get_member && api.get_string && api.set_member && api.get_variable && api.invoke &&
           api.get_file_url;
}

bool defined(void* movie, const char* path) {
    Value value;
    api.construct(&value);
    api.get_variable(movie, &value, path);
    bool is_defined = !api.is_undefined(&value);
    api.destroy(&value);
    return is_defined;
}

std::string read_string(void* movie, const char* path) {
    Value value;
    api.construct(&value);
    api.get_variable(movie, &value, path);
    const char* text = api.is_undefined(&value) ? nullptr : api.get_string(&value);
    std::string out = text ? text : "(undefined)";
    api.destroy(&value);
    return out;
}

bool call_with_strings(void* movie, const char* path, const std::vector<std::string>& texts) {
    std::vector<Value> arguments(texts.size());
    for (size_t index = 0; index < texts.size(); index++) {
        api.construct(&arguments[index]);
        api.set_string(&arguments[index], texts[index].c_str());
    }
    Value function;
    api.construct(&function);
    api.get_variable(movie, &function, path);
    bool called = false;
    if (!api.is_undefined(&function)) {
        called = api.invoke_self(&function, arguments.data(), (unsigned)arguments.size());
        log::line("call %s through GetVariable + InvokeSelf: %s", path, called ? "ok" : "FAILED");
    } else {
        Value result;
        api.construct(&result);
        called = api.invoke(movie, path, &result, arguments.data(), (unsigned)arguments.size());
        log::line("call %s through Invoke (GetVariable undefined): %s", path, called ? "ok" : "FAILED");
        api.destroy(&result);
    }
    api.destroy(&function);
    for (Value& argument : arguments) {
        api.destroy(&argument);
    }
    return called;
}

bool call_static(void* movie, const char* class_name, const char* method, const std::vector<std::string>& texts,
                 int boolean) {
    Value name;
    api.construct(&name);
    api.set_string(&name, class_name);
    Value class_value;
    api.construct(&class_value);
    // a class not defined yet comes back as null
    bool found = api.invoke(movie, "root.loaderInfo.applicationDomain.getDefinition", &class_value, &name, 1) &&
                 api.is_object(&class_value);
    bool called = false;
    if (found) {
        std::vector<Value> arguments(texts.size() + (boolean >= 0 ? 1 : 0));
        for (size_t index = 0; index < arguments.size(); index++) {
            api.construct(&arguments[index]);
            if (index < texts.size()) {
                api.set_string(&arguments[index], texts[index].c_str());
            } else {
                api.set_boolean(&arguments[index], boolean == 1);
            }
        }
        Value function;
        api.construct(&function);
        api.get_member(&class_value, method, &function);
        called = !api.is_undefined(&function) &&
                 api.invoke_self(&function, arguments.data(), (unsigned)arguments.size());
        api.destroy(&function);
        for (Value& argument : arguments) {
            api.destroy(&argument);
        }
    }
    log::line("call %s.%s: class %s, call %s", class_name, method, found ? "found" : "NOT FOUND",
              called ? "ok" : "FAILED");
    api.destroy(&class_value);
    api.destroy(&name);
    return called;
}

std::string read_static(void* movie, const char* class_name, const char* field) {
    Value name;
    api.construct(&name);
    api.set_string(&name, class_name);
    Value class_value;
    api.construct(&class_value);
    std::string out;
    if (api.invoke(movie, "root.loaderInfo.applicationDomain.getDefinition", &class_value, &name, 1) &&
        api.is_object(&class_value)) {
        Value value;
        api.construct(&value);
        api.get_member(&class_value, field, &value);
        const char* text = api.is_undefined(&value) ? nullptr : api.get_string(&value);
        out = text ? text : "";
        api.destroy(&value);
    }
    api.destroy(&class_value);
    api.destroy(&name);
    return out;
}

void set_text(void* movie, const char* path, const char* member, const std::string& text) {
    Value field;
    api.construct(&field);
    api.get_variable(movie, &field, path);
    if (api.is_object(&field)) {
        Value value;
        api.construct(&value);
        api.set_string(&value, text.c_str());
        api.set_member(&field, member, &value);
        api.destroy(&value);
    }
    api.destroy(&field);
}

}  // namespace runtime::flash
