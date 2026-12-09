# Runs tools/ida_script.py and tools/ghidra_script.py against fake IDA / Ghidra APIs and checks what they name.
import json, os, sys, tempfile, types, runpy
HERE = os.path.dirname(os.path.abspath(__file__))
TOOLS = os.path.join(HERE, '..', '..', 'template', 'magisk_module', 'tools')
data = {
    "Architecture": "Arm64",
    "ScriptMethod": [
        {"Address": 0x1000, "Rva": 0x1000, "Offset": 0xc00, "Name": "COW.GameFacade::IsEmulator", "Signature": "Boolean IsEmulator()", "TypeName": "COW.GameFacade"},
        {"Address": 0x1000, "Rva": 0x1000, "Name": "List`1::Add", "Signature": "Void Add(T item)", "TypeName": "List`1"},
        {"Address": 0x2000, "Rva": 0x2000, "Name": "<>c::<Start>b__0", "Signature": "Void <Start>b__0()", "TypeName": "<>c"}],
    "TypeInfoPointers": [{"Address": 0xad68e18, "Name": "COW_GameFacade_TypeInfo", "Type": "Il2CppClass*", "DotNetType": "COW.GameFacade"}],
    "ScriptString": [{"Address": 0xad70000, "Value": "hello \"world\""}],
    "ScriptMetadataMethod": [{"Address": 0xad80000, "Name": "COW.GameFacade::IsEmulator", "MethodAddress": 0x1000}],
}
tmp = tempfile.NamedTemporaryFile('w', suffix='.json', delete=False); json.dump(data, tmp); tmp.close()
fails = []
def check(c, m):
    print(('ok   ' if c else 'FAIL ') + m)
    if not c: fails.append(m)

# ---- IDA
names, cmts, funcs, qwords = {}, {}, [], []
mods = {}
def mod(n, **kw):
    m = types.ModuleType(n); m.__dict__.update(kw); sys.modules[n] = m; return m
mod('ida_kernwin', ask_file=lambda *a: tmp.name, show_wait_box=lambda *a: None, replace_wait_box=lambda *a: None,
    hide_wait_box=lambda *a: None, user_cancelled=lambda: False)
mod('ida_funcs', add_func=lambda ea: funcs.append(ea))
mod('ida_bytes', create_qword=lambda ea, n: qwords.append(ea), create_dword=lambda ea, n: None)
mod('ida_name', SN_NOWARN=1, SN_FORCE=2)
mod('ida_ida', inf_is_64bit=lambda: True)
mod('idaapi', get_imagebase=lambda: 0x10000000)
def set_name(ea, n, f): names[ea] = n; return True
def get_cmt(ea, r): return cmts.get((ea, r))
def set_cmt(ea, t, r): cmts[(ea, r)] = t
mod('idc', set_name=set_name, get_cmt=get_cmt, set_cmt=set_cmt)
runpy.run_path(os.path.join(TOOLS, 'ida_script.py'), run_name='__main__')
B = 0x10000000
check(names.get(B + 0x1000) == 'COW.GameFacade__IsEmulator', 'IDA: method named at base + RVA (%r)' % names.get(B + 0x1000))
check('List`1::Add' in (cmts.get((B + 0x1000, False)) or ''), 'IDA: shared code keeps the second name as a comment')
check(names.get(B + 0x2000) == '__c___Start_b__0', 'IDA: compiler names cleaned (%r)' % names.get(B + 0x2000))
check(names.get(B + 0xad68e18) == 'COW_GameFacade_TypeInfo' and (B + 0xad68e18) in qwords, 'IDA: TypeInfo slot named and typed')
check(names.get(B + 0xad70000) == 'StringLiteral_0' and 'world' in cmts.get((B + 0xad70000, True), ''), 'IDA: string literal named + value comment')
check(names.get(B + 0xad80000, '').startswith('Method$COW.GameFacade'), 'IDA: MethodInfo slot named')

# ---- Ghidra
class Addr(int):
    def add(self, n): return Addr(int(self) + n)
labels, fnames, fcomments, lcomments = {}, {}, {}, {}
class Fn:
    def __init__(self, a): self.a = a
    def setName(self, n, src): fnames[self.a] = n
    def getComment(self): return fcomments.get(self.a)
    def setComment(self, c): fcomments[self.a] = c
class FM:
    def getFunctionAt(self, a): return Fn(a) if a in fnames else None
class Listing:
    def setComment(self, a, kind, t): lcomments[a] = t
class Prog:
    def getImageBase(self): return Addr(0x20000000)
    def getFunctionManager(self): return FM()
    def getListing(self): return Listing()
class Mon:
    def checkCanceled(self): pass
    def setMessage(self, m): pass
def createFunction(a, n): fnames[a] = n; return Fn(a)
def createLabel(a, n, primary, src): labels[a] = n
mod('ghidra'); mod('ghidra.program'); mod('ghidra.program.model')
mod('ghidra.program.model.symbol', SourceType=types.SimpleNamespace(USER_DEFINED=1))
class F:
    def getAbsolutePath(self): return tmp.name
g = dict(askFile=lambda *a: F(), currentProgram=Prog(), createFunction=createFunction, createLabel=createLabel, monitor=Mon())
runpy.run_path(os.path.join(TOOLS, 'ghidra_script.py'), init_globals=g, run_name='__main__')
G = 0x20000000
check(fnames.get(G + 0x1000) == 'COW.GameFacade::IsEmulator', 'Ghidra: function named (%r)' % fnames.get(G + 0x1000))
check('List`1::Add' in (fcomments.get(G + 0x1000) or ''), 'Ghidra: shared code name kept as comment')
check(labels.get(G + 0xad68e18) == 'COW_GameFacade_TypeInfo' and lcomments.get(G + 0xad68e18) == 'COW.GameFacade', 'Ghidra: TypeInfo label + comment')
check(labels.get(G + 0xad70000) == 'StringLiteral_0', 'Ghidra: string literal label')
os.unlink(tmp.name)
print('all ok' if not fails else 'FAILED')
sys.exit(1 if fails else 0)
