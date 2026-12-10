"""Writes src/SDL3.def from the game's real SDL3.dll.

Every export becomes a PE forwarder to SDL3_real.dll (no code runs for them);
the names in HOOKED get our own implementation in src/proxy.c / src/input.c instead.
Also writes src/sdl3_source.txt with the SHA-256 of the DLL the list came from,
so install.ps1 can refuse a game SDL3.dll whose export list may differ.

usage: python -I tools/gen_exports.py <path to SDL3.dll> <out dir (src)>
"""
import hashlib
import struct
import sys
from pathlib import Path

# src/proxy.c: GL hooks. src/input.c: menu input; these are jmp [slot] stubs inside our image,
# so Aurora Shaders (which patches exactly these slots of "SDL3.dll") can still chain in.
HOOKED = {"SDL_GL_SwapWindow", "SDL_GL_GetProcAddress",
          "SDL_PollEvent", "SDL_PeepEvents", "SDL_GetKeyboardState", "SDL_GetMouseState",
          "SDL_GetGlobalMouseState", "SDL_GetRelativeMouseState", "SDL_SetWindowRelativeMouseMode",
          "SDL_SetWindowMouseGrab", "SDL_GetWindowSizeInPixels"}
REAL = "SDL3_real"  # no dot in the module name: forwarder strings are split at a dot
# The same DLL is also the game's version.dll (src/vershim.c): Windows' version.dll exports, passed on,
# plus a marker the installers look for.
VERSION_EXPORTS = [f"{n}=sl_{n}" for n in (
    "GetFileVersionInfoA", "GetFileVersionInfoByHandle", "GetFileVersionInfoExA", "GetFileVersionInfoExW",
    "GetFileVersionInfoSizeA", "GetFileVersionInfoSizeExA", "GetFileVersionInfoSizeExW", "GetFileVersionInfoSizeW",
    "GetFileVersionInfoW", "VerFindFileA", "VerFindFileW", "VerInstallFileA", "VerInstallFileW",
    "VerQueryValueA", "VerQueryValueW")] + [
    "VerLanguageNameA=KERNEL32.VerLanguageNameA", "VerLanguageNameW=KERNEL32.VerLanguageNameW", "SkyLyricsShim"]


def export_names(data: bytes) -> list[str]:
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe:pe + 4] != b"PE\0\0":
        raise ValueError("not a PE file")
    nsec, = struct.unpack_from("<H", data, pe + 6)
    opt_size, = struct.unpack_from("<H", data, pe + 20)
    opt = pe + 24
    if struct.unpack_from("<H", data, opt)[0] != 0x20B:
        raise ValueError("not a 64-bit DLL")
    exp_rva, exp_size = struct.unpack_from("<II", data, opt + 112)
    sections = []
    for i in range(nsec):
        s = opt + opt_size + i * 40
        vsize, va, rawsize, raw = struct.unpack_from("<IIII", data, s + 8)
        sections.append((va, max(vsize, rawsize), raw))

    def off(rva: int) -> int:
        for va, size, raw in sections:
            if va <= rva < va + size:
                return rva - va + raw
        raise ValueError(f"rva {rva:#x} outside sections")

    e = off(exp_rva)
    n_names, = struct.unpack_from("<I", data, e + 24)
    names_rva, = struct.unpack_from("<I", data, e + 32)
    names = []
    for i in range(n_names):
        p = off(struct.unpack_from("<I", data, off(names_rva) + i * 4)[0])
        names.append(data[p:data.index(b"\0", p)].decode("ascii"))
    return names


def main() -> None:
    dll, out = Path(sys.argv[1]), Path(sys.argv[2])
    data = dll.read_bytes()
    names = export_names(data)
    missing = HOOKED - set(names)
    if missing:
        raise SystemExit(f"SDL3.dll lacks {sorted(missing)}")
    lines = ["LIBRARY SDL3.dll", "EXPORTS"]
    lines += [n if n in HOOKED else f"{n}={REAL}.{n}" for n in names]
    lines += VERSION_EXPORTS
    (out / "SDL3.def").write_text("\n".join(lines) + "\n", encoding="ascii")
    sha = hashlib.sha256(data).hexdigest().upper()
    (out / "sdl3_source.txt").write_text(f"{sha}\n{len(names)}\n", encoding="ascii")
    print(f"{len(names)} exports, {len(HOOKED)} hooked, sha256 {sha}")


if __name__ == "__main__":
    main()
