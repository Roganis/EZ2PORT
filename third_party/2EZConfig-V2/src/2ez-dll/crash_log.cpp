/**
 * Crash logger.
 *
 * When the game dies, the one thing worth having is WHERE. This logs the faulting
 * address as an RVA of the game module - which is what a disassembly, a map file
 * or a decompilation is indexed by - plus the registers and a scan of the stack
 * for plausible return addresses inside the game, which reconstructs the call path
 * well enough to name the function that failed.
 *
 * Two hooks, deliberately:
 *   - SetUnhandledExceptionFilter catches the fatal case with full detail.
 *   - A vectored handler registered LAST sees the first chance, so a fault that
 *     some enclosing __try swallows (and turns into a silent exit or a hang) is
 *     still recorded. It logs a few and then goes quiet.
 *
 * EXCEPTION_PRIV_INSTRUCTION is ignored: the I/O board emulation raises it on
 * every IN/OUT and handles it, so it is normal traffic here, not a fault.
 */

#include "crash_log.h"

#include <windows.h>
#include <cstdio>

#include "logger.h"

namespace {

uintptr_t g_base = 0;
size_t    g_size = 0;
long      g_logged = 0;

const char* codeName(DWORD c) {
    switch (c) {
        case EXCEPTION_ACCESS_VIOLATION:      return "ACCESS_VIOLATION";
        case EXCEPTION_ILLEGAL_INSTRUCTION:   return "ILLEGAL_INSTRUCTION";
        case EXCEPTION_INT_DIVIDE_BY_ZERO:    return "INT_DIVIDE_BY_ZERO";
        case EXCEPTION_FLT_DIVIDE_BY_ZERO:    return "FLT_DIVIDE_BY_ZERO";
        case EXCEPTION_STACK_OVERFLOW:        return "STACK_OVERFLOW";
        case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: return "ARRAY_BOUNDS_EXCEEDED";
        case EXCEPTION_IN_PAGE_ERROR:         return "IN_PAGE_ERROR";
        case EXCEPTION_DATATYPE_MISALIGNMENT: return "DATATYPE_MISALIGNMENT";
        case 0xE06D7363:                      return "C++ exception";
        default:                              return "unknown";
    }
}

bool fatalCode(DWORD c) {
    switch (c) {
        case EXCEPTION_ACCESS_VIOLATION:
        case EXCEPTION_ILLEGAL_INSTRUCTION:
        case EXCEPTION_INT_DIVIDE_BY_ZERO:
        case EXCEPTION_STACK_OVERFLOW:
        case EXCEPTION_ARRAY_BOUNDS_EXCEEDED:
        case EXCEPTION_IN_PAGE_ERROR:
        case EXCEPTION_PRIV_INSTRUCTION:   // only when it reaches the FATAL path
            return true;
        default:
            return false;
    }
}

bool inGame(uintptr_t a) {
    return g_base && a >= g_base && a < g_base + g_size;
}

// Describe an address as "game+0xRVA" when it is ours, else name its module.
void describe(char* out, size_t n, uintptr_t addr) {
    if (inGame(addr)) {
        _snprintf(out, n, "game+0x%05X (VA 0x%08X)",
                  static_cast<unsigned>(addr - g_base),
                  static_cast<unsigned>(0x400000 + (addr - g_base)));
        out[n - 1] = 0;
        return;
    }
    HMODULE mod = nullptr;
    char name[MAX_PATH] = {};
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                           GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCSTR>(addr), &mod) && mod) {
        GetModuleFileNameA(mod, name, sizeof(name) - 1);
        const char* base = strrchr(name, '\\');
        base = base ? base + 1 : name;
        _snprintf(out, n, "%s+0x%X", base,
                  static_cast<unsigned>(addr - reinterpret_cast<uintptr_t>(mod)));
    } else {
        _snprintf(out, n, "0x%08X (no module)", static_cast<unsigned>(addr));
    }
    out[n - 1] = 0;
}

bool readable(const void* p, size_t n) {
    MEMORY_BASIC_INFORMATION mbi;
    if (!VirtualQuery(p, &mbi, sizeof(mbi))) return false;
    if (mbi.State != MEM_COMMIT) return false;
    const DWORD ok = PAGE_READONLY | PAGE_READWRITE | PAGE_WRITECOPY |
                     PAGE_EXECUTE_READ | PAGE_EXECUTE_READWRITE | PAGE_EXECUTE_WRITECOPY;
    if (!(mbi.Protect & ok)) return false;
    if (mbi.Protect & PAGE_GUARD) return false;
    return reinterpret_cast<uintptr_t>(p) + n <=
           reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
}

