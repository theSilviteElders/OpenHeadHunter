#!/usr/bin/env python3
"""Analyze JACK.AOB — structure, hierarchy, and rendering issue diagnosis."""
import struct, sys

with open("/tmp/hero_extract/OBJECT/JACK/JACK.AOB", 'rb') as f:
    data = f.read()

print(f"JACK.AOB: {len(data)} bytes")

# ===== DOWM =====
assert data[:4] == b'DOWM'
end = data.find(b'\0', 4)
name = data[4:end].decode('ascii', errors='replace')
tbl_off = (end + 1 + 3) & ~3
entries = []
for i in range(tbl_off, len(data) - 3, 4):
    v = struct.unpack('<I', data[i:i+4])[0]
    if v == 0:
        entries.append(v); continue
    if 0 < v <= len(data):
        entries.append(v)
    else: break
print(f"DOWM texture={name}, {len(entries)} entries @ 0x{tbl_off:X}")
print(f"Tag stream starts at 0x{tbl_off + len(entries)*4:X}")

# ===== Full unordered tag inventory =====
known_tags = {
    b'VERS', b'NAME', b'RADI', b'2DOB', b'ALPA', b'TREE', b'3DTM',
    b'PSLI', b'COLI', b'LGLI', b'LINK', b'SURF', b'SURS', b'SURE',
    b'TEXT', b'SLEN', b'SIND', b'UVVE', b'ARGB', b'POIN', b'BONE',
    b'NODE', b'VERT', b'FACE', b'COLE', b'COLS', b'OBJS', b'OBJ_',
    b'CHLD', b'3DND', b'2DND', b'4OBJ', b'EOA_', b'AOA_', b'ADDI',
    b'FILT', b'BILI', b'USRC', b'EEOF', b'DATA', b'DYN_', b'NLNK',
    b'NOLK', b'OBLI', b'MANI', b'ANIM', b'LOOP',
}

from collections import Counter
tag_counter = Counter()
tag_locs = {}
i = 0
while i < len(data) - 4:
    t = data[i:i+4]
    if t in known_tags or t == b'IND\x04':
        tag_counter[t] += 1
        if t not in tag_locs:
            tag_locs[t] = i
        i += 4
        # skip past payload for known tags to count correctly
        if t == b'BONE':
            for j in range(i, len(data)-4):
                if data[j:j+4] in known_tags or data[j:j+4] == b'IND\x04':
                    i = j; break
        continue
    i += 1

print("\n=== Tag Inventory (unordered, whole file) ===")
for tag, cnt in sorted(tag_counter.items(), key=lambda x: tag_locs.get(x[0], 0)):
    try: s = tag.decode('ascii')
    except: s = tag.hex()
    print(f"  {s:<6} × {cnt:4d}  first@0x{tag_locs.get(tag,0):05X}")

# ===== Tag stream order (linear parse) =====
print(f"\n=== Tag Stream (linear from 0x{tbl_off+len(entries)*4:X}) ===")
i = tbl_off + len(entries)*4
depth = 0
bone_count = 0
tree_count = 0
chld_count = 0
tdtm_count = 0
surf_info = []
poin_info = []
bone_hierarchy = []

