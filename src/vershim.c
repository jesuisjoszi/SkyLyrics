// Windows: SkyLyrics loads as the game's version.dll. Hytale ships no version.dll and imports one,
// so Windows takes ours from the game folder first (like Aurora's opengl32.dll). The game's own
// SDL3.dll stays untouched, so the launcher's file check passes and game updates go through.
// The game finds SDL functions with GetProcAddress; we answer that call for the hooked names.
// The same DLL still works as the old SDL3.dll proxy; from there it moves itself to version.dll.
#ifdef _WIN32
#include <windows.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <wchar.h>
#include "skylyrics.h"

void sl_set_real(HMODULE sdl);   // proxy.c: the game's SDL3 module
const char *sl_version(void);    // proxy.c

// The hooked SDL functions (proxy.c / input.c); only their addresses are needed here.
#define HOOK_LIST(X) X(SDL_GL_SwapWindow) X(SDL_GL_GetProcAddress) X(SDL_PollEvent) X(SDL_PeepEvents) \
    X(SDL_GetKeyboardState) X(SDL_GetMouseState) X(SDL_GetGlobalMouseState) X(SDL_GetRelativeMouseState) \
    X(SDL_SetWindowRelativeMouseMode) X(SDL_SetWindowMouseGrab) X(SDL_GetWindowSizeInPixels)
#define X(n) extern void n(void);
HOOK_LIST(X)
#undef X
#define X(n) { #n, (FARPROC)(void *)n },
static const struct { const char *name; FARPROC fn; } HOOKS[] = { HOOK_LIST(X) };
#undef X

// Marker export so install.ps1 / setup.ps1 can tell our version.dll from another mod's.
const char *SkyLyricsShim(void);
const char *SkyLyricsShim(void) { return sl_version(); }

// ---------------------------------------------------------------- version.dll exports
// Every version.dll call goes on to Windows' own. All arguments are integers / pointers, so one
// eight-argument shape fits each (unused ones are just passed along).
typedef uintptr_t (*VFN)(uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t, uintptr_t);

static FARPROC sys_version(const char *name)
{
    static HMODULE sys;
    if (!sys) {
        wchar_t p[MAX_PATH];
        UINT n = GetSystemDirectoryW(p, MAX_PATH - 16);
        if (!n || n >= MAX_PATH - 16) return NULL;
        wcscat(p, L"\\version.dll");
        sys = LoadLibraryW(p);
        if (!sys) return NULL;
    }
    return GetProcAddress(sys, name);
}

#define VWRAP(name) \
    uintptr_t sl_##name(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d, uintptr_t e, uintptr_t f, uintptr_t g, uintptr_t h); \
    uintptr_t sl_##name(uintptr_t a, uintptr_t b, uintptr_t c, uintptr_t d, uintptr_t e, uintptr_t f, uintptr_t g, uintptr_t h) \
    { \
        static VFN fn; \
        if (!fn) fn = (VFN)(void *)sys_version(#name); \
        if (!fn) { SetLastError(ERROR_PROC_NOT_FOUND); return 0; } \
        return fn(a, b, c, d, e, f, g, h); \
    }
VWRAP(GetFileVersionInfoA) VWRAP(GetFileVersionInfoByHandle) VWRAP(GetFileVersionInfoExA) VWRAP(GetFileVersionInfoExW)
VWRAP(GetFileVersionInfoSizeA) VWRAP(GetFileVersionInfoSizeExA) VWRAP(GetFileVersionInfoSizeExW) VWRAP(GetFileVersionInfoSizeW)
VWRAP(GetFileVersionInfoW) VWRAP(VerFindFileA) VWRAP(VerFindFileW) VWRAP(VerInstallFileA) VWRAP(VerInstallFileW)
VWRAP(VerQueryValueA) VWRAP(VerQueryValueW)

// ---------------------------------------------------------------- which file are we
static HMODULE self_module(void)
{
    HMODULE m = NULL;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCWSTR)(void *)self_module, &m);
    return m;
}

