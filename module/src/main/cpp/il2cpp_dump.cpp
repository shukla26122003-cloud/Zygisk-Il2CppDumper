// Collects classes through the exported il2cpp API and writes them with dump_writer.
// The text of dump.cs is produced the same way as Perfare's dumper (same API calls, same layout), so tools that
// read its "runtime" dumps (OffsetUpdater) read this one too.

#include "il2cpp_dump.h"

#include <algorithm>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <unistd.h>
#include <unordered_map>
#include <vector>

#include "dump_writer.h"
#include "il2cpp-class.h"
#include "il2cpp-tabledefs.h"
#include "libinfo.h"
#include "memdump.h"
#include "log.h"
#include "xdl.h"

#define DO_API(r, n, p) r (*n) p

#include "il2cpp-api-functions.h"

#undef DO_API

static uint64_t il2cpp_base = 0;
static std::vector<std::vector<std::string>> method_names_;   // per class, method names (ScriptMetadataMethod)

static void init_il2cpp_api(void *handle) {
#define DO_API(r, n, p) {                      \
    n = (r (*) p)xdl_sym(handle, #n, nullptr); \
    if(!n) {                                   \
        LOGW("api not found %s", #n);          \
    }                                          \
}

#include "il2cpp-api-functions.h"

#undef DO_API
}

static std::string method_modifier(uint32_t flags) {
    std::string o;
    switch (flags & METHOD_ATTRIBUTE_MEMBER_ACCESS_MASK) {
        case METHOD_ATTRIBUTE_PRIVATE: o += "private "; break;
        case METHOD_ATTRIBUTE_PUBLIC: o += "public "; break;
        case METHOD_ATTRIBUTE_FAMILY: o += "protected "; break;
        case METHOD_ATTRIBUTE_ASSEM:
        case METHOD_ATTRIBUTE_FAM_AND_ASSEM: o += "internal "; break;
        case METHOD_ATTRIBUTE_FAM_OR_ASSEM: o += "protected internal "; break;
    }
    if (flags & METHOD_ATTRIBUTE_STATIC) o += "static ";
    if (flags & METHOD_ATTRIBUTE_ABSTRACT) {
        o += "abstract ";
        if ((flags & METHOD_ATTRIBUTE_VTABLE_LAYOUT_MASK) == METHOD_ATTRIBUTE_REUSE_SLOT) o += "override ";
    } else if (flags & METHOD_ATTRIBUTE_FINAL) {
        if ((flags & METHOD_ATTRIBUTE_VTABLE_LAYOUT_MASK) == METHOD_ATTRIBUTE_REUSE_SLOT) o += "sealed override ";
    } else if (flags & METHOD_ATTRIBUTE_VIRTUAL) {
        if ((flags & METHOD_ATTRIBUTE_VTABLE_LAYOUT_MASK) == METHOD_ATTRIBUTE_NEW_SLOT) o += "virtual ";
        else o += "override ";
    }
    if (flags & METHOD_ATTRIBUTE_PINVOKE_IMPL) o += "extern ";
    return o;
}

static bool type_is_byref(const Il2CppType *type) {
    if (il2cpp_type_is_byref) return il2cpp_type_is_byref(type);
    return type->byref;
}

static std::string cstr(const char *s) { return s ? s : ""; }

static std::string class_name_of(const Il2CppType *t) {
    auto *k = il2cpp_class_from_type(t);
    return k ? cstr(il2cpp_class_get_name(k)) : "?";
}

// "Namespace.Outer.Inner" for TypeInfo names (the same naming Il2CppInspector uses for nested types).
static std::string dotnet_name(Il2CppClass *klass) {
    std::string name = cstr(il2cpp_class_get_name(klass));
    Il2CppClass *outer = il2cpp_class_get_declaring_type ? il2cpp_class_get_declaring_type(klass) : nullptr;
    Il2CppClass *top = klass;
    for (int depth = 0; outer && depth < 16; depth++) {
        name = cstr(il2cpp_class_get_name(outer)) + "." + name;
        top = outer;
        outer = il2cpp_class_get_declaring_type(outer);
    }
    std::string ns = cstr(il2cpp_class_get_namespace(top));
    return ns.empty() ? name : ns + "." + name;
}

struct MethodRef {
    uint32_t cls;          // index into class_names
    uint32_t method;       // index into the class's methods
    uint64_t rva;
};

static void collect_methods(Il2CppClass *klass, const li::LibInfo &lib, dw::Class &c,
                            std::unordered_map<uintptr_t, MethodRef> *index, uint32_t cls_index) {
    void *iter = nullptr;
    while (auto method = il2cpp_class_get_methods(klass, &iter)) {
        dw::Method m;
        if (method->methodPointer) {
            m.va = (uint64_t) method->methodPointer;
            m.rva = m.va - il2cpp_base;
            m.offset = li::file_offset(lib, m.rva);
        }
        uint32_t iflags = 0;
        m.mods = method_modifier(il2cpp_method_get_flags(method, &iflags));
        auto ret = il2cpp_method_get_return_type(method);
        m.ret_byref = type_is_byref(ret);
        m.ret = class_name_of(ret);
        m.name = cstr(il2cpp_method_get_name(method));
        auto n = il2cpp_method_get_param_count(method);
        for (uint32_t i = 0; i < n; ++i) {
            auto param = il2cpp_method_get_param(method, i);
            dw::Param p;
            auto attrs = param->attrs;
            if (type_is_byref(param)) {
                if (attrs & PARAM_ATTRIBUTE_OUT && !(attrs & PARAM_ATTRIBUTE_IN)) p.prefix = "out ";
                else if (attrs & PARAM_ATTRIBUTE_IN && !(attrs & PARAM_ATTRIBUTE_OUT)) p.prefix = "in ";
                else p.prefix = "ref ";
            } else {
                if (attrs & PARAM_ATTRIBUTE_IN) p.prefix += "[In] ";
                if (attrs & PARAM_ATTRIBUTE_OUT) p.prefix += "[Out] ";
            }
            p.type = class_name_of(param);
            p.name = cstr(il2cpp_method_get_param_name(method, i));
            m.params.push_back(std::move(p));
        }
        if (index) index->emplace((uintptr_t) method, MethodRef{cls_index, (uint32_t) c.methods.size(), m.rva});
        c.methods.push_back(std::move(m));
    }
}

static void collect_properties(Il2CppClass *klass, dw::Class &c) {
    void *iter = nullptr;
    while (auto prop_const = il2cpp_class_get_properties(klass, &iter)) {
        auto prop = const_cast<PropertyInfo *>(prop_const);
        auto get = il2cpp_property_get_get_method(prop);
        auto set = il2cpp_property_get_set_method(prop);
        dw::Property p;
        p.name = cstr(il2cpp_property_get_name(prop));
        Il2CppClass *prop_class = nullptr;
        uint32_t iflags = 0;
        if (get) {
            p.mods = method_modifier(il2cpp_method_get_flags(get, &iflags));
            prop_class = il2cpp_class_from_type(il2cpp_method_get_return_type(get));
        } else if (set) {
            p.mods = method_modifier(il2cpp_method_get_flags(set, &iflags));
            prop_class = il2cpp_class_from_type(il2cpp_method_get_param(set, 0));
        }
        if (prop_class) {
            p.type = cstr(il2cpp_class_get_name(prop_class));
            p.get = get != nullptr;
            p.set = set != nullptr;
        } else {
            p.known = false;
        }
        c.props.push_back(std::move(p));
    }
}

static void collect_fields(Il2CppClass *klass, dw::Class &c) {
    auto is_enum = il2cpp_class_is_enum(klass);
    void *iter = nullptr;
    while (auto field = il2cpp_class_get_fields(klass, &iter)) {
        dw::Field f;
        auto attrs = il2cpp_field_get_flags(field);
        switch (attrs & FIELD_ATTRIBUTE_FIELD_ACCESS_MASK) {
            case FIELD_ATTRIBUTE_PRIVATE: f.mods += "private "; break;
            case FIELD_ATTRIBUTE_PUBLIC: f.mods += "public "; break;
            case FIELD_ATTRIBUTE_FAMILY: f.mods += "protected "; break;
            case FIELD_ATTRIBUTE_ASSEMBLY:
            case FIELD_ATTRIBUTE_FAM_AND_ASSEM: f.mods += "internal "; break;
            case FIELD_ATTRIBUTE_FAM_OR_ASSEM: f.mods += "protected internal "; break;
        }
        if (attrs & FIELD_ATTRIBUTE_LITERAL) {
            f.mods += "const ";
        } else {
            if (attrs & FIELD_ATTRIBUTE_STATIC) f.mods += "static ";
            if (attrs & FIELD_ATTRIBUTE_INIT_ONLY) f.mods += "readonly ";
        }
        f.type = class_name_of(il2cpp_field_get_type(field));
        f.name = cstr(il2cpp_field_get_name(field));
        if (attrs & FIELD_ATTRIBUTE_LITERAL && is_enum) {
            uint64_t val = 0;
            il2cpp_field_static_get_value(field, &val);
            f.has_value = true;
            f.value = val;
        }
        f.offset = (uint64_t) il2cpp_field_get_offset(field);
        c.fields.push_back(std::move(f));
    }
}

static std::string class_header(Il2CppClass *klass) {
    std::string o;
    auto flags = il2cpp_class_get_flags(klass);
    if (flags & TYPE_ATTRIBUTE_SERIALIZABLE) o += "[Serializable]\n";
    auto is_valuetype = il2cpp_class_is_valuetype(klass);
    auto is_enum = il2cpp_class_is_enum(klass);
    switch (flags & TYPE_ATTRIBUTE_VISIBILITY_MASK) {
        case TYPE_ATTRIBUTE_PUBLIC:
        case TYPE_ATTRIBUTE_NESTED_PUBLIC: o += "public "; break;
        case TYPE_ATTRIBUTE_NOT_PUBLIC:
        case TYPE_ATTRIBUTE_NESTED_FAM_AND_ASSEM:
        case TYPE_ATTRIBUTE_NESTED_ASSEMBLY: o += "internal "; break;
        case TYPE_ATTRIBUTE_NESTED_PRIVATE: o += "private "; break;
        case TYPE_ATTRIBUTE_NESTED_FAMILY: o += "protected "; break;
        case TYPE_ATTRIBUTE_NESTED_FAM_OR_ASSEM: o += "protected internal "; break;
    }
    if (flags & TYPE_ATTRIBUTE_ABSTRACT && flags & TYPE_ATTRIBUTE_SEALED) o += "static ";
    else if (!(flags & TYPE_ATTRIBUTE_INTERFACE) && flags & TYPE_ATTRIBUTE_ABSTRACT) o += "abstract ";
    else if (!is_valuetype && !is_enum && flags & TYPE_ATTRIBUTE_SEALED) o += "sealed ";
    if (flags & TYPE_ATTRIBUTE_INTERFACE) o += "interface ";
    else if (is_enum) o += "enum ";
    else if (is_valuetype) o += "struct ";
    else o += "class ";
    o += cstr(il2cpp_class_get_name(klass));
    std::vector<std::string> extends;
    auto parent = il2cpp_class_get_parent(klass);
    if (!is_valuetype && !is_enum && parent) {
        auto parent_type = il2cpp_class_get_type(parent);
        if (parent_type->type != IL2CPP_TYPE_OBJECT) extends.emplace_back(cstr(il2cpp_class_get_name(parent)));
    }
    void *iter = nullptr;
    while (auto itf = il2cpp_class_get_interfaces(klass, &iter)) extends.emplace_back(cstr(il2cpp_class_get_name(itf)));
    for (size_t i = 0; i < extends.size(); i++) o += (i ? ", " : " : ") + extends[i];
    return o;
}

// ---- struct header

static void type_layout(const Il2CppType *t, dw::HField &f) {
    int e = il2cpp_type_get_type ? il2cpp_type_get_type(t) : (int) t->type;
    auto *k = il2cpp_class_from_type(t);
    f.comment = k ? cstr(il2cpp_class_get_name(k)) : "?";
    auto ints = [&](uint64_t n, bool sign) {
        f.size = n;
        f.ctype = n == 1 ? (sign ? "int8_t" : "uint8_t") : n == 2 ? (sign ? "int16_t" : "uint16_t")
                : n == 4 ? (sign ? "int32_t" : "uint32_t") : (sign ? "int64_t" : "uint64_t");
    };
    switch (e) {
        case IL2CPP_TYPE_BOOLEAN: case IL2CPP_TYPE_U1: ints(1, false); return;
        case IL2CPP_TYPE_I1: ints(1, true); return;
        case IL2CPP_TYPE_CHAR: case IL2CPP_TYPE_U2: ints(2, false); return;
        case IL2CPP_TYPE_I2: ints(2, true); return;
        case IL2CPP_TYPE_I4: ints(4, true); return;
        case IL2CPP_TYPE_U4: ints(4, false); return;
        case IL2CPP_TYPE_I8: ints(8, true); return;
        case IL2CPP_TYPE_U8: ints(8, false); return;
        case IL2CPP_TYPE_R4: f.ctype = "float"; f.size = 4; return;
        case IL2CPP_TYPE_R8: f.ctype = "double"; f.size = 8; return;
        default: break;
    }
    bool value = (e == IL2CPP_TYPE_VALUETYPE || e == IL2CPP_TYPE_GENERICINST) && k && il2cpp_class_is_valuetype(k);
    if (value && il2cpp_class_value_size) {
        uint32_t align = 0;
        int32_t n = il2cpp_class_value_size(k, &align);
        if (n > 0) {
            if (il2cpp_class_is_enum(k) && (n == 1 || n == 2 || n == 4 || n == 8)) {
                ints((uint64_t) n, true);
            } else {
                f.ctype = "uint8_t";
                f.size = (uint64_t) n;
                f.array_len = (uint64_t) n;
            }
            return;
        }
    }
    f.ctype = "void*";   // reference types, pointers, generic parameters
    f.size = sizeof(void *);
}

static bool build_struct(Il2CppClass *klass, const std::string &cname, const std::string &full, dw::HStruct &out,
                         dw::HStruct &statics) {
    auto flags = il2cpp_class_get_flags(klass);
    if (flags & TYPE_ATTRIBUTE_INTERFACE || il2cpp_class_is_enum(klass)) return false;
    if (il2cpp_class_is_generic && il2cpp_class_is_generic(klass)) return false;   // open generic: no layout
    bool value = il2cpp_class_is_valuetype(klass);
    const uint64_t header = 2 * sizeof(void *);
    out.cname = cname;
    statics.cname = cname + "_StaticFields";
    statics.comment = full + " static fields (offsets inside the class's static data)";
    if (value) {
        uint32_t align = 0;
        int32_t n = il2cpp_class_value_size ? il2cpp_class_value_size(klass, &align) : 0;
        out.size = n > 0 ? (uint64_t) n : 0;
        out.comment = full + " (struct, unboxed), size 0x" + dw::hex(out.size);
    } else {
        int32_t n = il2cpp_class_instance_size ? il2cpp_class_instance_size(klass) : 0;
        out.size = n > 0 ? (uint64_t) n : 0;
        out.comment = full + " (class), instance size 0x" + dw::hex(out.size);
        out.fields.push_back({"void*", "klass", "Il2CppClass*", 0, sizeof(void *), 0});
        out.fields.push_back({"void*", "monitor", "", sizeof(void *), sizeof(void *), 0});
    }
    int depth = 0;
    for (Il2CppClass *k = klass; k && depth < 32; k = value ? nullptr : il2cpp_class_get_parent(k), depth++) {
        void *iter = nullptr;
        while (auto field = il2cpp_class_get_fields(k, &iter)) {
            auto attrs = il2cpp_field_get_flags(field);
            if (attrs & FIELD_ATTRIBUTE_LITERAL) continue;
            dw::HField f;
            f.name = dw::c_ident(cstr(il2cpp_field_get_name(field)));
            type_layout(il2cpp_field_get_type(field), f);
            int64_t off = (int64_t) il2cpp_field_get_offset(field);
            if (attrs & FIELD_ATTRIBUTE_STATIC) {
                if (k != klass || off < 0) continue;   // thread-static has no fixed offset
                f.offset = (uint64_t) off;
                statics.fields.push_back(f);
                continue;
            }
            if (off < 0) continue;
            if (value) {
                if ((uint64_t) off < header) continue;
                off -= (int64_t) header;
            }
            if (k != klass) f.comment += " (from " + cstr(il2cpp_class_get_name(k)) + ")";
            f.offset = (uint64_t) off;
            out.fields.push_back(f);
        }
    }
    return true;
}

// ---- Unity version through UnityEngine.Application.get_unityVersion
static std::string unity_version(const std::vector<const Il2CppImage *> &images) {
    if (!il2cpp_class_from_name || !il2cpp_class_get_method_from_name || !il2cpp_runtime_invoke || !il2cpp_string_chars) return "";
    for (auto *img : images) {
        std::string n = cstr(il2cpp_image_get_name(img));
        if (n != "UnityEngine.CoreModule.dll" && n != "UnityEngine.dll") continue;
        auto *app = il2cpp_class_from_name(img, "UnityEngine", "Application");
        if (!app) continue;
        auto *m = il2cpp_class_get_method_from_name(app, "get_unityVersion", 0);
        if (!m) continue;
        Il2CppException *exc = nullptr;
        auto *str = (Il2CppString *) il2cpp_runtime_invoke(m, nullptr, nullptr, &exc);
        if (exc || !str) return "";
        auto len = il2cpp_string_length(str);
        if (len <= 0 || len > 64) return "";
        return md::utf8(reinterpret_cast<const uint16_t *>(il2cpp_string_chars(str)), (size_t) len);
    }
    return "";
}

bool il2cpp_api_init(void *handle) {
    LOGI("il2cpp_handle: %p", handle);
    init_il2cpp_api(handle);
    if (!il2cpp_domain_get_assemblies || !il2cpp_domain_get || !il2cpp_thread_attach || !il2cpp_is_vm_thread
        || !il2cpp_assembly_get_image || !il2cpp_class_get_methods) {
        LOGE("il2cpp exports missing: this library is stripped or renamed");
        return false;
    }
    Dl_info dlInfo;
    if (dladdr((void *) il2cpp_domain_get_assemblies, &dlInfo)) {
        il2cpp_base = reinterpret_cast<uint64_t>(dlInfo.dli_fbase);
    }
    LOGI("il2cpp_base: %" PRIx64, il2cpp_base);
    while (!il2cpp_is_vm_thread(nullptr)) {
        LOGI("Waiting for il2cpp_init...");
        sleep(1);
    }
    return true;
}

namespace {

struct Out {
    FILE *f = nullptr;
    std::vector<char> buf;

    bool open(const std::string &p) {
        f = fopen(p.c_str(), "we");
        if (!f) return false;
        buf.resize(4 << 20);
        setvbuf(f, buf.data(), _IOFBF, buf.size());
        return true;
    }

    bool close() {
        if (!f) return true;
        bool ok = !ferror(f);
        ok = fclose(f) == 0 && ok;
        f = nullptr;
        return ok;
    }
};

}  // namespace

bool il2cpp_dump(const std::string &dir, const DumpOptions &opt, std::string &info) {
    auto t0 = std::chrono::steady_clock::now();
    auto domain = il2cpp_domain_get();
    auto thread = il2cpp_thread_attach(domain);
    li::LibInfo lib = li::find((uintptr_t) il2cpp_base, "");
    LOGI("dumping to %s (lib %s, build-id %s)", dir.c_str(), lib.path.c_str(), lib.build_id.c_str());
    std::string lines;
    auto line = [&](const std::string &k, const std::string &v) {
        lines += k;
        lines.append(k.size() < 15 ? 15 - k.size() : 1, ' ');
        lines += v + "\n";
    };

    Out dump, script, header;
    if (!dump.open(dir + "/dump.cs")) {
        LOGE("cannot write %s/dump.cs", dir.c_str());
        return false;
    }
    if (opt.script && !script.open(dir + "/script.json")) LOGW("cannot write script.json");
    if (opt.header && !header.open(dir + "/il2cpp_structs.h")) LOGW("cannot write il2cpp_structs.h");
#if defined(__aarch64__)
    const char *arch = "Arm64";
#elif defined(__arm__)
    const char *arch = "Arm";
#elif defined(__x86_64__)
    const char *arch = "X64";
#else
    const char *arch = "X86";
#endif
    dw::ScriptWriter *sw = script.f ? new dw::ScriptWriter(script.f, arch) : nullptr;
    if (header.f) dw::write_header_start(header.f);

    size_t size = 0;
    auto assemblies = il2cpp_domain_get_assemblies(domain, &size);
    std::vector<std::string> images;
    std::vector<const Il2CppImage *> image_ptrs;
    for (size_t i = 0; i < size; ++i) {
        auto img = il2cpp_assembly_get_image(assemblies[i]);
        image_ptrs.push_back(img);
        images.emplace_back(cstr(il2cpp_image_get_name(img)));
    }
    dw::write_images(dump.f, images);

    std::unordered_map<uintptr_t, uint32_t> class_index;     // Il2CppClass* -> index into class_names
    std::unordered_map<uintptr_t, MethodRef> method_index;   // MethodInfo* -> class / method / RVA
    std::vector<std::string> class_names, script_names;      // .NET name (TypeInfo), Type name used in script
    std::unordered_map<std::string, int> struct_names;
    uint64_t classes = 0, methods = 0, fields = 0, structs = 0;
    if (!il2cpp_image_get_class) {
        LOGE("il2cpp_image_get_class missing (Unity older than 2018.3): not supported by this build");
    } else {
        for (size_t i = 0; i < size; ++i) {
            auto image = image_ptrs[i];
            auto count = il2cpp_image_get_class_count(image);
            for (size_t j = 0; j < count; ++j) {
                auto klass = const_cast<Il2CppClass *>(il2cpp_image_get_class(image, j));
                if (!klass) continue;
                uint32_t ci = (uint32_t) class_names.size();
                dw::Class c;
                c.dll = images[i];
                c.ns = cstr(il2cpp_class_get_namespace(klass));
                c.name = cstr(il2cpp_class_get_name(klass));
                c.header = class_header(klass);
                collect_fields(klass, c);
                collect_properties(klass, c);
                collect_methods(klass, lib, c, opt.strings ? &method_index : nullptr, ci);
                dw::write_class(dump.f, c);
                if (sw)
                    for (const auto &m : c.methods) sw->method(c, m);
                std::string full = dotnet_name(klass);
                class_index.emplace((uintptr_t) klass, ci);
                class_names.push_back(full);
                script_names.push_back(dw::type_name(c));
                if (header.f) {
                    dw::HStruct st, stat;
                    std::string cname = dw::c_ident(full);
                    int n = ++struct_names[cname];
                    if (n > 1) cname += "_" + std::to_string(n);
                    if (build_struct(klass, cname, full, st, stat)) {
                        dw::write_struct(header.f, st);
                        if (!stat.fields.empty()) dw::write_struct(header.f, stat);
                        structs++;
                    }
                }
                classes++;
                methods += c.methods.size();
                fields += c.fields.size();
                method_names_.emplace_back();
                if (opt.strings)
                    for (const auto &m : c.methods) method_names_.back().push_back(m.name);
            }
        }
    }
    line("lib", lib.path);
    line("build-id", lib.build_id.empty() ? "none" : lib.build_id);
    line("base", "0x" + dw::hex(il2cpp_base));
    line("images", std::to_string(images.size()));
    line("classes", std::to_string(classes));
    line("fields", std::to_string(fields));
    line("methods", std::to_string(methods));
    if (sw) line("script methods", std::to_string(sw->methods()));
    if (header.f) line("structs", std::to_string(structs) + " in il2cpp_structs.h");

    // TypeInfo slots: words in the library's writable segments that hold an Il2CppClass* of a type definition.
    // Only slots the game has already used hold the pointer; the others still hold an encoded index.
    std::vector<std::pair<uint64_t, uint32_t>> ti_hits;
    if (sw && opt.typeinfo && lib.found) {
        auto res = li::scan(li::writable_ranges(lib), lib.bias, class_index);
        ti_hits = std::move(res.hits);
        std::sort(ti_hits.begin(), ti_hits.end());
        uint64_t dropped = li::keep_main_region(ti_hits);   // il2cpp_defaults and other caches are not slots
        std::vector<uint32_t> per_class(class_names.size(), 0);
        for (const auto &h : ti_hits) per_class[h.second]++;
        uint64_t ti_classes = 0, ti_multi = 0;
        for (auto n : per_class) {
            if (n) ti_classes++;
            if (n > 1) ti_multi++;
        }
        sw->begin_typeinfo();
        for (const auto &h : ti_hits) sw->typeinfo(h.first, class_names[h.second]);
        line("typeinfo", std::to_string(ti_hits.size()) + " slots for " + std::to_string(ti_classes) + " classes ("
                             + std::to_string(ti_multi) + " in more than one slot), " + std::to_string(res.words)
                             + " words scanned, " + std::to_string(dropped) + " pointers outside the slot region left out");
    }

    // String literal and MethodInfo slots, in the same region as the TypeInfo slots (or all writable data).
    if (sw && opt.strings && lib.found) {
        auto mm = md::maps();
        std::vector<li::Range> ranges = li::writable_ranges(lib);
        if (!ti_hits.empty()) {
            uintptr_t lo = lib.bias + ti_hits.front().first, hi = lib.bias + ti_hits.back().first;
            lo = lo > 0x10000 ? lo - 0x10000 : 0;
            hi += 0x10000;
            ranges = li::intersect(ranges, {{lo, hi}});
        }
        Il2CppClass *string_class = il2cpp_get_corlib && il2cpp_class_from_name
                                        ? il2cpp_class_from_name(il2cpp_get_corlib(), "System", "String") : nullptr;
        const uintptr_t obj = 2 * sizeof(void *);
        uint64_t n_str = 0, n_meth = 0;
        std::vector<std::pair<uint64_t, std::string>> strs;
        std::vector<std::pair<uint64_t, const MethodRef *>> meths;
        for (const auto &r : ranges) {
            for (uintptr_t p = (r.start + 7) & ~(uintptr_t) 7; p + sizeof(void *) <= r.end; p += sizeof(void *)) {
                uintptr_t v;
                memcpy(&v, reinterpret_cast<const void *>(p), sizeof v);
                if (!v) continue;
                auto mi = method_index.find(v);
                if (mi != method_index.end()) {
                    meths.emplace_back(p - lib.bias, &mi->second);
                    continue;
                }
                if (!string_class || (v & 7) || !md::readable(mm, v, obj + 4)) continue;
                uintptr_t head[2];
                int32_t len = 0;
                if (md::safe_read(v, head, sizeof head) != sizeof head || head[0] != (uintptr_t) string_class) continue;
                if (md::safe_read(v + obj, &len, 4) != 4 || len < 0 || len > (1 << 16)) continue;
                std::vector<uint16_t> chars((size_t) len);
                if (len && md::safe_read(v + obj + 4, chars.data(), (size_t) len * 2) != (size_t) len * 2) continue;
                strs.emplace_back(p - lib.bias, md::utf8(chars.data(), chars.size()));
            }
        }
        sw->section("ScriptString");
        for (const auto &x : strs) {
            sw->string(x.first, x.second);
            n_str++;
        }
        sw->section("ScriptMetadataMethod");
        for (const auto &x : meths) {
            const MethodRef &m = *x.second;
            sw->metadata_method(x.first, script_names[m.cls] + "::" + method_names_[m.cls][m.method], m.rva);
            n_meth++;
        }
        line("strings", std::to_string(n_str) + " string literal slots (already used by the game)");
        line("method slots", std::to_string(n_meth) + " MethodInfo slots");
    }

    if (opt.unity_version) {
        std::string uv = unity_version(image_ptrs);
        line("unity", uv.empty() ? "unknown" : uv);
    }

    if (sw) {
        std::string extra = "\"Generator\": \"zygisk-il2cppdumper-menu\",\n  \"BuildId\": \"" + lib.build_id + "\"";
        sw->end(extra);
        delete sw;
    }
    bool ok = dump.close();
    ok = script.close() && ok;
    ok = header.close() && ok;
    if (il2cpp_thread_detach && thread) il2cpp_thread_detach(thread);

    // Decrypted metadata and the library image, straight from memory (for Il2CppDumper / Il2CppInspector / IDA).
    if (opt.metadata) {
        auto mm = md::maps();
        md::Metadata meta = md::find_metadata(lib, mm);
        if (meta.found && md::save_metadata(meta, dir + "/global-metadata.dat")) {
            line("metadata", "global-metadata.dat, " + std::to_string(meta.size) + " bytes, version "
                                 + std::to_string(meta.version) + ", found by " + meta.how + " at 0x" + dw::hex(meta.addr)
                                 + (meta.sanity == md::kSanity ? "" : " (magic was wiped, restored in the file)"));
        } else {
            line("metadata", "not found (header layout or string section not standard: encrypted/custom metadata)");
        }
    }
    if (opt.lib_image && lib.found) {
        std::string name = "libil2cpp_base_0x" + dw::hex(lib.bias) + ".so";
        uint64_t n = 0;
        if (md::save_lib_image(lib, dir + "/" + name, n))
            line("lib image", name + ", " + std::to_string(n) + " bytes (memory image; dump address 0x" + dw::hex(lib.bias) + ")");
        else
            line("lib image", "failed");
    }

    double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    char b[64];
    snprintf(b, sizeof b, "%.1f", secs);
    line("seconds", b);
    info = lines;
    method_names_.clear();
    LOGI("dump done in %.1f s: %" PRIu64 " classes", secs, classes);
    return ok && classes > 0;
}
