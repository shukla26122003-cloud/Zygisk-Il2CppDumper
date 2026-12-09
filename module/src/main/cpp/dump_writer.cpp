#include "dump_writer.h"

#include <algorithm>
#include <cinttypes>

namespace dw {

std::string hex(uint64_t v) {
    char b[24];
    snprintf(b, sizeof b, "%" PRIx64, v);
    return b;
}

std::string json_escape(const std::string &s) {
    std::string o;
    o.reserve(s.size() + 8);
    for (unsigned char ch : s) {
        switch (ch) {
            case '"': o += "\\\""; break;
            case '\\': o += "\\\\"; break;
            case '\n': o += "\\n"; break;
            case '\r': o += "\\r"; break;
            case '\t': o += "\\t"; break;
            default:
                if (ch < 0x20) {
                    char b[8];
                    snprintf(b, sizeof b, "\\u%04x", ch);
                    o += b;
                } else {
                    o += (char) ch;   // UTF-8 passes through unchanged
                }
        }
    }
    return o;
}

std::string type_name(const Class &c) {
    return c.ns.empty() ? c.name : c.ns + "." + c.name;
}

std::string signature(const Method &m) {
    std::string s = (m.ret_byref ? "ref " : "") + m.ret + " " + m.name + "(";
    for (size_t i = 0; i < m.params.size(); i++) {
        if (i) s += ", ";
        s += m.params[i].prefix + m.params[i].type + " " + m.params[i].name;
    }
    return s + ")";
}

void write_images(FILE *f, const std::vector<std::string> &images) {
    for (size_t i = 0; i < images.size(); i++) fprintf(f, "// Image %zu: %s\n", i, images[i].c_str());
}

void write_class(FILE *f, const Class &c) {
    fprintf(f, "\n// Dll : %s\n// Namespace: %s\n%s\n{", c.dll.c_str(), c.ns.c_str(), c.header.c_str());
    fputs("\n\t// Fields\n", f);
    for (const auto &x : c.fields) {
        fprintf(f, "\t%s%s %s", x.mods.c_str(), x.type.c_str(), x.name.c_str());
        if (x.has_value) fprintf(f, " = %" PRIu64, x.value);
        fprintf(f, "; // 0x%" PRIx64 "\n", x.offset);
    }
    fputs("\n\t// Properties\n", f);
    for (const auto &p : c.props) {
        if (!p.known) {
            fprintf(f, "\t// unknown property %s\n", p.name.c_str());
            continue;
        }
        fprintf(f, "\t%s%s %s { %s%s}\n", p.mods.c_str(), p.type.c_str(), p.name.c_str(), p.get ? "get; " : "",
                p.set ? "set; " : "");
    }
    fputs("\n\t// Methods\n", f);
    for (const auto &m : c.methods) {
        if (m.rva == kNoAddr) {
            fputs("\t// RVA: -1 Offset: -1 VA: -1\n", f);
        } else if (m.offset == kNoAddr) {
            fprintf(f, "\t// RVA: 0x%" PRIx64 " VA: 0x%" PRIx64 "\n", m.rva, m.va);
        } else {
            fprintf(f, "\t// RVA: 0x%" PRIx64 " Offset: 0x%" PRIx64 " VA: 0x%" PRIx64 "\n", m.rva, m.offset, m.va);
        }
        fprintf(f, "\t%s%s%s %s(", m.mods.c_str(), m.ret_byref ? "ref " : "", m.ret.c_str(), m.name.c_str());
        for (size_t i = 0; i < m.params.size(); i++) {
            fprintf(f, "%s%s%s %s", i ? ", " : "", m.params[i].prefix.c_str(), m.params[i].type.c_str(),
                    m.params[i].name.c_str());
        }
        fputs(") { }\n", f);
    }
    fputs("}\n", f);
}

ScriptWriter::ScriptWriter(FILE *f, const char *arch) : f_(f) {
    fprintf(f_, "{\n  \"Architecture\": \"%s\",\n  \"ScriptMethod\": [", arch);
}

void ScriptWriter::sep() {
    fputs(in_section_++ ? "," : "", f_);
}

void ScriptWriter::method(const Class &c, const Method &m) {
    if (m.rva == kNoAddr) return;
    std::string tn = type_name(c);
    sep();
    fprintf(f_, "\n    {\n      \"Address\": %" PRIu64 ",\n      \"Rva\": %" PRIu64 ",\n", m.rva, m.rva);
    if (m.offset != kNoAddr) fprintf(f_, "      \"Offset\": %" PRIu64 ",\n", m.offset);
    fprintf(f_, "      \"Name\": \"%s\",\n      \"Signature\": \"%s\",\n      \"TypeName\": \"%s\"\n    }",
            json_escape(tn + "::" + m.name).c_str(), json_escape(signature(m)).c_str(), json_escape(tn).c_str());
    methods_++;
}

void ScriptWriter::section(const char *name) {
    fprintf(f_, "\n  ],\n  \"%s\": [", name);
    in_section_ = 0;
}

void ScriptWriter::typeinfo(uint64_t address, const std::string &dotnet_type) {
    sep();
    fprintf(f_, "\n    {\n      \"Address\": %" PRIu64 ",\n      \"Name\": \"%s_TypeInfo\",\n      \"Type\": \"Il2CppClass*\",\n"
                "      \"DotNetType\": \"%s\"\n    }", address, c_ident(dotnet_type).c_str(), json_escape(dotnet_type).c_str());
    typeinfos_++;
}

void ScriptWriter::string(uint64_t address, const std::string &value) {
    sep();
    fprintf(f_, "\n    {\n      \"Address\": %" PRIu64 ",\n      \"Value\": \"%s\"\n    }", address, json_escape(value).c_str());
    strings_++;
}

void ScriptWriter::metadata_method(uint64_t address, const std::string &name, uint64_t method_rva) {
    sep();
    fprintf(f_, "\n    {\n      \"Address\": %" PRIu64 ",\n      \"Name\": \"%s\"", address, json_escape(name).c_str());
    if (method_rva != kNoAddr) fprintf(f_, ",\n      \"MethodAddress\": %" PRIu64, method_rva);
    fputs("\n    }", f_);
    mmethods_++;
}

void ScriptWriter::end(const std::string &extra) {
    fprintf(f_, "\n  ],\n  \"TotalMethods\": %" PRIu64 ",\n  \"TotalTypeInfoPointers\": %" PRIu64
                ",\n  \"TotalStrings\": %" PRIu64 ",\n  \"TotalMetadataMethods\": %" PRIu64 "%s%s\n}\n",
            methods_, typeinfos_, strings_, mmethods_, extra.empty() ? "" : ",\n  ", extra.c_str());
}

std::string c_ident(const std::string &s) {
    std::string o;
    for (char ch : s) o += ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_') ? ch : '_';
    if (o.empty() || (o[0] >= '0' && o[0] <= '9')) o = "_" + o;
    return o;
}

void write_header_start(FILE *f) {
    fputs("// Struct layouts from the running game (zygisk-il2cppdumper-menu).\n"
          "// Offsets are what the runtime reported; gaps are padding, overlapping fields are listed as comments.\n"
          "#include <stdint.h>\n\n", f);
}

void write_struct(FILE *f, const HStruct &s) {
    std::vector<const HField *> fs;
    for (const auto &x : s.fields) fs.push_back(&x);
    std::stable_sort(fs.begin(), fs.end(), [](const HField *a, const HField *b) { return a->offset < b->offset; });
    fprintf(f, "// %s\nstruct %s {\n", s.comment.c_str(), s.cname.c_str());
    uint64_t cur = 0;
    for (const HField *x : fs) {
        if (x->offset < cur) {
            fprintf(f, "    // overlaps: %s %s; // 0x%" PRIx64 " %s\n", x->ctype.c_str(), x->name.c_str(), x->offset, x->comment.c_str());
            continue;
        }
        if (x->offset > cur) fprintf(f, "    uint8_t _pad_%" PRIx64 "[0x%" PRIx64 "];\n", cur, x->offset - cur);
        if (x->array_len) fprintf(f, "    %s %s[0x%" PRIx64 "]; // 0x%" PRIx64 " %s\n", x->ctype.c_str(), x->name.c_str(), x->array_len, x->offset, x->comment.c_str());
        else fprintf(f, "    %s %s; // 0x%" PRIx64 " %s\n", x->ctype.c_str(), x->name.c_str(), x->offset, x->comment.c_str());
        cur = x->offset + x->size;
    }
    if (s.size > cur) fprintf(f, "    uint8_t _pad_%" PRIx64 "[0x%" PRIx64 "];\n", cur, s.size - cur);
    fputs("};\n\n", f);
}

}  // namespace dw