static bool loaded_as(const wchar_t *file)
{
    wchar_t p[MAX_PATH];
    if (!GetModuleFileNameW(self_module(), p, MAX_PATH)) return false;
    const wchar_t *base = wcsrchr(p, L'\\');
    return !_wcsicmp(base ? base + 1 : p, file);
}

// ---------------------------------------------------------------- GetProcAddress hook
static FARPROC WINAPI hk_GetProcAddress(HMODULE m, LPCSTR name)
{
    FARPROC f = GetProcAddress(m, name);
    if (!f || (uintptr_t)name >> 16 == 0 || strncmp(name, "SDL_", 4)) return f;   // ordinals, other names
    // the old SDL3.dll proxy still in place (SDL3_real.dll loaded): it hooks by itself
    if (m != GetModuleHandleW(L"SDL3.dll") || GetModuleHandleW(L"SDL3_real.dll")) return f;
    for (size_t i = 0; i < sizeof HOOKS / sizeof *HOOKS; i++)
        if (!strcmp(name, HOOKS[i].name)) { sl_set_real(m); return HOOKS[i].fn; }
    return f;
}

// Points the game exe's GetProcAddress import at hk_GetProcAddress. DllMain-safe: no loading.
static bool patch_exe(void)
{
    unsigned char *base = (unsigned char *)GetModuleHandleW(NULL);
    IMAGE_NT_HEADERS *nt = (IMAGE_NT_HEADERS *)(base + ((IMAGE_DOS_HEADER *)base)->e_lfanew);
    IMAGE_DATA_DIRECTORY dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
    if (!dir.VirtualAddress) return false;
    for (IMAGE_IMPORT_DESCRIPTOR *d = (IMAGE_IMPORT_DESCRIPTOR *)(base + dir.VirtualAddress); d->Name; d++) {
        if (_stricmp((char *)base + d->Name, "KERNEL32.dll") || !d->OriginalFirstThunk) continue;
        IMAGE_THUNK_DATA *names = (IMAGE_THUNK_DATA *)(base + d->OriginalFirstThunk), *iat = (IMAGE_THUNK_DATA *)(base + d->FirstThunk);
        for (; names->u1.AddressOfData; names++, iat++) {
            if (IMAGE_SNAP_BY_ORDINAL(names->u1.Ordinal)) continue;
            IMAGE_IMPORT_BY_NAME *ibn = (IMAGE_IMPORT_BY_NAME *)(base + names->u1.AddressOfData);
            if (strcmp((char *)ibn->Name, "GetProcAddress")) continue;
            DWORD old;
            if (!VirtualProtect(&iat->u1.Function, sizeof iat->u1.Function, PAGE_READWRITE, &old)) return false;
            iat->u1.Function = (ULONG_PTR)(void *)hk_GetProcAddress;
            VirtualProtect(&iat->u1.Function, sizeof iat->u1.Function, old, &old);
            return true;
        }
    }
    return false;
}

static int g_patched = -1;   // -1 = not tried (not version.dll / not the game), 0 = failed, 1 = done

void sl_shim_attach(void)   // DllMain, process attach
{
    if (!loaded_as(L"version.dll")) return;
    wchar_t exe[MAX_PATH];
    if (!GetModuleFileNameW(NULL, exe, MAX_PATH)) return;
    const wchar_t *base = wcsrchr(exe, L'\\');
    if (_wcsicmp(base ? base + 1 : exe, L"HytaleClient.exe")) return;   // only the game itself
    g_patched = patch_exe();
}

// ---------------------------------------------------------------- old layout -> version.dll
static bool file_has(const wchar_t *path, const char *marker)
{
    FILE *f = _wfopen(path, L"rb");
    if (!f) return false;
    static char buf[1 << 16];
    size_t ml = strlen(marker), n, keep = 0;
    bool hit = false;
    while (!hit && (n = fread(buf + keep, 1, sizeof buf - keep, f)) > 0) {
        n += keep;
        for (size_t i = 0; i + ml <= n && !hit; i++) hit = !memcmp(buf + i, marker, ml);
        keep = n >= ml ? ml - 1 : n;
        memmove(buf, buf + n - keep, keep);
    }
    fclose(f);
    return hit;
}

