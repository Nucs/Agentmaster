// Agentmaster debug-dumps skill: decode the STOWED exceptions of a 0xC000027B (STATUS_STOWED_EXCEPTION) dump.
//
// Why this tool exists: a WinRT / XAML fail-fast raises 0xC000027B from a LATER pass (XAML's layout, its frame tick,
// its error reporting), so the faulting thread's own stack shows nothing of what went wrong (SKILL.md §5, "zero of our
// frames"). But the exception record carries the evidence itself:
//   ExceptionInformation[0] = the address of an array of POINTERS to STOWED_EXCEPTION_INFORMATION_V1 / _V2 records,
//   ExceptionInformation[1] = how many records.
// Each record holds the HRESULT, the thread that stowed it and (form 1) the stack captured WHEN THE ERROR WAS RAISED
// (RoOriginateError, XAML's error path) - the stack that leads to the cause. XAML also keeps the errors it stowed
// EARLIER in the run (non-fatal ones it recovered from) and reports them all at the fail-fast: the nested 'XAML' block
// of each record carries the time it was stowed, so the fatal record is the one stowed last, seconds before the death.
//
// Usage:  dumpstowed <dmp> <bindir> [<symcache>]
//   <dmp>       the full dump (WER LocalDumps writes one to %LOCALAPPDATA%\CrashDumps).
//   <bindir>    the folder holding the CRASHED build's PDBs, by module name (TerminalApp.dll -> TerminalApp.pdb): our
//               frames get their function, file and line from there (prove the match first: SKILL.md §2).
//   <symcache>  optional: a symstore-layout folder (<symcache>\<pdb>\<GUID><age>\<pdb>) holding Microsoft's PUBLIC
//               PDBs of the system modules (Windows.UI.Xaml.dll ...), which name their exported and internal functions.
//               A frame whose module has no PDB in either place prints as module +RVA, and the tool lists, at the end,
//               the Microsoft symbol server URL of each such module's PDB and the path it belongs at in <symcache>:
//               fetch them with curl and run the tool again.
//
// Read-only: the dump is mapped read-only; nothing is written anywhere. Build: build.bat (a DIA tool).
#define _AMD64_
#include <windows.h>
#include <dbghelp.h>
#include <dia2.h>
#include <diacreate.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#pragma comment(lib, "dbghelp.lib")

/// The DIA engine every DIA tool of this skill loads without registration (NoRegCoCreate).
/// ⚠ Hard-coded to VS 2022 Community like the other DIA tools: another edition edits this path and rebuilds.
static const wchar_t* kMsdia =
    L"C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\Common7\\IDE\\Automation\\msdia140.dll";

/// 0xC000027B: the only exception code whose parameters are stowed-exception records. Any other code is refused,
/// because its ExceptionInformation[] means something else (an AV's access type and address, a fastfail's subcode).
static const DWORD kStatusStowedException = 0xC000027B;

/// The record signatures: Windows' headers define them as the MULTI-CHARACTER constants 'SE01' / 'SE02', whose value
/// puts the first character in the HIGH byte, so the bytes in memory read "10ES" / "20ES" (seen 2026-12-05).
static const DWORD kSignatureV1 = ('S' << 24) | ('E' << 16) | ('0' << 8) | '1';
static const DWORD kSignatureV2 = ('S' << 24) | ('E' << 16) | ('0' << 8) | '2';

/// The nested-exception type XAML stamps on the records it stows: unlike the signature, its bytes in memory read
/// "XAML" in order (seen 2026-12-05), so the first character is the LOW byte.
static const DWORD kNestedXaml = 'X' | ('A' << 8) | ('M' << 16) | ('L' << 24);

/// A records count past this is not a real stowed list (a wrong exception record, a damaged dump): refused rather
/// than walked, so a garbage count never reads millions of pointers.
static const ULONG64 kMaxRecords = 64;

/// A captured stack past this many frames is damaged (RtlCaptureStackBackTrace caps far lower).
static const ULONG32 kMaxFrames = 512;

/// One captured memory range of the dump: its virtual address, size, and where its bytes sit in the file.
struct Range { ULONG64 va, size, fileRva; };
static std::vector<Range> g_ranges;

/// The mapped dump file (read-only view).
static BYTE* g_base = nullptr;

