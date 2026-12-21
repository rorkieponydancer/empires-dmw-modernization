# Embed 22 lobby-control records from a dbuicontrols.dat the caller names.
# Runtime never opens that file. The checked-in climate_ui_records.inc is the output.
import pathlib
import sys
import struct

REC = 0x3B0
IDS = [
    2508, 2511, 2512, 2683, 2684, 2687, 2688, 2689, 2690, 2691,
    2701, 2702, 2707, 2708, 2709, 2710, 2715, 2716, 2723, 2724,
    2729, 3802,
]
if len(sys.argv) != 2:
    raise SystemExit("usage: gen_climate_ui.py <dbuicontrols.dat>")
src = pathlib.Path(sys.argv[1]).read_bytes()
out = pathlib.Path(__file__).with_name("climate_ui_records.inc")
lines = ["static const unsigned climate_ui_ids[22] = {"]
lines.append("    " + ", ".join(str(i) for i in IDS))
lines.append("};")
lines.append("static const unsigned char climate_ui_rec[22][0x3B0] = {")
for n, i in enumerate(IDS):
    rec = src[4 + i * REC:4 + (i + 1) * REC]
    slot = struct.unpack_from("<i", rec, 0x2A8)[0]
    if slot in (176, 177):
        raise SystemExit("slot %s on record %s" % (slot, i))
    if i == 2683 and slot != 180:
        raise SystemExit("2683 slot %s" % slot)
    if i == 2684 and slot != 181:
        raise SystemExit("2684 slot %s" % slot)
    hx = ", ".join("0x%02X" % b for b in rec)
    lines.append("    { %s }%s" % (hx, "," if n < 21 else ""))
lines.append("};")
out.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
print("wrote", out, "bytes", out.stat().st_size)