// Running as the old SDL3.dll proxy (SDL3_real.dll next to us): copy ourselves to version.dll and
// put the game's SDL3.dll back, by renames (allowed while loaded). This session keeps running as it
// is; from the next start the game files are original. Nothing is deleted: our old files go to
// Client\skylyrics-old\. Called once, on the first frame (never from DllMain).
static void migrate(void)
{
    wchar_t self[MAX_PATH], dir[MAX_PATH], real[MAX_PATH], ver[MAX_PATH], tmp[MAX_PATH], old[MAX_PATH], aside[MAX_PATH];
    if (!GetModuleFileNameW(self_module(), self, MAX_PATH)) return;
    wcscpy(dir, self);
    wchar_t *slash = wcsrchr(dir, L'\\');
    if (!slash) return;
    slash[1] = 0;
    _snwprintf(real, MAX_PATH, L"%lsSDL3_real.dll", dir);
    _snwprintf(ver, MAX_PATH, L"%lsversion.dll", dir);
    _snwprintf(tmp, MAX_PATH, L"%lsversion.skylyrics-new.dll", dir);
    _snwprintf(old, MAX_PATH, L"%lsskylyrics-old", dir);
    if (GetFileAttributesW(real) == INVALID_FILE_ATTRIBUTES) return;
    unsigned long long tick = GetTickCount64();
    if (GetFileAttributesW(ver) != INVALID_FILE_ATTRIBUTES) {
        if (!file_has(ver, "SkyLyricsShim")) { sl_log("a version.dll of another mod is there: SkyLyrics stays as SDL3.dll (Hytale updates are blocked until you uninstall it)"); return; }
        CreateDirectoryW(old, NULL);
        _snwprintf(aside, MAX_PATH, L"%ls\\version-%llu.dll", old, tick);
        if (!MoveFileExW(ver, aside, 0)) return;
    }
    if (!CopyFileW(self, tmp, FALSE) || !MoveFileExW(tmp, ver, MOVEFILE_REPLACE_EXISTING)) { sl_log("could not write version.dll (%lu)", GetLastError()); return; }
    CreateDirectoryW(old, NULL);
    _snwprintf(aside, MAX_PATH, L"%ls\\SDL3-proxy-%llu.dll", old, tick);
    if (!MoveFileExW(self, aside, 0)) { sl_log("could not move the SDL3.dll proxy (%lu)", GetLastError()); return; }
    if (!MoveFileExW(real, self, 0)) {   // put the proxy back: the game must find an SDL3.dll
        sl_log("could not restore the game's SDL3.dll (%lu)", GetLastError());
        MoveFileExW(aside, self, 0);
        return;
    }
    wchar_t rec[MAX_PATH], recOld[MAX_PATH];
    _snwprintf(rec, MAX_PATH, L"%ls.skylyrics-install.json", dir);
    _snwprintf(recOld, MAX_PATH, L"%ls\\skylyrics-install-%llu.json", old, tick);
    MoveFileExW(rec, recOld, 0);
    FILE *f = _wfopen(rec, L"wb");
    if (f) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        fprintf(f, "{\n    \"Owner\":  \"SkyLyrics\",\n    \"Version\":  \"%s\",\n    \"Layout\":  \"version\",\n"
                   "    \"InstalledHash\":  \"\",\n    \"Date\":  \"%04d-%02d-%02d %02d:%02d:%02d\"\n}\n",
                sl_version(), t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
        fclose(f);
    }
    sl_log("moved to version.dll: the game's own SDL3.dll is back, so Hytale updates work");
}

void sl_shim_start(void)   // first frame: the log may be written now
{
    if (g_patched == 0) sl_log("version.dll: the game's GetProcAddress import was not found, SkyLyrics stays off");
    if (loaded_as(L"SDL3.dll")) migrate();
}
#endif