/// A module of the crashed process, with what it takes to symbolize a frame in it.
/// `pdbLeaf` and `symKey` come from the module's CodeView (RSDS) record: the PDB's file name and the symbol server's
/// key (the PDB GUID as 32 hex digits followed by the age in hex). `dia` is opened lazily, at the first frame in the
/// module, and `triedDia` keeps a module whose PDB is absent from being looked for again at every frame.
struct Module {
    ULONG64 base = 0;
    ULONG32 size = 0;
    std::wstring name;
    std::wstring pdbLeaf;
    std::wstring symKey;
    IDiaSession* dia = nullptr;
    bool triedDia = false;
    bool onAStack = false;
};
static std::vector<Module> g_mods;

/// The module that contains an address, or nullptr (a JIT page, a freed module, a damaged frame).
/// @param address a virtual address of the crashed process.
/// @returns the module, or nullptr when no module of the dump covers it.
static Module* FindModule(ULONG64 address) {
    for (auto& m : g_mods) if (address >= m.base && address < m.base + m.size) return &m;
    return nullptr;
}

/// Copies bytes of the crashed process's memory out of the dump.
/// @param va the virtual address to read.
/// @param out the buffer receiving `size` bytes.
/// @param size how many bytes; the whole span must lie in ONE captured range (the records and stacks read here are
///        small heap blocks, never split across ranges in practice).
/// @returns false when the dump did not capture that memory (a minidump, or a range the writer skipped): the caller
///          reports it and goes on with the next record.
static bool ReadMemory(ULONG64 va, void* out, ULONG64 size) {
    for (auto& r : g_ranges) if (va >= r.va && va + size <= r.va + r.size) {
        memcpy(out, g_base + r.fileRva + (va - r.va), (size_t)size);
        return true;
    }
    return false;
}

/// Opens a DIA session over one PDB file.
/// @param pdb the PDB's full path.
/// @returns the session, or nullptr when DIA cannot be created (msdia140.dll path) or the file does not load. The
///          PDB is NOT validated against the module (loadDataFromPdb takes any PDB): the match is proved beforehand
///          (SKILL.md §2), and a symbol-cache PDB is matched by its folder's key, which is the module's own GUID + age.
static IDiaSession* OpenDia(const std::wstring& pdb) {
    IDiaDataSource* source = nullptr;
    if (FAILED(NoRegCoCreate(kMsdia, __uuidof(DiaSource), __uuidof(IDiaDataSource), (void**)&source)) || !source)
        return nullptr;
    if (FAILED(source->loadDataFromPdb(pdb.c_str()))) { source->Release(); return nullptr; }
    IDiaSession* session = nullptr;
    if (FAILED(source->openSession(&session))) { source->Release(); return nullptr; }
    return session;
}

/// Names the code at an RVA: the private function with its file and line when the PDB has them (our build's PDBs),
/// else the public symbol (Microsoft's public PDBs carry only publics, and their internal functions are publics too).
/// @param dia the module's DIA session.
/// @param rva the RVA inside the module (a return address minus one, so it lands inside the CALL).
/// @param out receives "name  [file:line]  (+0xOFFSET)" or "name  (+0xOFFSET)".
/// @returns false when no symbol covers the RVA.
static bool Symbolize(IDiaSession* dia, DWORD rva, std::wstring& out) {
    IDiaSymbol* symbol = nullptr;
    bool isPublic = false;
    if (FAILED(dia->findSymbolByRVA(rva, SymTagFunction, &symbol)) || !symbol) {
        symbol = nullptr;
        if (FAILED(dia->findSymbolByRVA(rva, SymTagPublicSymbol, &symbol)) || !symbol) return false;
        isPublic = true;
    }
    BSTR name = nullptr;
    // 0x1000 = UNDNAME_NAME_ONLY: the undecorated name otherwise carries the whole signature (return type, calling
    // convention, every parameter type), which buries the name on a 140-column line. Microsoft's PDBs give even their
    // private functions decorated names (Windows.UI.Xaml.pdb, read 2026-12-05), so both kinds get the flag.
    if (FAILED(symbol->get_undecoratedNameEx(0x1000, &name)) || !name) symbol->get_name(&name);
    DWORD symbolRva = 0;
    symbol->get_relativeVirtualAddress(&symbolRva);
    std::wstring where;
    if (!isPublic) {
        IDiaEnumLineNumbers* lines = nullptr;
        if (SUCCEEDED(dia->findLinesByRVA(rva, 1, &lines)) && lines) {
            IDiaLineNumber* line = nullptr; ULONG fetched = 0;
            if (SUCCEEDED(lines->Next(1, &line, &fetched)) && fetched == 1) {
                DWORD number = 0; line->get_lineNumber(&number);
                IDiaSourceFile* file = nullptr;
                if (SUCCEEDED(line->get_sourceFile(&file)) && file) {
                    BSTR fileName = nullptr; file->get_fileName(&fileName);
                    if (fileName) { where = std::wstring(fileName) + L":" + std::to_wstring(number); SysFreeString(fileName); }
                    file->Release();
                }
                line->Release();
            }
            lines->Release();
        }
    }
    wchar_t buffer[2048];
    if (where.empty())
        swprintf(buffer, 2048, L"%s  (+0x%X)", name ? name : L"<symbol>", rva - symbolRva);
    else
        swprintf(buffer, 2048, L"%s  [%s]  (+0x%X)", name ? name : L"<symbol>", where.c_str(), rva - symbolRva);
    if (name) SysFreeString(name);
    symbol->Release();
    out = buffer;
    return true;
}

