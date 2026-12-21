# Read DX8HRTnLDisplay exports and write the proxy stubs, .def, and forwarders.
import struct
import sys


def parse(path):
    data = open(path, "rb").read()
    e = struct.unpack_from("<I", data, 0x3C)[0]
    nsec = struct.unpack_from("<H", data, e + 6)[0]
    optsz = struct.unpack_from("<H", data, e + 20)[0]
    opt = e + 24
    if struct.unpack_from("<H", data, opt)[0] != 0x10B:
        raise SystemExit("not a 32-bit PE: " + path)
    ndd = struct.unpack_from("<I", data, opt + 92)[0]
    secs = []
    sec_off = opt + optsz
    for i in range(nsec):
        o = sec_off + 40 * i
        vsz, va, rsz, raw = struct.unpack_from("<IIII", data, o + 8)
        secs.append((va, max(vsz, rsz), raw))

    def r2o(rva):
        for va, span, raw in secs:
            if va <= rva < va + span:
                return raw + (rva - va)
        raise SystemExit("RVA %#x is not in a section" % rva)

    dirs = []
    for i in range(ndd):
        rva, size = struct.unpack_from("<II", data, opt + 96 + 8 * i)
        dirs.append((rva, size))
    return data, dirs, r2o


def export_names(path):
    data, dirs, r2o = parse(path)
    off = r2o(dirs[0][0])
    nnames, afuncs, anames, aords = struct.unpack_from("<IIII", data, off + 24)
    # Layout at +24 is NumberOfNames, AddressOfFunctions, AddressOfNames,
    # AddressOfNameOrdinals. NumberOfFunctions sits at +20 and is not needed.
    names = []
    for i in range(nnames):
        nrva = struct.unpack_from("<I", data, r2o(anames) + 4 * i)[0]
        start = r2o(nrva)
        end = data.index(b"\x00", start)
        name = data[start:end].decode("ascii")
        ord_index = struct.unpack_from("<H", data, r2o(aords) + 2 * i)[0]
        names.append((name, ord_index))
    names.sort(key=lambda item: item[1])
    # The proxy fills orig_ptrs[] in this same order. Sort is by the export
    # table's name-ordinal slot so the order is stable, then we re-sort by
    # the name index we just read, which is already that order.
    return [name for name, _ in names]


def c_string(name):
    return '"' + name.replace("\\", "\\\\").replace('"', '\\"') + '"'


def def_alias(name, internal):
    return '"%s"=%s' % (name.replace('"', ""), internal)


def main():
    if len(sys.argv) != 3:
        raise SystemExit("usage: gen_stubs.py <original-dll> <out-dir>")
    src, out_dir = sys.argv[1], sys.argv[2]
    names = export_names(src)
    if len(names) != 625:
        raise SystemExit("expected 625 exports, found %d" % len(names))
    required = (
        "PIMGetName",
        "PIMGetType",
        "PIMIsValid",
        "RPIMGetRasterizer",
        "?GetDevice@DX8Rasterizer@@UAEPAXK@Z",
    )
    missing = [name for name in required if name not in names]
    if missing:
        raise SystemExit("missing exports: " + ", ".join(missing))
    if len(set(names)) != len(names):
        raise SystemExit("duplicate export name")

    stubs = ["\t.text"]
    defs = ["LIBRARY DX8HRTnLDisplay", "EXPORTS"]
    name_lines = ["static const char* const kExportNames[] = {"]
    for i, name in enumerate(names):
        stubs.append(".globl _exp_%d" % i)
        stubs.append("_exp_%d:" % i)
        stubs.append("\tjmp *_orig_ptrs+%d" % (i * 4))
        defs.append(def_alias(name, "exp_%d" % i))
        name_lines.append("\t" + c_string(name) + ",")
    name_lines.append("};")
    name_lines.append("#define EXPORT_COUNT %d" % len(names))

    fwd = ["\t.text"]
    table = ["\t.section .rdata,\"dr\"", ".globl _fwd_table", "_fwd_table:"]
    for slot in range(97):
        fwd.append(".globl _fwd_%d" % slot)
        fwd.append("_fwd_%d:" % slot)
        fwd.append("\tmovl 4(%esp), %eax")
        fwd.append("\tmovl 8(%eax), %eax")
        fwd.append("\tmovl %eax, 4(%esp)")
        fwd.append("\tmovl (%eax), %edx")
        fwd.append("\tjmp *%d(%%edx)" % (slot * 4))
        table.append("\t.long _fwd_%d" % slot)
    fwd.extend(table)

    root = out_dir.strip().strip('"').rstrip("\\/")
    open(root + "\\stubs.S", "w", newline="\n").write("\n".join(stubs) + "\n")
    open(root + "\\fwd.S", "w", newline="\n").write("\n".join(fwd) + "\n")
    open(root + "\\exports.def", "w", newline="\n").write("\n".join(defs) + "\n")
    open(root + "\\names.inc", "w", newline="\n").write("\n".join(name_lines) + "\n")
    print("wrote %d exports" % len(names))


if __name__ == "__main__":
    main()
