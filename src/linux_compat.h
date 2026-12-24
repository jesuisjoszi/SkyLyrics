// Linux build: the small part of the Win32 API the shared SkyLyrics code uses, on top of libc,
// pthreads, dlopen and Cairo (text, loaded at run time). Implemented in linux_compat.c.
// Only what proxy.c / input.c / nowplaying.c call is here; GDI is a mini canvas, not GDI.
#pragma once
#ifndef _GNU_SOURCE
#define _GNU_SOURCE   // dladdr, pipe2 (skylyrics.h is every file's first include)
#endif
#include <dlfcn.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>
#include <wchar.h>
#include <wctype.h>

typedef int32_t LONG;
typedef uint32_t DWORD;
typedef unsigned int UINT;
typedef int BOOL;
typedef void *HMODULE;
typedef uint32_t COLORREF;
typedef struct { LONG left, top, right, bottom; } RECT;
typedef struct { LONG cx, cy; } SIZE;
typedef union { struct { uint32_t LowPart; int32_t HighPart; } u; long long QuadPart; } LARGE_INTEGER;
typedef struct { uint16_t wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds; } SYSTEMTIME;

#define TRUE 1
#define FALSE 0
#define APIENTRY
#define WINAPI
#define MAX_PATH 1024
#define CP_UTF8 65001
#define ZeroMemory(p, n) memset((p), 0, (n))
#define RGB(r, g, b) ((COLORREF)(((r) & 0xff) | (((g) & 0xff) << 8) | (((b) & 0xff) << 16)))
#define GetRValue(c) ((c) & 0xff)
#define GetGValue(c) (((c) >> 8) & 0xff)
#define GetBValue(c) (((c) >> 16) & 0xff)

// ---- strings, time, files
#define _snwprintf swprintf
#define _snprintf snprintf
#define _atoi64 atoll
#define _wcsicmp wcscasecmp
void CharUpperBuffW(wchar_t *s, DWORD n);
void CharLowerBuffW(wchar_t *s, DWORD n);
int MultiByteToWideChar(UINT cp, DWORD flags, const char *src, int srcLen, wchar_t *dst, int dstLen);
int sl_utf8(const wchar_t *src, int n, char *dst, int cap);   // n < 0 = whole string; returns bytes
FILE *_wfopen(const wchar_t *path, const wchar_t *mode);
BOOL QueryPerformanceCounter(LARGE_INTEGER *t);
BOOL QueryPerformanceFrequency(LARGE_INTEGER *f);
void GetLocalTime(SYSTEMTIME *t);
#define Sleep(ms) usleep((useconds_t)(ms) * 1000u)
#define GetProcAddress(m, name) dlsym((m), (name))

// ---- settings.ini (one section; the section name is ignored)
DWORD GetPrivateProfileStringW(const wchar_t *sec, const wchar_t *key, const wchar_t *def, wchar_t *out, DWORD cap, const wchar_t *file);
BOOL WritePrivateProfileStringW(const wchar_t *sec, const wchar_t *key, const wchar_t *val, const wchar_t *file);

// ---- locks
typedef pthread_mutex_t SRWLOCK, CRITICAL_SECTION;
#define SRWLOCK_INIT PTHREAD_MUTEX_INITIALIZER
#define AcquireSRWLockExclusive pthread_mutex_lock
#define ReleaseSRWLockExclusive pthread_mutex_unlock
#define InitializeCriticalSection(cs) pthread_mutex_init((cs), NULL)
#define EnterCriticalSection pthread_mutex_lock
#define LeaveCriticalSection pthread_mutex_unlock
#define InterlockedExchange(p, v) __atomic_exchange_n((p), (v), __ATOMIC_SEQ_CST)

// ---- keys: Windows virtual-key codes (settings.ini keeps them), read from SDL's keyboard state
#define VK_ESCAPE 0x1B
#define VK_LEFT 0x25
#define VK_UP 0x26
#define VK_RIGHT 0x27
#define VK_DOWN 0x28
#define VK_INSERT 0x2D
bool in_vk_down(int vk);   // input.c
bool in_focused(void);     // input.c: the game window has the keyboard
#define GetAsyncKeyState(vk) (in_vk_down(vk) ? (short)0x8000 : (short)0)

// ---- mini GDI over Cairo: 32-bit BGRA canvases, solid fills, one-line text
typedef struct sl_gdi *HGDIOBJ;
typedef HGDIOBJ HDC, HBITMAP, HFONT, HBRUSH;
#define FW_NORMAL 400
#define FW_SEMIBOLD 600
#define FW_BOLD 700
#define FW_BLACK 900
#define DT_CENTER 0x1
#define DT_RIGHT 0x2
#define DT_VCENTER 0x4
#define DT_SINGLELINE 0x20
#define DT_NOCLIP 0x100
#define DT_CALCRECT 0x400
#define DT_NOPREFIX 0x800
#define DT_END_ELLIPSIS 0x8000
#define TRANSPARENT 1
#define BLACK_BRUSH 4
typedef struct { DWORD biSize; LONG biWidth, biHeight; uint16_t biPlanes, biBitCount; } BITMAPINFOHEADER;
typedef struct { BITMAPINFOHEADER bmiHeader; } BITMAPINFO;
#define DIB_RGB_COLORS 0

HDC CreateCompatibleDC(HDC dc);
HBITMAP CreateDIBSection(HDC dc, const BITMAPINFO *bi, UINT usage, void **bits, void *section, DWORD offset);
HGDIOBJ SelectObject(HDC dc, HGDIOBJ obj);
HGDIOBJ GetStockObject(int id);
HBRUSH CreateSolidBrush(COLORREF c);
BOOL DeleteObject(HGDIOBJ obj);
BOOL DeleteDC(HDC dc);
int FillRect(HDC dc, const RECT *r, HBRUSH b);
COLORREF SetTextColor(HDC dc, COLORREF c);
int DrawTextW(HDC dc, const wchar_t *text, int n, RECT *r, UINT fmt);
BOOL GetTextExtentPoint32W(HDC dc, const wchar_t *text, int n, SIZE *out);
#define NONANTIALIASED_QUALITY 3
#define ANTIALIASED_QUALITY 4
#define CLEARTYPE_NATURAL_QUALITY 6
HFONT sl_font(int px, int weight, const wchar_t *face, int quality, int italic);
#define CreateFontW(h, w, esc, ori, weight, it, ul, so, cs, op, cp, q, pf, face) sl_font((h) < 0 ? -(h) : (h), (weight), (face), (q), (it))
// shortcut: Letter spacing is Windows only; Cairo would need per-glyph drawing in DrawTextW / extents.
#define SetTextCharacterExtra(dc, n) ((void)(dc), (void)(n), 0)
// Font files used by this process only (fontconfig app fonts); returns 1 when added.
#define FR_PRIVATE 0x10
int sl_add_font(const wchar_t *path);
#define AddFontResourceExW(path, fl, res) sl_add_font(path)
#define SetBkMode(dc, m) ((void)(dc), (void)(m), 0)
#define GdiFlush() ((void)0)
