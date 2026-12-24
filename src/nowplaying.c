// Runs the helper hidden (skylyrics-helper.ps1 on Windows, skylyrics-helper.py on Linux) and keeps the
// current lyric set and playback clock. A reader thread parses the helper's stdout; the
// render thread only asks np_current() each frame (one uncontended lock, no allocation).
#include "skylyrics.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <errno.h>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
extern char **environ;
#endif

typedef struct { int ms; int off; int woff, wn; } Line;   // wn = word times (0 = none)
typedef struct { Line *l; int n, cap; wchar_t *t; int tlen, tcap; int *w; int wlen, wcap; } Set;

static CRITICAL_SECTION g_cs;
static Set g_cur, g_pend;          // g_pend is filled by the reader thread, swapped in on 'E'
static unsigned g_serial;
static long long g_pos;            // ms, as last reported
static double g_posAt;             // now_ms() when reported
static int g_playing;
static long long g_dur;             // song length in ms, 0 = unknown
static wchar_t g_track[256];       // "Artist – Title", empty when nothing plays
static wchar_t g_title[256], g_artist[256], g_art[MAX_PATH];
static unsigned g_infoSerial;      // bumps on a new track or cover
static volatile LONG g_found;      // np_found
static double g_qpcToMs;
#ifdef _WIN32
static HANDLE g_job;
#endif
static volatile LONG g_started;
static volatile LONG g_upd;           // update news code for the render thread (0 = none)
static wchar_t g_updVer[16];
static int g_updMode;
static char g_version[16];

static double now_ms(void)
{
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart * g_qpcToMs;
}

static void set_add(Set *s, int ms, const char *utf8, const char *words)
{
    int need = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, NULL, 0);
    if (need <= 0) need = 1;
    if (s->n == s->cap) {
        int cap = s->cap ? s->cap * 2 : 128;
        Line *l = realloc(s->l, cap * sizeof *l);
        if (!l) return;
        s->l = l; s->cap = cap;
    }
    if (s->tlen + need > s->tcap) {
        int cap = s->tcap ? s->tcap : 8192;
        while (cap < s->tlen + need) cap *= 2;
        wchar_t *t = realloc(s->t, cap * sizeof *t);
        if (!t) return;
        s->t = t; s->tcap = cap;
    }
    wchar_t *dst = s->t + s->tlen;
    if (!MultiByteToWideChar(CP_UTF8, 0, utf8, -1, dst, need)) dst[0] = 0;
    s->l[s->n].ms = ms;
    s->l[s->n].off = s->tlen;
    s->l[s->n].woff = s->wlen;
    s->l[s->n].wn = 0;
    for (const char *p = words; p && *p && s->l[s->n].wn < 64;) {
        if (s->wlen == s->wcap) {
            int cap = s->wcap ? s->wcap * 2 : 1024;
            int *w = realloc(s->w, cap * sizeof *w);
            if (!w) break;
            s->w = w; s->wcap = cap;
        }
        s->w[s->wlen++] = atoi(p);
        s->l[s->n].wn++;
        p = strchr(p, ',');
        if (p) p++;
    }
    s->n++;
    s->tlen += (int)wcslen(dst) + 1;
}

// A name longer than the buffer is cut (converted whole it would give nothing at all).
static void to_wide(const char *utf8, wchar_t *out, int cap)
{
    char b[1024];
    wchar_t w[1024];
    snprintf(b, sizeof b, "%s", utf8 ? utf8 : "");
    if (!MultiByteToWideChar(CP_UTF8, 0, b, -1, w, 1024)) w[0] = 0;
    if (wcslen(w) >= (size_t)cap) w[(w[cap - 2] & 0xFC00) == 0xD800 ? cap - 2 : cap - 1] = 0;   // not half an emoji
    wcscpy(out, w);
}

static int g_logged;   // songs in the log: it holds 300 lines, a long evening must leave room for errors

