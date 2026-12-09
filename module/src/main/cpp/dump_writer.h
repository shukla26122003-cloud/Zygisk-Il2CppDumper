// Text output, kept free of il2cpp calls so it can be tested on a desktop.
// dump.cs: same layout as Perfare's runtime dumper (what OffsetUpdater reads as a "runtime" dump),
//          plus the file offset in the RVA line: "// RVA: 0x.. Offset: 0x.. VA: 0x..".
// script.json: same keys as the runtime script_1.json (ScriptMethod with Address/Rva/Offset/Name/Signature/TypeName)
//          plus TypeInfoPointers (Address/Name/Type/DotNetType) like Il2CppInspector's script.json.
#ifndef ZYGISK_IL2CPPDUMPER_DUMP_WRITER_H
#define ZYGISK_IL2CPPDUMPER_DUMP_WRITER_H

#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

namespace dw {

constexpr uint64_t kNoAddr = UINT64_MAX;

struct Field {
    std::string mods;      // "public static readonly "
    std::string type;      // class name as il2cpp_class_get_name gives it
    std::string name;
    uint64_t offset = 0;   // il2cpp_field_get_offset as unsigned (thread-static prints ffffffffffffffff)
    bool has_value = false;
    uint64_t value = 0;    // enum constant
};

struct Param {
    std::string prefix;    // "ref ", "out ", "in ", "[In] ", "[Out] " or ""
    std::string type;
    std::string name;
};

struct Method {
    uint64_t rva = kNoAddr, va = kNoAddr, offset = kNoAddr;
    std::string mods;
    bool ret_byref = false;
    std::string ret;
    std::string name;
    std::vector<Param> params;
};

struct Property {
    std::string mods, type, name;
    bool get = false, set = false, known = true;
};

struct Class {
    std::string dll, ns, name;
    std::string header;    // "[Serializable]\npublic sealed class Foo : Bar, IBaz"
    std::vector<Field> fields;
    std::vector<Property> props;
    std::vector<Method> methods;
};

std::string hex(uint64_t v);                       // lower-case, no prefix
std::string json_escape(const std::string &s);
std::string type_name(const Class &c);             // "COW.GameFacade" / "PlaneReflection"
std::string signature(const Method &m);            // "void .ctor()" style: "Boolean Bar(Int32 a, String b)"

void write_images(FILE *f, const std::vector<std::string> &images);
void write_class(FILE *f, const Class &c);

// script.json, written as a stream: begin, any number of methods, any number of TypeInfo pointers, end.
class ScriptWriter {
public:
    explicit ScriptWriter(FILE *f, const char *arch);
    void method(const Class &c, const Method &m);
    void begin_typeinfo();
    void typeinfo(uint64_t address, const std::string &dotnet_type);
    void end(const std::string &extra_json_fields);  // e.g. "\"Generator\": \"x\""
    uint64_t methods() const { return methods_; }

private:
    FILE *f_;
    uint64_t methods_ = 0, typeinfos_ = 0;
    bool in_typeinfo_ = false;
};

}  // namespace dw

#endif
