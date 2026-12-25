#!/usr/bin/env python3
"""Patch an ELF64 executable's PT_INTERP string in place.

Nix-built binaries embed /nix/store/.../ld-linux-x86-64.so.2, which does not
exist on a normal Fedora/Bazzite host. The new interpreter path is shorter, so
we overwrite PT_INTERP bytes and zero-pad inside the existing segment.
"""
import struct
import sys
from pathlib import Path


def main() -> int:
    if len(sys.argv) != 3:
        print(f"usage: {sys.argv[0]} <elf64-binary> <new-interp>", file=sys.stderr)
        return 2
    path = Path(sys.argv[1])
    new = sys.argv[2].encode()
    data = bytearray(path.read_bytes())
    if data[:4] != b"\x7fELF" or data[4] != 2 or data[5] != 1:
        print(f"{path}: not a little-endian ELF64 binary", file=sys.stderr)
        return 1
    e_phoff = struct.unpack_from("<Q", data, 0x20)[0]
    e_phentsize, e_phnum = struct.unpack_from("<HH", data, 0x36)
    for i in range(e_phnum):
        off = e_phoff + i * e_phentsize
        p_type = struct.unpack_from("<I", data, off)[0]
        if p_type != 3:  # PT_INTERP
            continue
        # ELF64 Phdr: p_type(4) p_flags(4) p_offset(8) p_vaddr(8) p_paddr(8)
        # p_filesz(8) p_memsz(8) p_align(8). p_filesz is at +32, not +16.
        p_offset = struct.unpack_from("<Q", data, off + 8)[0]
        p_filesz = struct.unpack_from("<Q", data, off + 32)[0]
        if p_offset + p_filesz > len(data):
            print(f"{path}: invalid PT_INTERP range", file=sys.stderr)
            return 1
        if len(new) + 1 > p_filesz:
            print(f"{path}: new interpreter too long for {p_filesz} bytes", file=sys.stderr)
            return 1
        old = bytes(data[p_offset:p_offset + p_filesz]).split(b"\0", 1)[0].decode(errors="replace")
        data[p_offset:p_offset + p_filesz] = new + b"\0" + b"\0" * (p_filesz - len(new) - 1)
        path.write_bytes(data)
        print(f"patched interpreter: {old} -> {new.decode()}")
        return 0
    print(f"{path}: no PT_INTERP segment", file=sys.stderr)
    return 1


if __name__ == "__main__":
    raise SystemExit(main())
