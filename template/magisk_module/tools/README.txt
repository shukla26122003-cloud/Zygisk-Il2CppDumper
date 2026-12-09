Files in each dump folder (Download/dumps-zygisk/<package>/<version>_<time>/):

dump.cs                 classes, fields (offsets), methods (RVA, file offset)
script.json             methods + TypeInfo slots + string literal slots + MethodInfo slots (addresses are RVAs)
il2cpp_structs.h        C structs with real offsets and sizes (IDA: File > Load file > Parse C header; ReClass)
global-metadata.dat     decrypted metadata from memory (when found): use with Il2CppDumper / Il2CppInspector
libil2cpp_base_0x...so  memory image of the library: Il2CppDumper asks for the dump address -> the hex in the name
info.txt                build-id, counts, what was found

IDA:     File > Script file > ida_script.py, pick script.json
Ghidra:  Script Manager > ghidra_script.py, pick script.json
Il2CppDumper on the memory files: Il2CppDumper.exe libil2cpp_base_0x....so global-metadata.dat out\
         (answer the dump-address question with the hex from the file name)
