// dump_writer output must stay in the layout of Perfare's runtime dumper (OffsetUpdater reads it as a runtime dump).
#include "dump_writer.h"
#include <cstdio>
#include <cstring>
#include <string>
static int fails = 0;
static void check(bool c, const char *m) { printf("%s %s\n", c ? "ok  " : "FAIL", m); if (!c) fails++; }
static std::string run(void (*fn)(FILE *)) {
    char *buf = nullptr; size_t len = 0;
    FILE *f = open_memstream(&buf, &len);
    fn(f); fclose(f);
    std::string s(buf, len); free(buf); return s;
}
static dw::Class sample() {
    dw::Class c;
    c.dll = "Assembly-CSharp.dll"; c.ns = "COW"; c.name = "GameFacade"; c.header = "internal class GameFacade";
    c.fields.push_back({"public static ", "BaseGame", "CurrentGame", 0x0, false, 0});
    c.fields.push_back({"private ", "Boolean", "m_IsEmulator", 0x370, false, 0});
    c.fields.push_back({"public const ", "Int32", "Max", 0x0, true, 5});
    c.props.push_back({"public static ", "BaseGame", "Game", true, false, true});
    c.props.push_back({"", "", "Broken", false, false, false});
    dw::Method m; m.rva = 0x76041e0; m.va = 0x6c4a61d1e0; m.offset = 0x76001e0; m.mods = "public static "; m.ret = "Boolean"; m.name = "IsEmulator";
    c.methods.push_back(m);
    dw::Method n; n.mods = "public "; n.ret = "Void"; n.name = "Set"; n.ret_byref = false;
    n.params = {{"ref ", "Int32", "a"}, {"[In] ", "String", "b"}};
    c.methods.push_back(n);
    dw::Method o; o.rva = 0x10; o.va = 0x20; o.mods = ""; o.ret = "Int32"; o.ret_byref = true; o.name = "Get";
    c.methods.push_back(o);
    return c;
}
int main() {
    std::string d = run([](FILE *f) { dw::write_images(f, {"Assembly-CSharp.dll"}); dw::write_class(f, sample()); });
    const char *want =
        "// Image 0: Assembly-CSharp.dll\n"
        "\n// Dll : Assembly-CSharp.dll\n// Namespace: COW\ninternal class GameFacade\n{"
        "\n\t// Fields\n"
        "\tpublic static BaseGame CurrentGame; // 0x0\n"
        "\tprivate Boolean m_IsEmulator; // 0x370\n"
        "\tpublic const Int32 Max = 5; // 0x0\n"
        "\n\t// Properties\n"
        "\tpublic static BaseGame Game { get; }\n"
        "\t// unknown property Broken\n"
        "\n\t// Methods\n"
        "\t// RVA: 0x76041e0 Offset: 0x76001e0 VA: 0x6c4a61d1e0\n"
        "\tpublic static Boolean IsEmulator() { }\n"
        "\t// RVA: -1 Offset: -1 VA: -1\n"
        "\tpublic Void Set(ref Int32 a, [In] String b) { }\n"
        "\t// RVA: 0x10 VA: 0x20\n"
        "\tref Int32 Get() { }\n"
        "}\n";
    check(d == want, "dump.cs layout");
    if (d != want) printf("---got---\n%s\n---want---\n%s\n", d.c_str(), want);
    std::string s = run([](FILE *f) {
        dw::ScriptWriter w(f, "Arm64");
        dw::Class c = sample();
        for (auto &m : c.methods) w.method(c, m);
        w.begin_typeinfo();
        w.typeinfo(0xad68e18, "COW.GameFacade");
        w.end("\"Generator\": \"t\"");
    });
    check(s.find("\"Name\": \"COW.GameFacade::IsEmulator\"") != std::string::npos, "script method name Type::Method");
    check(s.find("\"Offset\": 123732448") != std::string::npos, "script file offset");
    check(s.find("\"Signature\": \"Boolean IsEmulator()\"") != std::string::npos, "script signature");
    check(s.find("\"Name\": \"COW.GameFacade::Set\"") == std::string::npos, "method without address not in script");
    check(s.find("\"DotNetType\": \"COW.GameFacade\"") != std::string::npos && s.find("COW_GameFacade_TypeInfo") != std::string::npos, "TypeInfo pointer entry");
    check(s.find("\"TotalMethods\": 2") != std::string::npos, "method count");
    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails != 0;
}
