"""merge_shader_caches.py <into folder> <folder> [<folder> ...]: PCSX2's Direct3D 11 shader caches (d3d_shaders_sm50.idx and .bin)
into one: the first folder's entries stay first, as they are; every other's entries it lacks are added. For a game's
shader seed (games/<game>/shadercache) from sweeps that ran side by side, each with a data folder of its own.

The index (D3D11ShaderCache.cpp): a version word, then 64 bytes an entry: 48 of hashes (source, macros, entry point), the
source's length, the shader's type, the blob's offset in the .bin and its size. The first 56 are the key.
Run with python -I."""
import os
import struct
import sys

NAME = "d3d_shaders_sm50"


def read(folder):
    index = open(os.path.join(folder, NAME + ".idx"), "rb").read()
    blobs = open(os.path.join(folder, NAME + ".bin"), "rb").read()
    entries = []
    for at in range(4, len(index) - 63, 64):
        key = index[at:at + 56]
        offset, size = struct.unpack_from("<II", index, at + 56)
        if offset + size > len(blobs) or size == 0:
            sys.exit(f"{folder}: a damaged entry at {at:#x}")
        entries.append((key, blobs[offset:offset + size]))
    return index[:4], entries


def main():
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    version, entries = read(sys.argv[1])
    have = {key for key, _ in entries}
    before = len(entries)
    for folder in sys.argv[2:]:
        other, more = read(folder)
        if other != version:
            sys.exit(f"{folder}: another cache version")
        new = [(k, b) for k, b in more if k not in have]
        have.update(k for k, _ in new)
        entries += new
        print(f"{folder}: {len(more)} entries, {len(new)} new")
    index, blobs = bytearray(version), bytearray()
    for key, blob in entries:
        index += key + struct.pack("<II", len(blobs), len(blob))
        blobs += blob
    for extension, data in ((".bin", blobs), (".idx", index)):
        with open(os.path.join(sys.argv[1], NAME + extension), "wb") as f:
            f.write(data)
    print(f"{sys.argv[1]}: {before} -> {len(entries)} entries")


if __name__ == "__main__":
    main()
