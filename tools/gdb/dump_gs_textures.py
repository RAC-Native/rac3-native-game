# gdb script (testing): writes every texture the GS replica has decoded so far (Gs::tex_snaps_, the replica's texture
# cache, never cleared: every TEX0 / TEXA decoded in the run, its last decode) to $RAC3_TEXDUMP, for
# `rac3-levelcore texcheck` (docs/formats/level-core.md, "The check"). Openly invented tooling; reads the process only.
#
#   RAC3_TEXDUMP=/path/textures.bin RAC3_HEADLESS=1 RAC3_FRAMES=<n> ... \
#       gdb -batch -x tools/gdb/dump_gs_textures.py --args ./build/rac3-native
#
# It stops the program at exit() (after the run's last frame, the statics alive) and writes
#   "RAC3GST2", u32 count; per texture: u64 tex0, u64 texa, u32 w, u32 h, u64 the decode's id (TexImage::id: in the
#   order of the decodes), w*h u32 colours (the decoded image).
import os
import struct

import gdb

gdb.execute("set pagination off")
gdb.execute("set print thread-events off")
gdb.execute("handle SIGPIPE nostop noprint pass")
gdb.execute("break exit")
gdb.execute("run")

out = os.environ.get("RAC3_TEXDUMP", "gs_textures.bin")
gs_type = gdb.lookup_type("rac3::gs::Gs")
gs = gdb.parse_and_eval("&'rac3::gs::gs_global()::gs'").cast(gs_type.pointer()).dereference()
snaps = gs["tex_snaps_"]
# the hashtable's nodes walked by hand (the pretty printers do not find this node type): a node is
# {next, pair<const pair<u64, u64>, TexSnap>, the cached hash}
snap_type = gdb.lookup_type("rac3::gs::Gs::TexSnap")
img_type = gdb.lookup_type("rac3::gs::TexImage")
img_at = 8 + 16 + next(f.bitpos for f in snap_type.fields() if f.name == "img") // 8
inf = gdb.selected_inferior()
u64 = gdb.lookup_type("unsigned long").pointer()
def word(a):
    return int(gdb.Value(a).cast(u64).dereference())
records = []
node = int(snaps["_M_h"]["_M_before_begin"]["_M_nxt"])
while node != 0:
    tex0, texa, img = word(node + 8), word(node + 16), word(node + img_at)
    node = word(node)
    if img == 0:
        continue
    t = gdb.Value(img).cast(img_type.pointer()).dereference()
    w, h = int(t["w"]), int(t["h"])
    start = int(t["px"]["_M_impl"]["_M_start"])
    if w <= 0 or h <= 0 or start == 0:
        continue
    px = bytes(inf.read_memory(start, w * h * 4))
    records.append(struct.pack("<QQIIQ", tex0, texa, w, h, int(t["id"])) + px)
with open(out, "wb") as f:
    f.write(b"RAC3GST2" + struct.pack("<I", len(records)))
    for r in records:
        f.write(r)
print("[dump_gs_textures] %d textures to %s" % (len(records), out))
gdb.execute("kill")
