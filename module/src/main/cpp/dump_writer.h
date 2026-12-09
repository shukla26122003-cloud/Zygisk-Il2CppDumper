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

// script.json, written as a stream: the constructor opens ScriptMethod; section() closes the current array and opens
// the next ("TypeInfoPointers", "ScriptString", "ScriptMetadataMethod"); end() closes everything.
class ScriptWriter {
public:
    explicit ScriptWriter(FILE *f, const char *arch);
    void method(const Class &c, const Method &m);
    void section(const char *name);
    void begin_typeinfo() { section("TypeInfoPointers"); }
    void typeinfo(uint64_t address, const std::string &dotnet_type);
    void string(uint64_t address, const std::string &value);                 // section ScriptString
    void metadata_method(uint64_t address, const std::string &name, uint64_t method_rva);   // ScriptMetadataMethod
    void end(const std::string &extra_json_fields);  // e.g. "\"Generator\": \"x\""
    uint64_t methods() const { return methods_; }

private:
    void sep();
    FILE *f_;
    uint64_t methods_ = 0, typeinfos_ = 0, strings_ = 0, mmethods_ = 0, in_section_ = 0;
};

// ---- C header with struct layouts (instance fields incl. inherited, statics), for IDA / Ghidra / ReClass
struct HField {
    std::string ctype;     // "int32_t", "void*", "uint8_t" (+ array_len for value types)
    std::string name;
    std::string comment;   // C# type name
    uint64_t offset = 0;
    uint64_t size = 0;
    uint64_t array_len = 0;   // > 0: "ctype name[array_len]"
};

struct HStruct {
    std::string cname;     // unique C identifier
    std::string comment;   // "COW.GamePlay.Player (class), instance size 0x2480"
    uint64_t size = 0;     // 0: unknown, no tail padding
    std::vector<HField> fields;   // any order; sorted and padded when written
};

std::string c_ident(const std::string &s);   // anything else than [A-Za-z0-9_] -> '_'
void write_header_start(FILE *f);
void write_struct(FILE *f, const HStruct &s);   // overlapping fields (unions, explicit layout) become comments

}  // namespace dw

#endif
