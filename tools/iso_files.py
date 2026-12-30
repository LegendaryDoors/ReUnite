"""List the files of a PS2 disc image (ISO 9660, 2048-byte sectors) with their start sector and size, or find which
file holds a sector (ReUnite, GPL-3.0). The game reads the disc by sector number (cdvdfsv `sceCdRead` from its own
file table), so the runtime's `[iop-cd] read lsn=N` log lines map to files only through the directory.

    python -I tools/iso_files.py <image> [--find LSN ...] [--grep TEXT] [--inner /DATA.ISO] [--extract PATH OUT]
--inner parses the ISO 9660 image nested in that file (this game's /DATA.ISO holds all the data); sector numbers are
then relative to the nested image and --find takes them as the disc's absolute sectors. --extract writes one file.
"""
import struct
import sys

BASE = 0  # sector offset of the image being parsed within the disc image (for --inner)


def read_sector(f, lba, count=1):
    f.seek((BASE + lba) * 2048)
    return f.read(2048 * count)


def walk(f, lba, size, path, out):
    data = read_sector(f, lba, (size + 2047) // 2048)
    pos = 0
    while pos + 33 <= len(data):
        length = data[pos]
        if length == 0:
            pos = (pos // 2048 + 1) * 2048  # the rest of the sector is padding
            continue
        extent = struct.unpack_from('<I', data, pos + 2)[0]
        fsize = struct.unpack_from('<I', data, pos + 10)[0]
        flags = data[pos + 25]
        name_len = data[pos + 32]
        name = data[pos + 33:pos + 33 + name_len].decode('ascii', 'replace')
        pos += length
        if name in ('\x00', '\x01'):
            continue
        name = name.split(';')[0]
        full = path + '/' + name
        if flags & 2:
            walk(f, extent, fsize, full, out)
        else:
            out.append((full, extent, fsize))


def parse_image(f):
    pvd = read_sector(f, 16)
    if pvd[1:6] != b'CD001':
        return None
    root = pvd[156:156 + 34]
    root_lba = struct.unpack_from('<I', root, 2)[0]
    root_size = struct.unpack_from('<I', root, 10)[0]
    files = []
    walk(f, root_lba, root_size, '', files)
    files.sort(key=lambda e: e[1])
    return files


def main() -> int:
    global BASE
    image = sys.argv[1]
    finds = []
    grep = None
    inner = None
    extract = None
    args = sys.argv[2:]
    i = 0
    while i < len(args):
        if args[i] == '--find':
            i += 1
            while i < len(args) and not args[i].startswith('--'):
                finds.append(int(args[i]))
                i += 1
            continue
        if args[i] == '--grep':
            grep = args[i + 1].lower()
            i += 2
            continue
        if args[i] == '--inner':
            inner = args[i + 1]
            i += 2
            continue
        if args[i] == '--extract':
            extract = (args[i + 1], args[i + 2])
            i += 3
            continue
        i += 1
    with open(image, 'rb') as f:
        files = parse_image(f)
        if files is None:
            print('not an ISO 9660 image')
            return 1
        if inner:
            hit = [e for e in files if e[0].lower() == inner.lower()]
            if not hit:
                print('no file %s' % inner)
                return 1
            BASE = hit[0][1]
            files = parse_image(f)
            if files is None:
                print('%s is not an ISO 9660 image' % inner)
                return 1
            files = [(n, lba + BASE, size) for n, lba, size in files]  # absolute disc sectors
            BASE = 0
        if extract:
            hit = [e for e in files if e[0].lower() == extract[0].lower()]
            if not hit:
                print('no file %s' % extract[0])
                return 1
            name, lba, size = hit[0]
            f.seek(lba * 2048)
            open(extract[1], 'wb').write(f.read(size))
            print('%s: %d bytes -> %s' % (name, size, extract[1]))
            return 0
    if finds:
        for lsn in finds:
            hit = [e for e in files if e[1] <= lsn < e[1] + (e[2] + 2047) // 2048]
            for name, lba, size in hit or [('(no file)', 0, 0)]:
                print('lsn %d: %s (start %d, %d bytes, +%d sectors in)' % (lsn, name, lba, size, lsn - lba))
        return 0
    for name, lba, size in files:
        if grep is None or grep in name.lower():
            print('%9d %10d  %s' % (lba, size, name))
    print('%d files' % len(files))
    return 0


if __name__ == '__main__':
    sys.exit(main())