while i < len(data) - 4:
    t = data[i:i+4]
    if t not in known_tags and t != b'IND\x04':
        i += 1; continue
    i += 4

    if t == b'TREE':
        tree_count += 1
        depth += 1
        bone_count += 1
        a,b = struct.unpack('<II', data[i:i+8])
        bone_hierarchy.append(('TREE', depth, a, b))
        i += 8
    elif t == b'CHLD':
        chld_count += 1
        bone_count += 1  # each CHLD introduces a new bone
        # CHLD should create sibling bone at same depth
    elif t == b'3DTM':
        tdtm_count += 1
        m = struct.unpack('<12f', data[i:i+48])
        bone_hierarchy.append(('3DTM', depth, m[3], m[7], m[11]))
        i += 48
    elif t == b'OBJS' or t == b'OBJ_':
        depth += 1
    elif t == b'3DND' or t == b'2DND':
        depth -= 1
        if depth < 0: depth = 0
    elif t == b'SURF':
        cnt, = struct.unpack('<H', data[i:i+2])
        i += 2 + cnt*12
        surf_info.append((i-2-cnt*12-4, cnt, depth))
    elif t == b'POIN':
        vc, cc = data[i], data[i+1]
        if cc == 0 and 0 < vc <= 128:
            vc,cc,off = vc,cc,i+2
        else:
            mode, = struct.unpack('<H', data[i:i+2])
            off = i+2
            if mode == 4: off += 1; mode = 3
            if mode: off += min(mode,3); vc, = struct.unpack('<H', data[off:off+2]); off+=2; cc, = struct.unpack('<H', data[off:off+2]); off+=2
            else: vc,cc=0,0
        comp = cc if 1<=cc<=4 else 3
        poin_info.append((i-4, vc, comp))
        i += off - i + vc * comp * 4  # skip after i
    elif t == b'EEOF' or t == b'DATA':
        break
    elif t == b'SIND':
        cnt, = struct.unpack('<H', data[i:i+2])
        i += 2 + cnt*2
    elif t == b'UVVE':
        cnt, = struct.unpack('<H', data[i:i+2])
        i += 2 + cnt*8
    elif t == b'TEXT':
        l, = struct.unpack('<H', data[i:i+2])
        i += 2 + l
    elif t == b'NAME':
        l, = struct.unpack('<H', data[i:i+2])
        i += 2 + l
    elif t == b'SLEN':
        i += 6
    elif t == b'ARGB':
        cnt, = struct.unpack('<H', data[i:i+2])
        i += 2 + cnt*4
    elif t == b'VERS':
        i += 4
    elif t == b'BONE':
        payload_start = i
        for j in range(i, len(data)-4):
            if data[j:j+4] in known_tags or data[j:j+4] == b'IND\x04':
                i = j; break
    elif t in {b'RADI', b'2DOB'}:
        i += 4
    elif t == b'ALPA':
        i += 1
    elif t in {b'PSLI', b'COLI', b'LGLI', b'LINK', b'NOLK'}:
        cnt, = struct.unpack('<H', data[i:i+2]); i += 2 + cnt*4
    elif t == b'NLNK':
        cnt, = struct.unpack('<H', data[i:i+2]); i += 2 + cnt*4
    elif t == b'OBLI':
        i += 16
    elif t in {b'FILT', b'BILI', b'SURS', b'SURE', b'4OBJ', b'DYN_',
               b'EOA_', b'AOA_', b'ADDI', b'USRC'}:
        pass
    elif t in {b'COLS', b'COLE'}:
        cnt, = struct.unpack('<H', data[i:i+2])
        i += 2 + cnt*4
    elif t == b'NODE':
        i += 6
    elif t == b'VERT':
        cnt, = struct.unpack('<H', data[i:i+2]); i += 2 + cnt*12
    elif t == b'FACE':
        cnt, = struct.unpack('<H', data[i:i+2]); i += 2 + cnt*6
    elif t in {b'MANI', b'ANIM', b'LOOP'}:
        for j in range(i, len(data)-4):
            if data[j:j+4] in known_tags or data[j:j+4] == b'IND\x04':
                i = j; break
    else:
        pass

print(f"  TREE tags:   {tree_count}")
print(f"  CHLD tags:   {chld_count}")
print(f"  3DTM tags:   {tdtm_count}")
print(f"  Bones (TREE+CHLD): {bone_count}")
print(f"  SURF groups: {len(surf_info)} (at depths {[d for _,_,d in surf_info]})")
print(f"  POIN groups: {len(poin_info)}")
for off, vc, comp in poin_info:
    print(f"    @0x{off:05X}: {vc} verts × {comp} floats")
print(f"  Hierarchy entries: {len(bone_hierarchy)}")