static void handle_record(char *line)
{
    char *f[4] = { line, NULL, NULL, NULL };
    for (int i = 1; i < 4; i++) {
        char *tab = f[i - 1] ? strchr(f[i - 1], '\t') : NULL;
        if (!tab) break;
        *tab = 0;
        f[i] = tab + 1;
    }
    switch (line[0]) {
    case 'T': {
        char name[1024];
        name[0] = 0;
        if (f[1] && f[1][0]) _snprintf(name, sizeof name, "%s \xE2\x80\x93 %s", f[2] ? f[2] : "", f[1]);
        name[sizeof name - 1] = 0;
        g_pend.n = 0; g_pend.tlen = 0; g_pend.wlen = 0;
        EnterCriticalSection(&g_cs);
        g_cur.n = 0; g_serial++;        // old song text must not linger while we look up
        to_wide(name, g_track, 256);
        to_wide(f[1], g_title, 256);
        to_wide(f[2], g_artist, 256);
        g_art[0] = 0;
        g_infoSerial++;
        g_found = -1;
        LeaveCriticalSection(&g_cs);
        if (f[1] && f[1][0] && ++g_logged <= 100) sl_log("track: %s - %s", f[2] ? f[2] : "", f[1]);
        break;
    }
    case 'L':
        if (f[1] && f[2]) set_add(&g_pend, atoi(f[1]), f[2], f[3]);
        break;
    case 'E': {
        EnterCriticalSection(&g_cs);
        Set t = g_cur; g_cur = g_pend; g_pend = t;
        g_pend.n = 0; g_pend.tlen = 0; g_pend.wlen = 0;
        g_serial++;
        g_found = g_cur.n;
        LeaveCriticalSection(&g_cs);
        if (f[1] && atoi(f[1]) == 0 && g_title[0] && g_logged <= 100) sl_log("no lyrics found for this track");
        break;
    }
    case 'P':
        if (f[1] && f[2]) {
            long long pos = _atoi64(f[1]);
            EnterCriticalSection(&g_cs);
            g_pos = pos; g_posAt = now_ms(); g_playing = f[2][0] == '1';
            g_dur = f[3] ? _atoi64(f[3]) : 0;
            LeaveCriticalSection(&g_cs);
        }
        break;
    case 'A':   // cover art: BMP written by the helper, or empty
        EnterCriticalSection(&g_cs);
        if (!f[1] || !MultiByteToWideChar(CP_UTF8, 0, f[1], -1, g_art, MAX_PATH)) g_art[0] = 0;
        g_art[MAX_PATH - 1] = 0;
        g_infoSerial++;
        LeaveCriticalSection(&g_cs);
        break;
    case 'X':
        sl_log("helper: %s", f[1] ? f[1] : "?");
        break;
    case 'U':   // update check: code, version
        if (f[1] && f[2] && !g_upd) {
            int code = atoi(f[1]), i = 0;
            for (; i < 15 && f[2][i]; i++) g_updVer[i] = (wchar_t)(unsigned char)f[2][i];
            g_updVer[i] = 0;
            sl_log("update: %d %s", code, f[2]);
            InterlockedExchange(&g_upd, code);   // published after the version text
        }
        break;
    default:
        sl_log("helper said: %.200s", line);
    }
}