/// Opens a module's PDB at its first frame: the build's folder by module name first (our binaries), then the symbol
/// cache by the module's own GUID + age (a system module's public PDB).
/// @param m the module.
/// @param bindir the crashed build's PDB folder.
/// @param symcache the symstore-layout cache folder, or empty.
static void EnsureDia(Module& m, const std::wstring& bindir, const std::wstring& symcache) {
    if (m.triedDia) return;
    m.triedDia = true;
    std::wstring leaf = m.name;
    size_t dot = leaf.find_last_of(L'.');
    if (dot != std::wstring::npos) leaf = leaf.substr(0, dot);
    std::wstring local = bindir + L"\\" + leaf + L".pdb";
    if (GetFileAttributesW(local.c_str()) != INVALID_FILE_ATTRIBUTES) m.dia = OpenDia(local);
    if (!m.dia && !symcache.empty() && !m.pdbLeaf.empty() && !m.symKey.empty()) {
        std::wstring cached = symcache + L"\\" + m.pdbLeaf + L"\\" + m.symKey + L"\\" + m.pdbLeaf;
        if (GetFileAttributesW(cached.c_str()) != INVALID_FILE_ATTRIBUTES) m.dia = OpenDia(cached);
    }
}

/// Reads a module's CodeView record (the RSDS form every modern PE carries) into its PDB name and symbol-server key.
/// @param location the module's CvRecord location in the dump.
/// @param m receives pdbLeaf (the PDB's file name without its folder) and symKey ("<GUID as 32 hex><age in hex>").
static void ReadCodeView(const MINIDUMP_LOCATION_DESCRIPTOR& location, Module& m) {
    // RSDS layout: DWORD 'RSDS', GUID (16 bytes), DWORD age, then the PDB path as a NUL-terminated ANSI/UTF-8 string.
    if (location.DataSize < 24 || location.Rva == 0) return;
    const BYTE* cv = g_base + location.Rva;
    DWORD signature = 0; memcpy(&signature, cv, 4);
    if (signature != 0x53445352) return; // 'RSDS'; an old NB10 record has no GUID and no symbol-server key.
    GUID guid; memcpy(&guid, cv + 4, 16);
    DWORD age = 0; memcpy(&age, cv + 20, 4);
    std::string path(reinterpret_cast<const char*>(cv + 24), strnlen(reinterpret_cast<const char*>(cv + 24),
                                                                      location.DataSize - 24));
    size_t slash = path.find_last_of("\\/");
    std::string leaf = slash == std::string::npos ? path : path.substr(slash + 1);
    m.pdbLeaf.assign(leaf.begin(), leaf.end());
    wchar_t key[64];
    swprintf(key, 64, L"%08X%04X%04X%02X%02X%02X%02X%02X%02X%02X%02X%X", guid.Data1, guid.Data2, guid.Data3,
             guid.Data4[0], guid.Data4[1], guid.Data4[2], guid.Data4[3], guid.Data4[4], guid.Data4[5],
             guid.Data4[6], guid.Data4[7], age);
    m.symKey = key;
}