void report(PEXCEPTION_POINTERS ex, const char* tag) {
    char buf[512], where[160];
    const EXCEPTION_RECORD* r = ex->ExceptionRecord;
    const CONTEXT* c = ex->ContextRecord;

    describe(where, sizeof(where), reinterpret_cast<uintptr_t>(r->ExceptionAddress));
    _snprintf(buf, sizeof(buf), "[Crash] %s %s (0x%08X) at %s", tag,
              codeName(r->ExceptionCode), static_cast<unsigned>(r->ExceptionCode), where);
    buf[sizeof(buf) - 1] = 0;
    Logger::error(buf);

    if (r->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && r->NumberParameters >= 2) {
        _snprintf(buf, sizeof(buf), "[Crash]   %s address 0x%08X",
                  r->ExceptionInformation[0] == 0 ? "reading"
                    : (r->ExceptionInformation[0] == 1 ? "writing" : "executing"),
                  static_cast<unsigned>(r->ExceptionInformation[1]));
        buf[sizeof(buf) - 1] = 0;
        Logger::error(buf);
    }

    _snprintf(buf, sizeof(buf),
              "[Crash]   eax=%08X ebx=%08X ecx=%08X edx=%08X esi=%08X edi=%08X ebp=%08X esp=%08X",
              (unsigned)c->Eax, (unsigned)c->Ebx, (unsigned)c->Ecx, (unsigned)c->Edx,
              (unsigned)c->Esi, (unsigned)c->Edi, (unsigned)c->Ebp, (unsigned)c->Esp);
    buf[sizeof(buf) - 1] = 0;
    Logger::error(buf);

    // Poor-man's backtrace: optimised x86 has no reliable frame chain, so scan the
    // stack for values that land inside the game module. Some are stale, but the
    // sequence is normally enough to identify the call path.
    const uintptr_t* sp = reinterpret_cast<const uintptr_t*>(c->Esp);
    int found = 0;
    for (int i = 0; i < 512 && found < 12; ++i) {
        if (!readable(sp + i, sizeof(uintptr_t))) break;
        const uintptr_t v = sp[i];
        if (!inGame(v)) continue;
        describe(where, sizeof(where), v);
        _snprintf(buf, sizeof(buf), "[Crash]   stack[%3d] -> %s", i, where);
        buf[sizeof(buf) - 1] = 0;
        Logger::error(buf);
        ++found;
    }
    if (!found) Logger::error("[Crash]   (no game return addresses found on the stack)");
}

LONG WINAPI onFatal(PEXCEPTION_POINTERS ex) {
    report(ex, "FATAL");
    return EXCEPTION_CONTINUE_SEARCH;
}

LONG WINAPI onFirstChance(PEXCEPTION_POINTERS ex) {
    const DWORD code = ex->ExceptionRecord->ExceptionCode;
    // Normal traffic for the I/O emulation, and C++ throws are not crashes.
    if (code == EXCEPTION_PRIV_INSTRUCTION || code == 0xE06D7363) {
        return EXCEPTION_CONTINUE_SEARCH;
    }
    if (fatalCode(code) && g_logged < 5) {
        ++g_logged;
        report(ex, "first-chance");
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

}  // namespace

namespace CrashLog {

void install() {
    HMODULE game = GetModuleHandleA(nullptr);
    g_base = reinterpret_cast<uintptr_t>(game);
    g_size = 0;
    if (game) {
        const IMAGE_DOS_HEADER* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(game);
        const IMAGE_NT_HEADERS* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(
            reinterpret_cast<const BYTE*>(game) + dos->e_lfanew);
        g_size = nt->OptionalHeader.SizeOfImage;
    }

    SetUnhandledExceptionFilter(onFatal);
    AddVectoredExceptionHandler(0 /* last */, onFirstChance);

    char buf[128];
    _snprintf(buf, sizeof(buf), "[Crash] handler installed (game base 0x%08X, size 0x%X)",
              static_cast<unsigned>(g_base), static_cast<unsigned>(g_size));
    buf[sizeof(buf) - 1] = 0;
    Logger::info(buf);
}

}  // namespace CrashLog