// Music pulse: the Windows output peak meter (no audio is captured), 30 times a second, only while
// "Pulse with the music" is above 0. Beat = how far the peak jumps over the running level.
static volatile LONG g_meterWant, g_meterStarted;
static volatile float g_beat;
#ifdef _WIN32
#include <objbase.h>
#include <mmdeviceapi.h>
// IAudioMeterInformation (endpointvolume.h in mingw only forward-declares it): the methods we call, in order.
typedef struct SlMeter SlMeter;
typedef struct {
    HRESULT (STDMETHODCALLTYPE *QueryInterface)(SlMeter *, REFIID, void **);
    ULONG (STDMETHODCALLTYPE *AddRef)(SlMeter *);
    ULONG (STDMETHODCALLTYPE *Release)(SlMeter *);
    HRESULT (STDMETHODCALLTYPE *GetPeakValue)(SlMeter *, float *);
} SlMeterVtbl;
struct SlMeter { const SlMeterVtbl *lpVtbl; };
static DWORD WINAPI meter(void *arg)
{
    (void)arg;
    static const GUID clsidEnum = { 0xBCDE0395, 0xE52F, 0x467C, { 0x8E, 0x3D, 0xC4, 0x57, 0x92, 0x91, 0x69, 0x2E } };
    static const GUID iidEnum = { 0xA95664D2, 0x9614, 0x4F35, { 0xA7, 0x46, 0xDE, 0x8D, 0xB6, 0x36, 0x17, 0xE6 } };
    static const GUID iidMeter = { 0xC02216F6, 0x8C67, 0x4B5B, { 0x9D, 0x00, 0xD0, 0x08, 0xE7, 0x3E, 0x00, 0x64 } };
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    IMMDeviceEnumerator *en = NULL;
    if (FAILED(CoCreateInstance(&clsidEnum, NULL, CLSCTX_ALL, &iidEnum, (void **)&en))) {
        sl_log("music pulse: no audio device list");
        return 0;
    }
    SlMeter *m = NULL;
    float avg = 0, env = 0;
    for (unsigned t = 1;; t++) {
        if (!g_meterWant) {
            g_beat = 0;
            if (m) { m->lpVtbl->Release(m); m = NULL; }
            Sleep(250);
            continue;
        }
        if (!m || t % 300 == 0) {   // every ~10 s: follow a new default output
            if (m) { m->lpVtbl->Release(m); m = NULL; }
            IMMDevice *d = NULL;
            if (SUCCEEDED(en->lpVtbl->GetDefaultAudioEndpoint(en, eRender, eMultimedia, &d))) {
                d->lpVtbl->Activate(d, &iidMeter, CLSCTX_ALL, NULL, (void **)&m);
                d->lpVtbl->Release(d);
            }
            if (!m) { g_beat = 0; Sleep(1000); continue; }
        }
        float pk = 0;
        if (FAILED(m->lpVtbl->GetPeakValue(m, &pk))) { m->lpVtbl->Release(m); m = NULL; Sleep(250); continue; }
        avg += (pk - avg) * 0.02f;              // running level (~1.5 s)
        float hit = (pk - avg * 1.15f) * 4.0f;  // a jump over it = a beat
        env = hit > env ? hit : env * 0.86f;
        g_beat = env < 0 ? 0 : env > 1 ? 1 : env;
        Sleep(33);
    }
}
#endif

void np_pulse(int on)
{
    if (g_meterWant != on) InterlockedExchange(&g_meterWant, on);
#ifdef _WIN32
    if (on && !g_meterStarted && !InterlockedExchange(&g_meterStarted, 1)) {
        HANDLE t = CreateThread(NULL, 0, meter, NULL, 0, NULL);
        if (t) CloseHandle(t);
    }
#else
    (void)g_meterStarted;   // no sound meter on Linux yet: np_beat stays 0
#endif
}

float np_beat(void) { return g_beat; }

int np_update(wchar_t *ver, int cap)
{
    if (!g_upd) return 0;   // every frame: one read, no lock
    int code = (int)InterlockedExchange(&g_upd, 0);
    int i = 0;
    for (; i < cap - 1 && g_updVer[i]; i++) ver[i] = g_updVer[i];
    ver[i] = 0;
    return code;
}

