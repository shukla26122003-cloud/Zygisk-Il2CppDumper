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
#include "log.h"
#include "xdl.h"

#define DO_API(r, n, p) r (*n) p

#include "il2cpp-api-functions.h"

#undef DO_API

static uint64_t il2cpp_base = 0;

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

static void collect_methods(Il2CppClass *klass, const li::LibInfo &lib, dw::Class &c) {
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

    Out dump, script;
    if (!dump.open(dir + "/dump.cs")) {
        LOGE("cannot write %s/dump.cs", dir.c_str());
        return false;
    }
    if (opt.script && !script.open(dir + "/script.json")) LOGW("cannot write script.json");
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

    size_t size = 0;
    auto assemblies = il2cpp_domain_get_assemblies(domain, &size);
    std::vector<std::string> images;
    for (size_t i = 0; i < size; ++i) images.emplace_back(cstr(il2cpp_image_get_name(il2cpp_assembly_get_image(assemblies[i]))));
    dw::write_images(dump.f, images);

    std::unordered_map<uintptr_t, uint32_t> class_index;   // Il2CppClass* -> index into class_names
    std::vector<std::string> class_names;
    uint64_t classes = 0, methods = 0, fields = 0;
    if (!il2cpp_image_get_class) {
        LOGE("il2cpp_image_get_class missing (Unity older than 2018.3): not supported by this build");
    } else {
        for (size_t i = 0; i < size; ++i) {
            auto image = il2cpp_assembly_get_image(assemblies[i]);
            auto count = il2cpp_image_get_class_count(image);
            for (size_t j = 0; j < count; ++j) {
                auto klass = const_cast<Il2CppClass *>(il2cpp_image_get_class(image, j));
                if (!klass) continue;
                dw::Class c;
                c.dll = images[i];
                c.ns = cstr(il2cpp_class_get_namespace(klass));
                c.name = cstr(il2cpp_class_get_name(klass));
                c.header = class_header(klass);
                collect_fields(klass, c);
                collect_properties(klass, c);
                collect_methods(klass, lib, c);
                dw::write_class(dump.f, c);
                if (sw)
                    for (const auto &m : c.methods) sw->method(c, m);
                class_index.emplace((uintptr_t) klass, (uint32_t) class_names.size());
                class_names.push_back(dotnet_name(klass));
                classes++;
                methods += c.methods.size();
                fields += c.fields.size();
            }
        }
    }

    // TypeInfo slots: words in the library's writable segments that hold an Il2CppClass* of a type definition.
    // Only slots the game has already used hold the pointer; the others still hold an encoded index.
    uint64_t ti_hits = 0, ti_classes = 0, ti_multi = 0, words = 0, ti_dropped = 0;
    if (sw && opt.typeinfo && lib.found) {
        auto ranges = li::writable_ranges(lib);
        auto res = li::scan(ranges, lib.bias, class_index);
        words = res.words;
        std::sort(res.hits.begin(), res.hits.end());
        ti_dropped = li::keep_main_region(res.hits);   // il2cpp_defaults and other caches are not slots
        std::vector<uint32_t> per_class(class_names.size(), 0);
        for (const auto &h : res.hits) per_class[h.second]++;
        sw->begin_typeinfo();
        for (const auto &h : res.hits) sw->typeinfo(h.first, class_names[h.second]);
        ti_hits = res.hits.size();
        for (auto n : per_class) {
            if (n) ti_classes++;
            if (n > 1) ti_multi++;
        }
    }
    double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();

    char b[1024];
    snprintf(b, sizeof b,
             "lib            %s\nbuild-id       %s\nbase           0x%" PRIx64 "\nimages         %zu\nclasses        %" PRIu64
             "\nfields         %" PRIu64 "\nmethods        %" PRIu64 "\nscript methods %" PRIu64
             "\ntypeinfo       %" PRIu64 " slots for %" PRIu64 " classes (%" PRIu64
             " classes in more than one slot), %" PRIu64 " words scanned, %" PRIu64
             " class pointers outside the slot region left out\nseconds        %.1f\n",
             lib.path.c_str(), lib.build_id.empty() ? "none" : lib.build_id.c_str(), il2cpp_base, images.size(), classes,
             fields, methods, sw ? sw->methods() : 0, ti_hits, ti_classes, ti_multi, words, ti_dropped, secs);
    info = b;
    if (sw) {
        std::string extra = "\"Generator\": \"zygisk-il2cppdumper-menu\",\n  \"BuildId\": \"" + lib.build_id + "\"";
        sw->end(extra);
        delete sw;
    }
    bool ok = dump.close();
    ok = script.close() && ok;
    if (il2cpp_thread_detach && thread) il2cpp_thread_detach(thread);
    LOGI("dump done in %.1f s: %" PRIu64 " classes", secs, classes);
    return ok && classes > 0;
}
