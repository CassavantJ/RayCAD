"""Reading what a Windows program or DLL needs, without any Windows tool: the DLL names in its import and
delay-import tables (the PE format), and whether a DLL in System32 is part of Windows (its version resource).

Used by stage.py (which DLLs to copy) and smoke.py (that nothing is missing). Python standard library only; the
version-resource check needs Windows (ctypes), the PE reader does not.
"""

import os
import struct
import sys

IMAGE_DIRECTORY_ENTRY_IMPORT = 1
IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT = 13


class PeError(Exception):
    pass


def _read_cstr(data, offset):
    end = data.find(b"\0", offset)
    if end < 0:
        raise PeError("unterminated name")
    return data[offset:end].decode("ascii", "replace")


def imports(path):
    """(normal, delayed): the DLL names a PE file imports, in table order, as written in the file."""
    with open(path, "rb") as f:
        data = f.read()
    if data[:2] != b"MZ":
        raise PeError(f"{path}: not a PE file")
    pe = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe:pe + 4] != b"PE\0\0":
        raise PeError(f"{path}: no PE signature")
    coff = pe + 4
    sections_count = struct.unpack_from("<H", data, coff + 2)[0]
    optional_size = struct.unpack_from("<H", data, coff + 16)[0]
    opt = coff + 20
    magic = struct.unpack_from("<H", data, opt)[0]
    if magic == 0x20B:  # PE32+
        dirs = opt + 112
    elif magic == 0x10B:  # PE32
        dirs = opt + 96
    else:
        raise PeError(f"{path}: unknown optional header {magic:#x}")
    count = struct.unpack_from("<I", data, dirs - 4)[0]
    sections = []
    sec = opt + optional_size
    for i in range(sections_count):
        vsize, va, rawsize, rawptr = struct.unpack_from("<IIII", data, sec + 40 * i + 8)
        sections.append((va, max(vsize, rawsize), rawptr))

    def offset(rva):
        for va, size, raw in sections:
            if va <= rva < va + size:
                return rva - va + raw
        raise PeError(f"{path}: RVA {rva:#x} outside every section")

    def directory(index):
        if index >= count:
            return 0, 0
        return struct.unpack_from("<II", data, dirs + 8 * index)

    normal = []
    rva, size = directory(IMAGE_DIRECTORY_ENTRY_IMPORT)
    if rva:
        p = offset(rva)
        while True:
            name_rva = struct.unpack_from("<I", data, p + 12)[0]
            first_thunk = struct.unpack_from("<I", data, p + 16)[0]
            if name_rva == 0 and first_thunk == 0:
                break
            normal.append(_read_cstr(data, offset(name_rva)))
            p += 20
    delayed = []
    rva, size = directory(IMAGE_DIRECTORY_ENTRY_DELAY_IMPORT)
    if rva:
        p = offset(rva)
        while True:
            attributes, name = struct.unpack_from("<II", data, p)
            if attributes == 0 and name == 0:
                break
            if not attributes & 1:  # an old image with virtual addresses instead of RVAs
                raise PeError(f"{path}: delay-import table without RVAs")
            delayed.append(_read_cstr(data, offset(name)))
            p += 32
    return normal, delayed


def is_api_set(name):
    """api-ms-win-* and ext-ms-* names are API sets: Windows maps them to its own DLLs; there is no such file."""
    n = name.lower()
    return n.startswith("api-ms-win-") or n.startswith("ext-ms-")


def system_dirs():
    root = os.environ.get("SystemRoot", r"C:\Windows")
    return [os.path.join(root, "System32"), root]


VERSION_KEYS = ("CompanyName", "FileDescription", "FileVersion", "InternalName", "LegalCopyright",
                "OriginalFilename", "ProductName", "ProductVersion")


def version_info(path):
    """A file's version resource: {"fixed": "a.b.c.d" (FILEVERSION), "product_fixed": (PRODUCTVERSION), and each
    string of VERSION_KEYS that is set}, or {} without one. Windows only."""
    if sys.platform != "win32":
        return {}
    import ctypes
    from ctypes import wintypes

    version = ctypes.WinDLL("version")
    size = version.GetFileVersionInfoSizeW(path, None)
    if not size:
        return {}
    buf = ctypes.create_string_buffer(size)
    if not version.GetFileVersionInfoW(path, 0, size, buf):
        return {}
    out = {}
    ptr = ctypes.c_void_p()
    length = wintypes.UINT()
    if version.VerQueryValueW(buf, "\\", ctypes.byref(ptr), ctypes.byref(length)) and length.value >= 24:
        sig, _, fms, fls, pms, pls = struct.unpack_from("<IIIIII", ctypes.string_at(ptr.value, 24))
        if sig == 0xFEEF04BD:
            out["fixed"] = f"{fms >> 16}.{fms & 0xFFFF}.{fls >> 16}.{fls & 0xFFFF}"
            out["product_fixed"] = f"{pms >> 16}.{pms & 0xFFFF}.{pls >> 16}.{pls & 0xFFFF}"
    if not version.VerQueryValueW(buf, "\\VarFileInfo\\Translation", ctypes.byref(ptr), ctypes.byref(length)):
        return out
    lang, codepage = struct.unpack("<HH", ctypes.string_at(ptr.value, 4))
    for key in VERSION_KEYS:
        sub = f"\\StringFileInfo\\{lang:04x}{codepage:04x}\\{key}"
        p = ctypes.c_void_p()
        n = wintypes.UINT()
        if version.VerQueryValueW(buf, sub, ctypes.byref(p), ctypes.byref(n)) and n.value:
            out[key] = ctypes.wstring_at(p.value, n.value).rstrip("\0")
    return out


def version_strings(path):
    """CompanyName and ProductName of a file's version resource, or ("", "") without one. Windows only."""
    info = version_info(path)
    return info.get("CompanyName", ""), info.get("ProductName", "")


# Parts of Windows whose version resource is not Microsoft's: the ICU libraries Windows has shipped in System32
# since Windows 10 version 1703 (Qt6Core.dll uses them), stamped "The ICU Project".
WINDOWS_COMPONENTS = {"icu.dll", "icuuc.dll", "icuin.dll"}


def is_windows_dll(name):
    """True when `name` is part of Windows itself: an API set, or a file in System32 (or the Windows folder) whose
    version resource names Microsoft and the Windows operating system (or one of WINDOWS_COMPONENTS). A DLL that only
    happens to be in System32 on this computer (a GPU driver's, a Visual C++ runtime installed by another program)
    is not."""
    if is_api_set(name):
        return True
    for d in system_dirs():
        path = os.path.join(d, name)
        if os.path.isfile(path):
            if name.lower() in WINDOWS_COMPONENTS:
                return True
            company, product = version_strings(path)
            return "Microsoft" in company and "Windows" in product and "Operating System" in product
    return False


def _self_test():
    exe = sys.executable
    normal, delayed = imports(exe)
    assert any(n.lower().startswith("python") or n.lower() == "kernel32.dll" for n in normal), normal
    assert isinstance(delayed, list)
    if sys.platform == "win32":
        assert is_windows_dll("kernel32.dll")
        assert is_api_set("api-ms-win-crt-runtime-l1-1-0.dll")
        assert not is_windows_dll("no-such-library-anywhere.dll")
    print("winpe self-test: ok")


if __name__ == "__main__":
    if sys.argv[1:] == ["--self-test"]:
        _self_test()
    else:
        for p in sys.argv[1:]:
            n, d = imports(p)
            print(p)
            for name in n:
                print("  import", name)
            for name in d:
                print("  delay ", name)