#ifdef _WIN32
// Starts the helper with only its stdout pipe inherited (not the game's other handles).
static HANDLE spawn(HANDLE *readEnd)
{
    SECURITY_ATTRIBUTES sa = { sizeof sa, NULL, TRUE };
    HANDLE rd, wr;
    if (!CreatePipe(&rd, &wr, &sa, 0)) return NULL;
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);

    SIZE_T size = 0;
    InitializeProcThreadAttributeList(NULL, 1, 0, &size);
    LPPROC_THREAD_ATTRIBUTE_LIST attrs = HeapAlloc(GetProcessHeap(), 0, size);
    STARTUPINFOEXW si;
    ZeroMemory(&si, sizeof si);
    si.StartupInfo.cb = sizeof si;
    si.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
    si.StartupInfo.hStdOutput = wr;
    si.StartupInfo.hStdError = wr;
    if (attrs && InitializeProcThreadAttributeList(attrs, 1, 0, &size)
        && UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, &wr, sizeof wr, NULL, NULL))
        si.lpAttributeList = attrs;

    wchar_t sys[MAX_PATH], helper[MAX_PATH], cmd[3 * MAX_PATH];
    GetSystemDirectoryW(sys, MAX_PATH);
    sl_path(helper, L"skylyrics-helper.ps1");
    _snwprintf(cmd, 3 * MAX_PATH,
        L"\"%ls\\WindowsPowerShell\\v1.0\\powershell.exe\" -NoProfile -NonInteractive "
        L"-ExecutionPolicy Bypass -File \"%ls\" -ParentPid %lu -UpdateMode %d -Version %hs",
        sys, helper, GetCurrentProcessId(), g_updMode, g_version);
    cmd[3 * MAX_PATH - 1] = 0;

    PROCESS_INFORMATION pi;
    BOOL ok = CreateProcessW(NULL, cmd, NULL, NULL, TRUE,
        CREATE_NO_WINDOW | CREATE_SUSPENDED | (si.lpAttributeList ? EXTENDED_STARTUPINFO_PRESENT : 0),
        NULL, NULL, &si.StartupInfo, &pi);
    if (si.lpAttributeList) DeleteProcThreadAttributeList(attrs);
    if (attrs) HeapFree(GetProcessHeap(), 0, attrs);
    CloseHandle(wr);
    if (!ok) { CloseHandle(rd); sl_log("cannot start helper (error %lu)", GetLastError()); return NULL; }
    if (g_job) AssignProcessToJobObject(g_job, pi.hProcess);  // dies with the game
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    *readEnd = rd;
    return pi.hProcess;
}
#else
// Linux: python3 skylyrics-helper.py with only the pipe as stdout / stderr (the pipe is
// close-on-exec, so the game's end never leaks). The helper quits when the game is gone.
static pid_t spawn(int *readEnd)
{
    int fd[2];
    if (pipe2(fd, O_CLOEXEC)) return 0;
    wchar_t w[MAX_PATH];
    char helper[MAX_PATH * 4], pid[16], mode[8];
    sl_path(w, L"skylyrics-helper.py");
    sl_utf8(w, -1, helper, sizeof helper);
    snprintf(pid, sizeof pid, "%d", (int)getpid());
    snprintf(mode, sizeof mode, "%d", g_updMode);
    char *argv[] = { "python3", "-I", helper, "--parent-pid", pid, "--update-mode", mode, "--version", g_version, NULL };
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 0, "/dev/null", O_RDONLY, 0);
    posix_spawn_file_actions_adddup2(&fa, fd[1], 1);
    posix_spawn_file_actions_adddup2(&fa, fd[1], 2);
    pid_t child = 0;
    int err = posix_spawnp(&child, "python3", &fa, NULL, argv, environ);
    posix_spawn_file_actions_destroy(&fa);
    close(fd[1]);
    if (err) { close(fd[0]); sl_log("cannot start python3 for the helper (error %d)", err); return 0; }
    *readEnd = fd[0];
    return child;
}
#endif

