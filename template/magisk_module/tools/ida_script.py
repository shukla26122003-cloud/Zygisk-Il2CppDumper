# IDA 7.x / 8.x / 9.x: File > Script file... and pick the script.json written by zygisk-il2cppdumper-menu.
# Names every method (ScriptMethod), TypeInfo slot (TypeInfoPointers), string literal slot (ScriptString) and
# MethodInfo slot (ScriptMetadataMethod). Addresses in the json are RVAs: they are added to the image base, so load
# libil2cpp.so (from the APK) normally, or the memory image libil2cpp_base_0x....so with that base.
import json
import re

import ida_bytes
import ida_funcs
import ida_kernwin
import ida_name
import idaapi
import idc

BAD = re.compile(r'[^A-Za-z0-9_$?@.]')


def clean(name):
    name = BAD.sub('_', name)
    return name if name and not name[0].isdigit() else '_' + name


def set_name(ea, name):
    return idc.set_name(ea, clean(name), ida_name.SN_NOWARN | ida_name.SN_FORCE)


def add_comment(ea, text, repeatable=False):
    old = idc.get_cmt(ea, repeatable) or ''
    if text in old:
        return
    idc.set_cmt(ea, (old + '\n' + text) if old else text, repeatable)


def is_64bit():
    try:
        import ida_ida
        return ida_ida.inf_is_64bit()          # IDA 9
    except Exception:
        pass
    try:
        return idaapi.get_inf_structure().is_64bit()   # IDA 7 / 8
    except Exception:
        return True


def main():
    path = ida_kernwin.ask_file(False, '*.json', 'script.json from zygisk-il2cppdumper-menu')
    if not path:
        return
    with open(path, 'rb') as f:
        data = json.loads(f.read().decode('utf-8'))
    base = idaapi.get_imagebase()
    ptr = 8 if is_64bit() else 4
    named = set()
    n_m = n_t = n_s = n_mm = 0
    ida_kernwin.show_wait_box('Naming methods...')
    try:
        for i, m in enumerate(data.get('ScriptMethod', [])):
            if i % 5000 == 0 and ida_kernwin.user_cancelled():
                break
            ea = base + m.get('Rva', m.get('Address'))
            if ea in named:
                add_comment(ea, m['Name'])      # shared code (generic sharing): keep every name as a comment
                continue
            ida_funcs.add_func(ea)
            set_name(ea, m['Name'])
            add_comment(ea, m.get('Signature', ''))
            named.add(ea)
            n_m += 1
        ida_kernwin.replace_wait_box('Naming TypeInfo / strings / MethodInfo slots...')
        for t in data.get('TypeInfoPointers', []):
            ea = base + t['Address']
            (ida_bytes.create_qword if ptr == 8 else ida_bytes.create_dword)(ea, ptr)
            set_name(ea, t['Name'])
            add_comment(ea, t.get('DotNetType', ''), True)
            n_t += 1
        for i, s in enumerate(data.get('ScriptString', [])):
            ea = base + s['Address']
            (ida_bytes.create_qword if ptr == 8 else ida_bytes.create_dword)(ea, ptr)
            set_name(ea, 'StringLiteral_%d' % i)
            add_comment(ea, s['Value'][:500], True)
            n_s += 1
        for mm in data.get('ScriptMetadataMethod', []):
            ea = base + mm['Address']
            (ida_bytes.create_qword if ptr == 8 else ida_bytes.create_dword)(ea, ptr)
            set_name(ea, 'Method$' + mm['Name'])
            n_mm += 1
    finally:
        ida_kernwin.hide_wait_box()
    print('il2cpp names: %d methods, %d TypeInfo, %d strings, %d MethodInfo (base 0x%x)' % (n_m, n_t, n_s, n_mm, base))


main()