/// Formats a FILETIME (UTC, 100-ns ticks) as the local wall-clock time, to the millisecond.
/// @param ticks the FILETIME as one 64-bit number.
/// @returns "yyyy-MM-dd HH:mm:ss.fff" in this PC's time zone, or "?" when it does not convert.
static std::wstring LocalTimeOf(ULONG64 ticks) {
    FILETIME utc; utc.dwLowDateTime = (DWORD)ticks; utc.dwHighDateTime = (DWORD)(ticks >> 32);
    FILETIME local; SYSTEMTIME st;
    if (!FileTimeToLocalFileTime(&utc, &local) || !FileTimeToSystemTime(&local, &st)) return L"?";
    wchar_t buffer[64];
    swprintf(buffer, 64, L"%04u-%02u-%02u %02u:%02u:%02u.%03u", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute,
             st.wSecond, st.wMilliseconds);
    return buffer;
}

/// Prints one captured stack, a frame per line: module +RVA, then the symbol when the module's PDB is at hand.
/// @param stack the address of the array of frame addresses.
/// @param words how many frames.
/// @param wordSize the size of one frame address (8 on x64; anything else is reported and skipped).
/// @param bindir the crashed build's PDB folder.
/// @param symcache the symbol cache folder, or empty.
static void PrintStack(ULONG64 stack, ULONG32 words, ULONG32 wordSize, const std::wstring& bindir,
                       const std::wstring& symcache) {
    if (wordSize != 8) { wprintf(L"    (a stack of %u-byte words: not an x64 record, skipped)\n", wordSize); return; }
    if (words == 0 || words > kMaxFrames) { wprintf(L"    (%u frames: no usable stack)\n", words); return; }
    std::vector<ULONG64> frames(words);
    if (!ReadMemory(stack, frames.data(), (ULONG64)words * 8)) {
        wprintf(L"    (the stack at 0x%llX is not in the dump)\n", (unsigned long long)stack);
        return;
    }
    for (ULONG32 i = 0; i < words; ++i) {
        ULONG64 address = frames[i];
        Module* m = FindModule(address);
        if (!m) { wprintf(L"    #%02u  0x%016llX  (no module)\n", i, (unsigned long long)address); continue; }
        m->onAStack = true;
        EnsureDia(*m, bindir, symcache);
        // Every captured frame is a return address, the first one included (the capture's own caller): step back
        // one byte so the RVA lands inside the CALL instruction, whose line is the one that made the call.
        DWORD rva = (DWORD)(address - m->base);
        DWORD callRva = rva > 0 ? rva - 1 : rva;
        std::wstring symbol;
        if (m->dia && Symbolize(m->dia, callRva, symbol))
            wprintf(L"    #%02u  %-32s +0x%07X  %s\n", i, m->name.c_str(), rva, symbol.c_str());
        else
            wprintf(L"    #%02u  %-32s +0x%07X\n", i, m->name.c_str(), rva);
    }
}