#ifdef _WIN32
static DWORD WINAPI reader(void *arg)
#else
static void *reader(void *arg)
#endif
{
    (void)arg;
    static char buf[65536];
    int fails = 0;
    for (;;) {
        double started = now_ms();
#ifdef _WIN32
        HANDLE rd = NULL;
        HANDLE proc = spawn(&rd);
#else
        int rd = -1;
        pid_t proc = spawn(&rd);
#endif
        if (proc) {
            int len = 0;
#ifdef _WIN32
            DWORD got;
            while (ReadFile(rd, buf + len, (DWORD)(sizeof buf - 1 - len), &got, NULL) && got) {
#else
            ssize_t got;
            while ((got = read(rd, buf + len, sizeof buf - 1 - len)) > 0 || (got < 0 && errno == EINTR)) {
                if (got < 0) continue;
#endif
                len += (int)got;
                buf[len] = 0;
                char *start = buf, *nl;
                while ((nl = strchr(start, '\n'))) {
                    *nl = 0;
                    if (nl > start && nl[-1] == '\r') nl[-1] = 0;
                    if (*start) handle_record(start);
                    start = nl + 1;
                }
                len = (int)(buf + len - start);
                if (len == (int)sizeof buf - 1) len = 0;   // absurd line: drop it
                memmove(buf, start, len);
            }
#ifdef _WIN32
            CloseHandle(rd);
            WaitForSingleObject(proc, 2000);
            DWORD code = 0;
            GetExitCodeProcess(proc, &code);
            CloseHandle(proc);
            sl_log("helper exited (code %lu)", code);
#else
            close(rd);
            int status = 0;
            for (int i = 0; i < 20 && waitpid(proc, &status, WNOHANG) == 0; i++) usleep(100000);
            sl_log("helper exited (code %d)", WIFEXITED(status) ? WEXITSTATUS(status) : -1);
#endif
        }
        EnterCriticalSection(&g_cs);
        g_playing = 0;
        g_cur.n = 0; g_serial++;   // "Keep it" must not hold a line of a helper that is gone
        LeaveCriticalSection(&g_cs);
        if (now_ms() - started > 60000) fails = 0;
        if (++fails >= 5) { sl_log("helper keeps failing, lyrics off until restart"); return 0; }
        Sleep(5000 * fails);
    }
}

void np_start(int updateMode, const char *version)
{
    if (InterlockedExchange(&g_started, 1)) return;
    g_updMode = updateMode;
    snprintf(g_version, sizeof g_version, "%s", version);
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    g_qpcToMs = 1000.0 / (double)f.QuadPart;
    InitializeCriticalSection(&g_cs);
#ifdef _WIN32
    g_job = CreateJobObjectW(NULL, NULL);
    if (g_job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION li;
        ZeroMemory(&li, sizeof li);
        li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(g_job, JobObjectExtendedLimitInformation, &li, sizeof li);
    }
    HANDLE t = CreateThread(NULL, 0, reader, NULL, 0, NULL);
    if (t) CloseHandle(t);
#else
    pthread_t t;
    if (!pthread_create(&t, NULL, reader, NULL)) pthread_detach(t);
#endif
}

static int line_at(double pos)   // last line started at pos, -1 = none yet (g_cs held)
{
    int idx = -1, lo = 0, hi = g_cur.n - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (g_cur.l[mid].ms <= pos) { idx = mid; lo = mid + 1; } else hi = mid - 1;
    }
    return idx;
}

static int blank_line(const wchar_t *t)   // nothing to sing: empty, or only notes / dots / dashes
{
    for (; *t; t++)
        if (*t != L' ' && *t != L'.' && *t != L'-' && *t != 0x2026 && *t != 0x266A && *t != 0x266B && *t != 0x266C) return 0;
    return 1;
}

float np_break(int offsetMs, int *intro, float *sinceMs)
{
    float r = -1;
    *intro = 0;
    *sinceMs = 0;
    if (!g_started) return -1;
    EnterCriticalSection(&g_cs);
    if (g_cur.n && g_playing) {
        double pos = (double)g_pos + (now_ms() - g_posAt) + offsetMs + 300;
        int idx = line_at(pos);
        if ((idx < 0 || blank_line(g_cur.t + g_cur.l[idx].off)) && idx + 1 < g_cur.n) {
            double start = idx < 0 ? 0 : g_cur.l[idx].ms, end = g_cur.l[idx + 1].ms;
            if (end - start >= 6000 && pos >= start) {
                r = (float)((pos - start) / (end - start));
                *intro = idx < 0;
                *sinceMs = (float)(pos - start);
            }
        }
    }
    LeaveCriticalSection(&g_cs);
    return r;
}

int np_current(int offsetMs, int keepPaused, unsigned *serial, float *progress, float *sinceMs, float *durMs)
{
    *progress = 0;
    *sinceMs = 0;
    *durMs = 0;
    if (!g_started) return -1;
    int idx = -1;
    EnterCriticalSection(&g_cs);
    *serial = g_serial;
    double pos = 0;
    if (g_cur.n && (g_playing || keepPaused)) {
        // 300 ms preroll: a line reads better slightly before it is sung.
        pos = (double)g_pos + (g_playing ? now_ms() - g_posAt : 0) + offsetMs + 300;
        idx = line_at(pos);
        // Long outro after the last line: stop showing it.
        if (idx == g_cur.n - 1 && pos - g_cur.l[idx].ms > 10000) idx = -1;
    }
    if (idx >= 0) {
        double start = g_cur.l[idx].ms;
        double end = idx + 1 < g_cur.n ? g_cur.l[idx + 1].ms : start + 5000;
        if (end - start > 8000) end = start + 8000;   // karaoke fill should not crawl over a long gap
        *sinceMs = (float)(pos - start);
        *durMs = (float)(end - start);
        *progress = end > start ? (float)((pos - start) / (end - start)) : 1.0f;
        if (*progress > 1) *progress = 1;
    }
    LeaveCriticalSection(&g_cs);
    return idx;
}

