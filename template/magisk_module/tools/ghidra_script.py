# Ghidra (Script Manager, Jython): run and pick the script.json written by zygisk-il2cppdumper-menu.
# Names every method, TypeInfo slot, string literal slot and MethodInfo slot. Addresses in the json are RVAs and are
# added to the program's image base.
# @category Il2Cpp
import json
import re

from ghidra.program.model.symbol import SourceType

BAD = re.compile(r'[^A-Za-z0-9_$?@.:]')


def clean(name):
    name = BAD.sub('_', name)
    if not name or name[0].isdigit():
        name = '_' + name
    return name


def label(addr, name):
    try:
        createLabel(addr, clean(name), True, SourceType.USER_DEFINED)
        return True
    except Exception:
        return False


def main():
    f = askFile('script.json from zygisk-il2cppdumper-menu', 'Load')
    with open(f.getAbsolutePath(), 'rb') as fh:
        data = json.loads(fh.read().decode('utf-8'))
    base = currentProgram.getImageBase()
    fm = currentProgram.getFunctionManager()
    listing = currentProgram.getListing()
    seen = set()
    n_m = n_t = n_s = n_mm = 0
    for i, m in enumerate(data.get('ScriptMethod', [])):
        if i % 5000 == 0:
            monitor.checkCanceled()
            monitor.setMessage('methods %d' % i)
        rva = m.get('Rva', m.get('Address'))
        addr = base.add(rva)
        if rva in seen:
            fn = fm.getFunctionAt(addr)
            if fn is not None:
                old = fn.getComment() or ''
                fn.setComment((old + '\n' + m['Name']) if old else m['Name'])
            continue
        seen.add(rva)
        fn = fm.getFunctionAt(addr)
        try:
            if fn is None:
                fn = createFunction(addr, clean(m['Name']))
            else:
                fn.setName(clean(m['Name']), SourceType.USER_DEFINED)
        except Exception:
            fn = None
        if fn is None:
            label(addr, m['Name'])
        else:
            fn.setComment(m.get('Signature', ''))
        n_m += 1
    for t in data.get('TypeInfoPointers', []):
        addr = base.add(t['Address'])
        if label(addr, t['Name']):
            listing.setComment(addr, 3, t.get('DotNetType', ''))   # 3 = REPEATABLE_COMMENT
            n_t += 1
    for i, s in enumerate(data.get('ScriptString', [])):
        addr = base.add(s['Address'])
        if label(addr, 'StringLiteral_%d' % i):
            listing.setComment(addr, 3, s['Value'][:500])
            n_s += 1
    for mm in data.get('ScriptMetadataMethod', []):
        if label(base.add(mm['Address']), 'Method$' + mm['Name']):
            n_mm += 1
    print('il2cpp names: %d methods, %d TypeInfo, %d strings, %d MethodInfo' % (n_m, n_t, n_s, n_mm))


main()