/// Entry point: maps the dump, reads its memory ranges, modules and exception record, then decodes and prints every
/// stowed-exception record with its captured stack.
/// @param argc the argument count.
/// @param argv dumpstowed <dmp> <bindir> [<symcache>].
/// @returns 0 when every record was read; 1 when the dump cannot be mapped or holds no stowed exception; 2 on a
///          usage error.
int wmain(int argc, wchar_t** argv) {
    if (argc < 3) {
        wprintf(L"usage: dumpstowed <dmp> <bindir> [<symcache>]\n"
                L"  <dmp>       a full dump of a 0xC000027B (stowed exception) crash\n"
                L"  <bindir>    the crashed build's PDBs, by module name (TerminalApp.dll -> TerminalApp.pdb)\n"
                L"  <symcache>  optional: Microsoft's public PDBs in symstore layout (<pdb>\\<GUID><age>\\<pdb>);\n"
                L"              the tool prints the URL and the cache path of every PDB a stack needs and lacks\n");
        return 2;
    }
    CoInitialize(nullptr);
    HANDLE file = CreateFileW(argv[1], GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) { wprintf(L"cannot open %s (error %lu)\n", argv[1], GetLastError()); return 1; }
    HANDLE mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
    g_base = mapping ? (BYTE*)MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0) : nullptr;
    if (!g_base) { wprintf(L"cannot map %s (error %lu)\n", argv[1], GetLastError()); return 1; }
    std::wstring bindir = argv[2];
    std::wstring symcache = argc >= 4 ? argv[3] : L"";

    // The memory the dump captured: a full dump lists it in Memory64List (one blob, ranges back to back), a minidump
    // in MemoryList (each range its own RVA). The records and stacks live on the heap: a minidump usually lacks them.
    {
        void* stream = nullptr; ULONG size = 0; MINIDUMP_DIRECTORY* dir = nullptr;
        if (MiniDumpReadDumpStream(g_base, Memory64ListStream, &dir, &stream, &size)) {
            auto* list = (MINIDUMP_MEMORY64_LIST*)stream;
            ULONG64 rva = list->BaseRva;
            for (ULONG64 i = 0; i < list->NumberOfMemoryRanges; ++i) {
                g_ranges.push_back({ list->MemoryRanges[i].StartOfMemoryRange, list->MemoryRanges[i].DataSize, rva });
                rva += list->MemoryRanges[i].DataSize;
            }
        } else if (MiniDumpReadDumpStream(g_base, MemoryListStream, &dir, &stream, &size)) {
            auto* list = (MINIDUMP_MEMORY_LIST*)stream;
            for (ULONG32 i = 0; i < list->NumberOfMemoryRanges; ++i) {
                auto& d = list->MemoryRanges[i];
                g_ranges.push_back({ d.StartOfMemoryRange, d.Memory.DataSize, d.Memory.Rva });
            }
        }
    }

    // The modules, each with its PDB's name and symbol-server key from its CodeView record.
    {
        void* stream = nullptr; ULONG size = 0; MINIDUMP_DIRECTORY* dir = nullptr;
        if (MiniDumpReadDumpStream(g_base, ModuleListStream, &dir, &stream, &size)) {
            auto* list = (MINIDUMP_MODULE_LIST*)stream;
            for (ULONG32 i = 0; i < list->NumberOfModules; ++i) {
                auto& d = list->Modules[i];
                auto* nameString = (MINIDUMP_STRING*)(g_base + d.ModuleNameRva);
                std::wstring full(nameString->Buffer, nameString->Length / 2);
                size_t slash = full.find_last_of(L"\\/");
                Module m;
                m.base = d.BaseOfImage;
                m.size = d.SizeOfImage;
                m.name = slash == std::wstring::npos ? full : full.substr(slash + 1);
                ReadCodeView(d.CvRecord, m);
                g_mods.push_back(m);
            }
        }
    }

    // The exception record: refuse anything but a stowed exception, whose two parameters are the records' array and
    // count.
    ULONG64 arrayAddress = 0, count = 0;
    {
        void* stream = nullptr; ULONG size = 0; MINIDUMP_DIRECTORY* dir = nullptr;
        if (!MiniDumpReadDumpStream(g_base, ExceptionStream, &dir, &stream, &size)) {
            wprintf(L"no exception stream: not a crash dump (a hang dump? use hangwalk)\n");
            return 1;
        }
        auto* exception = (MINIDUMP_EXCEPTION_STREAM*)stream;
        auto& record = exception->ExceptionRecord;
        wprintf(L"faulting thread 0x%X  code 0x%08X\n", exception->ThreadId, record.ExceptionCode);
        if (record.ExceptionCode != kStatusStowedException || record.NumberParameters < 2) {
            wprintf(L"not a stowed exception (0xC000027B with 2 parameters): use dumpexc\n");
            return 1;
        }
        arrayAddress = record.ExceptionInformation[0];
        count = record.ExceptionInformation[1];
    }
    wprintf(L"%llu stowed record(s) at 0x%llX\n", (unsigned long long)count, (unsigned long long)arrayAddress);
    if (count == 0 || count > kMaxRecords) { wprintf(L"(a count of %llu is not a stowed list)\n", count); return 1; }
    std::vector<ULONG64> records((size_t)count);
    if (!ReadMemory(arrayAddress, records.data(), count * 8)) {
        wprintf(L"the records' array is not in the dump (a minidump? a full dump holds it)\n");
        return 1;
    }

    for (ULONG64 i = 0; i < count; ++i) {
        // Read the V2 size whatever the header says: a V1 record is 0x28 bytes and its fields past that are left
        // unread below (the signature decides), and the 0x38-byte read stays inside the heap block in practice.
        BYTE raw[0x38] = {};
        wprintf(L"\n=== record %llu at 0x%llX\n", (unsigned long long)(i + 1), (unsigned long long)records[(size_t)i]);
        if (!ReadMemory(records[(size_t)i], raw, sizeof(raw)) && !ReadMemory(records[(size_t)i], raw, 0x28)) {
            wprintf(L"    (not in the dump)\n");
            continue;
        }
        DWORD headerSize = 0, signature = 0, result = 0, formAndThread = 0;
        memcpy(&headerSize, raw + 0, 4);
        memcpy(&signature, raw + 4, 4);
        memcpy(&result, raw + 8, 4);
        memcpy(&formAndThread, raw + 12, 4);
        if (signature != kSignatureV1 && signature != kSignatureV2) {
            wprintf(L"    (signature 0x%08X is neither SE01 nor SE02: not a stowed record)\n", signature);
            continue;
        }
        DWORD form = formAndThread & 3;
        // The header declares `ExceptionForm : 2; ThreadId : 30`, but the field holds the thread id itself (Windows
        // keeps a thread id's low two bits zero) with the form ORed into those bits: read 2026-12-05, the faulting
        // thread 0x172AC stored as 0x172AD, and the nested XAML block named 0x172AC plainly.
        DWORD thread = formAndThread & ~3u;
        wprintf(L"    HRESULT 0x%08X  thread 0x%X  form %u  (%s, %u bytes)\n", result, thread, form,
                signature == kSignatureV2 ? L"SE02" : L"SE01", headerSize);
        if (signature == kSignatureV2 && headerSize >= 0x38) {
            DWORD nestedType = 0; ULONG64 nested = 0;
            memcpy(&nestedType, raw + 40, 4);
            memcpy(&nested, raw + 48, 8);
            if (nestedType == kNestedXaml && nested) {
                // XAML's nested block (read 2026-12-05): the FILETIME it was stowed, the thread, the frame count.
                BYTE xaml[16] = {};
                if (ReadMemory(nested, xaml, sizeof(xaml))) {
                    ULONG64 when = 0; DWORD xamlThread = 0, xamlFrames = 0;
                    memcpy(&when, xaml, 8); memcpy(&xamlThread, xaml + 8, 4); memcpy(&xamlFrames, xaml + 12, 4);
                    wprintf(L"    stowed by XAML at %s (local), thread 0x%X, %u frames\n", LocalTimeOf(when).c_str(),
                            xamlThread, xamlFrames);
                }
            } else if (nestedType != 0) {
                wprintf(L"    nested type 0x%08X at 0x%llX\n", nestedType, (unsigned long long)nested);
            }
        }
        if (form == 1) {
            ULONG64 exceptionAddress = 0, stack = 0; DWORD wordSize = 0, words = 0;
            memcpy(&exceptionAddress, raw + 16, 8);
            memcpy(&wordSize, raw + 24, 4);
            memcpy(&words, raw + 28, 4);
            memcpy(&stack, raw + 32, 8);
            if (exceptionAddress) {
                Module* m = FindModule(exceptionAddress);
                wprintf(L"    exception address 0x%llX (%s +0x%llX)\n", (unsigned long long)exceptionAddress,
                        m ? m->name.c_str() : L"no module", m ? (unsigned long long)(exceptionAddress - m->base) : 0ull);
            }
            wprintf(L"    the stack when it was stowed (%u frames):\n", words);
            PrintStack(stack, words, wordSize, bindir, symcache);
        } else if (form == 2) {
            // Form 2 carries a message instead of a stack.
            ULONG64 text = 0; memcpy(&text, raw + 16, 8);
            wchar_t message[1025] = {};
            if (text && ReadMemory(text, message, 1024 * sizeof(wchar_t))) {
                message[1024] = 0;
                wprintf(L"    error text: %s\n", message);
            } else {
                wprintf(L"    error text at 0x%llX (not in the dump)\n", (unsigned long long)text);
            }
        }
    }

    // What would name the frames still printed as +RVA: each such module's public PDB on Microsoft's symbol server.
    bool header = false;
    for (auto& m : g_mods) {
        if (!m.onAStack || m.dia || m.pdbLeaf.empty() || m.symKey.empty()) continue;
        if (!header) { wprintf(L"\n--- PDBs the stacks need and lack (fetch each URL to the path under <symcache>) ---\n"); header = true; }
        wprintf(L"  %s\n    https://msdl.microsoft.com/download/symbols/%s/%s/%s\n    <symcache>\\%s\\%s\\%s\n",
                m.name.c_str(), m.pdbLeaf.c_str(), m.symKey.c_str(), m.pdbLeaf.c_str(), m.pdbLeaf.c_str(),
                m.symKey.c_str(), m.pdbLeaf.c_str());
    }
    return 0;
}