# ===== CHLD Issue Diagnosis =====
print(f"\n=== CRITICAL: CHLD Tag Handling ===")
print(f"The file has 1 TREE call but needs {tdtm_count} bone nodes.")
print(f"The C code (aob_loader.c:397) treats CHLD as a no-op marker.")
print(f"Result: only 1 bone node is created; all 23 3DTM transforms")
print(f"overwrite the same node's local_matrix.")
print(f"\nFix: CHLD handler should do aob_node_leave + aob_node_enter_child")
print(f"to create sibling bones at the same hierarchy level.")
print(f"\nCurrent CHLD handler (aob_loader.c:397-399):")
print(f"  case TAG('C','H','L','D'):")
print(f"      // Children follow — children of cur will be linked automatically")
print(f"      break;")
print(f"\nSuggested fix:")
print(f"  case TAG('C','H','L','D'):")
print(f"      aob_node_leave(&pc);")
print(f"      aob_node_enter_child(model, &pc);")
print(f"      break;")

# ===== BONE tag payload =====
b_off = tag_locs.get(b'BONE', -1)
if b_off >= 0:
    next_off = len(data)
    for j in range(b_off+4, len(data)-4):
        if data[j:j+4] in known_tags or data[j:j+4] == b'IND\x04':
            next_off = j; break
    payload = data[b_off+4:next_off]
    print(f"\n=== BONE Tag @0x{b_off:X} ===")
    print(f"  Payload size: {len(payload)} bytes")
    if len(payload) >= 4:
        first, = struct.unpack('<I', payload[:4])
        print(f"  First u32: {first} (0x{first:08X}) {'(likely count of bones with weights)' if first < 50 else '(not a bone count)'}")
        # Try interpreting as pairs of uint8 bone_idx + float weight
        print(f"  Raw hex: {payload[:80].hex(' ',1)}")

# ===== Second POIN location check =====
print(f"\n=== Second POIN context ===")
if len(poin_info) >= 2:
    off2, vc2, comp2 = poin_info[1]
    # Check what's nearby
    ctx = data[off2-16:off2+16]
    print(f"  2nd POIN @0x{off2:05X}: {vc2} verts × {comp2} floats")
    print(f"  Context: {ctx.hex(' ',1)}")
    # Is it inside a collision section or a separate model section?
    # Look backwards for recognizable tags
    for j in range(max(off2-64, 0), off2-4):
        if data[j:j+4] in known_tags:
            print(f"  Preceding tag @0x{j:05X}: {data[j:j+4].decode('ascii',errors='replace')}")
            break

# ===== Vertex Layout Issue =====
print(f"\n=== Vertex Layout Analysis ===")
print(f"First POIN: 121 verts")
print(f"Second POIN: 106 verts (if reached, appended to model->vertices)")
print(f"SIND indices: if they only reference first POIN's 121 verts,")
print(f"then indices > 120 are garbage (clamped by aob_loader).")
print(f"Total vertices: 227 (matches AGENTS.md description)")

# ===== Key Insight Summary =====
print(f"\n{'='*60}")
print(f"RENDERING BUG SUMMARY")
print(f"{'='*60}")
print(f"1. CHLD treated as no-op → only 1 bone created instead of 23")
print(f"   → All transforms overwrite the same node")
print(f"   → WORLD MATRIX is last bone's transform applied to ALL verts")
print(f"2. SURF at depth={surf_info[0][2] if surf_info else '?'} gets pc.cur bone")
print(f"   → With only 1 bone, all surfaces map to same bone")
print(f"3. BONE tag is {len(payload) if b_off>=0 else -1} bytes (empty/no per-vertex weights)")
print(f"   → No vertex skinning; rigid per-surface bone assignment only")
print(f"4. Collision mesh vertices sit between the two POIN groups")
print(f"   → Linear scan picks up collision tags mixed with model data")
print(f"\nFix: Change CHLD handler to create sibling bone nodes.")
