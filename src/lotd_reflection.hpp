#pragma once
#include <windows.h>
#include <cwchar>
#include <cmath>
#include <cstring>
#include <string>
// Property offsets are read from this build's UProperty metadata, rather than
// assuming offsets in script subclasses. UProperty::ExportText uses +0x48.
namespace lotd_reflection {
using NameFn = void *(__thiscall *)(unsigned *, const wchar_t *, int);
using FieldFn = void *(__thiscall *)(void *, unsigned, int);
using IsAFn = int(__thiscall *)(void *, void *);
using StaticFn = void *(*)();
inline void *Property(void *object, const wchar_t *name, const char *type) {
    if (!object)
        return nullptr;
    HMODULE core = GetModuleHandleW(L"Core.dll");
    // The same inherited-field iterator used by execGetPropertyText in this
    // fingerprinted Core. FindObjectField's state/function hash omits properties.
    using ClassFn = void *(__thiscall *)(void *);
    using FindFn = void *(__cdecl *)(void *, const wchar_t *);
    static auto getClass =
        reinterpret_cast<ClassFn>(GetProcAddress(core, "?GetClass@UObject@@QBEPAVUClass@@XZ"));
    auto entry = reinterpret_cast<unsigned char *>(core) + 0x12ee;
    const unsigned char expected[] = {0xe9, 0x2d, 0xf8, 0x03, 0x00};
    if (std::memcmp(entry, expected, 5))
        return nullptr;
    auto find = reinterpret_cast<FindFn>(entry);
    static auto isa = reinterpret_cast<IsAFn>(GetProcAddress(core, "?IsA@UObject@@QBEHPAVUClass@@@Z"));
    auto cls = reinterpret_cast<StaticFn>(GetProcAddress(core, type));
    if (!getClass || !isa || !cls)
        return nullptr;
    void *p = find(getClass(object), name);
    return p && isa(p, cls()) ? p : nullptr;
}
inline void *Address(void *object, void *property) {
    if (!property)
        return nullptr;
    int offset = *reinterpret_cast<int *>(static_cast<unsigned char *>(property) + 0x48);
    return offset >= 0x28 && offset < 65536 ? static_cast<unsigned char *>(object) + offset : nullptr;
}
inline bool Boolean(void *object, const wchar_t *name, bool &value) {
    void *p = Property(object, name, "?StaticClass@UBoolProperty@@SAPAVUClass@@XZ");
    if (!p)
        return false;
    auto address = Address(object, p);
    if (!address)
        return false;
    // UBoolProperty::ExportTextItem in the fingerprinted Core reads +0x6c.
    unsigned mask = *reinterpret_cast<unsigned *>(static_cast<unsigned char *>(p) + 0x6c);
    if (!mask || (mask & (mask - 1)))
        return false;
    value = (*static_cast<unsigned *>(address) & mask) != 0;
    return true;
}
inline float *Float(void *object, const wchar_t *name) {
    return static_cast<float *>(
        Address(object, Property(object, name, "?StaticClass@UFloatProperty@@SAPAVUClass@@XZ")));
}
inline int *Integer(void *object, const wchar_t *name) {
    return static_cast<int *>(
        Address(object, Property(object, name, "?StaticClass@UIntProperty@@SAPAVUClass@@XZ")));
}
inline void *Object(void *object, const wchar_t *name) {
    auto p = Address(object, Property(object, name, "?StaticClass@UObjectProperty@@SAPAVUClass@@XZ"));
    return p ? *static_cast<void **>(p) : nullptr;
}
inline bool SetObject(void *object, const wchar_t *name, void *value) {
    auto p = Address(object, Property(object, name, "?StaticClass@UObjectProperty@@SAPAVUClass@@XZ"));
    if (!p)
        return false;
    *static_cast<void **>(p) = value;
    return true;
}
struct StringValue {
    wchar_t *text;
    int count, capacity;
};
inline std::wstring String(void *object, const wchar_t *name) {
    auto p = static_cast<StringValue *>(
        Address(object, Property(object, name, "?StaticClass@UStrProperty@@SAPAVUClass@@XZ")));
    if (!p || !p->text || p->count < 1 || p->count > 256 || p->capacity < p->count)
        return {};
    return std::wstring(p->text, p->count - (p->text[p->count - 1] == 0 ? 1 : 0));
}
inline void *Function(void *object, const wchar_t *name) {
    if (!object)
        return nullptr;
    HMODULE core = GetModuleHandleW(L"Core.dll");
    if (!core)
        return nullptr;
    using FindFn = void *(__thiscall *)(void *, unsigned, int);
    static auto make = reinterpret_cast<NameFn>(GetProcAddress(core, "??0FName@@QAE@PBGW4EFindName@@@Z"));
    static auto find =
        reinterpret_cast<FindFn>(GetProcAddress(core, "?FindFunction@UObject@@QAEPAVUFunction@@VFName@@H@Z"));
    unsigned id = 0;
    if (!make || !find)
        return nullptr;
    make(&id, name, 0);
    return id ? find(object, id, 0) : nullptr;
}
inline bool Invoke(void *object, const wchar_t *name, void *parameters) {
    void *fn = Function(object, name);
    if (!fn)
        return false;
    using Event = void(__thiscall *)(void *, void *, void *, void *);
    static auto event = reinterpret_cast<Event>(
        GetProcAddress(GetModuleHandleW(L"Core.dll"), "?ProcessEvent@UObject@@UAEXPAVUFunction@@PAX1@Z"));
    if (!event)
        return false;
    event(object, fn, parameters, nullptr);
    return true;
}
} // namespace lotd_reflection