void np_track(wchar_t *buf, int cap)
{
    buf[0] = 0;
    if (!g_started) return;
    EnterCriticalSection(&g_cs);
    wcsncpy(buf, g_track, cap - 1);
    buf[cap - 1] = 0;
    LeaveCriticalSection(&g_cs);
}

void np_text(unsigned serial, int index, wchar_t *buf, int cap)
{
    buf[0] = 0;
    EnterCriticalSection(&g_cs);
    if (serial == g_serial && index >= 0 && index < g_cur.n) {
        wcsncpy(buf, g_cur.t + g_cur.l[index].off, cap - 1);
        buf[cap - 1] = 0;
    }
    LeaveCriticalSection(&g_cs);
}

int np_words(unsigned serial, int index, int *out, int max)
{
    int n = 0;
    EnterCriticalSection(&g_cs);
    if (serial == g_serial && index >= 0 && index < g_cur.n) {
        n = g_cur.l[index].wn < max ? g_cur.l[index].wn : max;
        memcpy(out, g_cur.w + g_cur.l[index].woff, n * sizeof *out);
    }
    LeaveCriticalSection(&g_cs);
    return n;
}

void np_info(wchar_t *title, wchar_t *artist, wchar_t *art, int cap, unsigned *serial, int *playing)
{
    title[0] = artist[0] = art[0] = 0;
    *serial = 0;
    *playing = 0;
    if (!g_started) return;
    EnterCriticalSection(&g_cs);
    wcsncpy(title, g_title, cap - 1);
    wcsncpy(artist, g_artist, cap - 1);
    wcsncpy(art, g_art, cap - 1);
    title[cap - 1] = artist[cap - 1] = art[cap - 1] = 0;
    *serial = g_infoSerial;
    *playing = g_playing;
    LeaveCriticalSection(&g_cs);
}

float np_song_progress(int *at, int *len)
{
    *at = *len = 0;
    if (!g_started) return -1;
    EnterCriticalSection(&g_cs);
    double pos = (double)g_pos + (g_playing ? now_ms() - g_posAt : 0.0);
    long long dur = g_dur;
    LeaveCriticalSection(&g_cs);
    if (dur <= 0) return -1;
    if (pos > dur) pos = (double)dur;
    *at = pos > 0 ? (int)pos : 0;
    *len = (int)dur;
    return (float)(pos / (double)dur);
}

int np_found(void) { return g_found; }

unsigned np_info_serial(int *playing)   // cheap per-frame check before np_info
{
    *playing = 0;
    if (!g_started) return 0;
    EnterCriticalSection(&g_cs);
    unsigned s = g_infoSerial;
    *playing = g_playing;
    LeaveCriticalSection(&g_cs);
    return s;
}

// Opens a fixed https link or a local folder in the default handler (menu buttons). Clicks only,
// never per frame. Windows: explorer.exe hands URLs to the default browser (no shell32 needed).
void np_open_url(const wchar_t *url)
{
#ifdef _WIN32
    wchar_t cmd[512];
    _snwprintf(cmd, 512, L"explorer.exe \"%ls\"", url);
    cmd[511] = 0;
    STARTUPINFOW si = { sizeof si };
    PROCESS_INFORMATION pi;
    if (CreateProcessW(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
#else
    char u[512];
    if (sl_utf8(url, -1, u, sizeof u) <= 0) return;
    // sh starts xdg-open in the background and exits at once, so waiting for it never blocks
    // and leaves no zombie (xdg-open can wait for the browser on some desktops)
    pid_t child;
    char *argv[] = { "sh", "-c", "xdg-open \"$0\" >/dev/null 2>&1 &", u, NULL };
    if (posix_spawnp(&child, "sh", NULL, NULL, argv, environ) == 0) waitpid(child, NULL, 0);
#endif
}
