// Agentmaster: minimal DIA symbolizer. Maps an RVA in a module to function + source:line.
// Usage: diasym.exe <pdb-path> <rva-hex> [more-rva-hex...]
// An RVA no function covers is named as a public or data symbol instead (a vtable names an object's class).
//        diasym.exe <pdb-path> --find <pattern>   (list the functions whose name matches a * / ? wildcard pattern)
#include <windows.h>
#include <dia2.h>
#include <diacreate.h>
#include <cstdio>
#include <cwchar>
#include <cstdlib>

static const wchar_t* kMsdia =
    L"C:\\Program Files\\Microsoft Visual Studio\\2022\\Community\\Common7\\IDE\\Automation\\msdia140.dll";

static void symbolize(IDiaSession* session, DWORD rva) {
    wprintf(L"\n=== RVA 0x%06X ===\n", rva);

    IDiaSymbol* fn = nullptr;
    if (SUCCEEDED(session->findSymbolByRVA(rva, SymTagFunction, &fn)) && fn) {
        BSTR name = nullptr;
        if (SUCCEEDED(fn->get_name(&name)) && name) {
            wprintf(L"Function : %s\n", name);
            SysFreeString(name);
        }
        DWORD undecOpts = 0; // UNDNAME_COMPLETE
        BSTR undec = nullptr;
        if (SUCCEEDED(fn->get_undecoratedNameEx(undecOpts, &undec)) && undec) {
            wprintf(L"Undecor. : %s\n", undec);
            SysFreeString(undec);
        }
        ULONGLONG len = 0; fn->get_length(&len);
        DWORD fnRva = 0; fn->get_relativeVirtualAddress(&fnRva);
        wprintf(L"FuncRVA  : 0x%06X  len=0x%llX  (offset into fn: 0x%llX)\n",
                fnRva, (unsigned long long)len, (unsigned long long)(rva - fnRva));
        fn->Release();
    } else {
        wprintf(L"Function : <not found>\n");
        // Agentmaster (2026-12-05): no function covers the RVA, so it may be DATA - a C++ object's first 8 bytes are
        // its vtable pointer, and naming that vtable ("CTextBlock::`vftable'") names the object's class, which is
        // how a crashed element is identified from a full dump (SKILL.md §5b). A public symbol (Microsoft's PDBs
        // keep every vftable and global as one) or a data symbol (our own PDBs) answers it; the offset shows how
        // far into the symbol the RVA falls (a vftable of a class with several bases has one table per base).
        static const enum SymTagEnum kDataTags[] = { SymTagPublicSymbol, SymTagData };
        for (const auto tag : kDataTags) {
            IDiaSymbol* data = nullptr;
            if (FAILED(session->findSymbolByRVA(rva, tag, &data)) || !data) {
                continue;
            }
            BSTR name = nullptr;
            // 0x1000 = UNDNAME_NAME_ONLY: a vftable's full undecoration adds the storage class and qualifiers.
            if (FAILED(data->get_undecoratedNameEx(0x1000, &name)) || !name) {
                data->get_name(&name);
            }
            DWORD dataRva = 0; data->get_relativeVirtualAddress(&dataRva);
            wprintf(L"%s : %s  (offset into it: 0x%X)\n", tag == SymTagPublicSymbol ? L"Public  " : L"Data    ",
                    name ? name : L"<unnamed>", rva - dataRva);
            if (name) SysFreeString(name);
            data->Release();
            break;
        }
    }

    IDiaEnumLineNumbers* lines = nullptr;
    if (SUCCEEDED(session->findLinesByRVA(rva, 1, &lines)) && lines) {
        IDiaLineNumber* line = nullptr;
        ULONG celt = 0;
        while (SUCCEEDED(lines->Next(1, &line, &celt)) && celt == 1) {
            DWORD num = 0; line->get_lineNumber(&num);
            IDiaSourceFile* src = nullptr;
            if (SUCCEEDED(line->get_sourceFile(&src)) && src) {
                BSTR fname = nullptr;
                if (SUCCEEDED(src->get_fileName(&fname)) && fname) {
                    wprintf(L"Source   : %s:%u\n", fname, num);
                    SysFreeString(fname);
                }
                src->Release();
            }
            line->Release();
        }
        lines->Release();
    } else {
        wprintf(L"Source   : <no line info>\n");
    }
}

int wmain(int argc, wchar_t** argv) {
    if (argc < 3) { wprintf(L"usage: diasym <pdb> <rva-hex> [rva-hex...]\n       diasym <pdb> --find <pattern>\n"); return 2; }
    HRESULT hr = CoInitialize(nullptr);

    IDiaDataSource* source = nullptr;
    hr = NoRegCoCreate(kMsdia, __uuidof(DiaSource), __uuidof(IDiaDataSource), (void**)&source);
    if (FAILED(hr) || !source) { wprintf(L"NoRegCoCreate failed 0x%08X\n", hr); return 1; }

    hr = source->loadDataFromPdb(argv[1]);
    if (FAILED(hr)) { wprintf(L"loadDataFromPdb('%s') failed 0x%08X\n", argv[1], hr); return 1; }

    IDiaSession* session = nullptr;
    hr = source->openSession(&session);
    if (FAILED(hr) || !session) { wprintf(L"openSession failed 0x%08X\n", hr); return 1; }

    // Agentmaster (2026-12-05): `diasym <pdb> --find <pattern>` lists every function whose name matches a DIA wildcard
    // pattern (* and ?, case-insensitive, matched against the undecorated qualified name, e.g.
    // "DirectUI::ToolTipService::OnOwner*"), with its RVA and length - the way to find a framework function to
    // disassemble (dumpbin /disasm /range:<base+rva>,<base+rva+len>) when no crash stack names it.
    if (argc >= 4 && wcscmp(argv[2], L"--find") == 0) {
        IDiaSymbol* global = nullptr;
        if (FAILED(session->get_globalScope(&global)) || !global) { wprintf(L"no global scope\n"); return 1; }
        IDiaEnumSymbols* found = nullptr;
        if (SUCCEEDED(global->findChildren(SymTagFunction, argv[3], nsCaseInRegularExpression, &found)) && found) {
            IDiaSymbol* fn = nullptr;
            ULONG fetched = 0;
            while (SUCCEEDED(found->Next(1, &fn, &fetched)) && fetched == 1) {
                BSTR name = nullptr;
                fn->get_name(&name);
                DWORD fnRva = 0; fn->get_relativeVirtualAddress(&fnRva);
                ULONGLONG len = 0; fn->get_length(&len);
                wprintf(L"0x%06X  len=0x%llX  %s\n", fnRva, (unsigned long long)len, name ? name : L"<unnamed>");
                if (name) SysFreeString(name);
                fn->Release();
            }
            found->Release();
        }
        global->Release();
        session->Release();
        source->Release();
        CoUninitialize();
        return 0;
    }

    for (int i = 2; i < argc; ++i) {
        DWORD rva = (DWORD)wcstoul(argv[i], nullptr, 16);
        symbolize(session, rva);
    }

    session->Release();
    source->Release();
    CoUninitialize();
    return 0;
}
