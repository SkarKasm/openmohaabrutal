#!/usr/bin/env python3
# za_export.py -- step one of the Z-Anatomy bodies (make_za.py is step two): every bone, organ, muscle
# and vessel of Z-Anatomy's Startup.blend as triangles, in the gore skeleton's axes (inches, X
# forward, Y left, Z up; not yet fitted to it), one file each, with an index.
#   python3 za_export.py <Startup.blend> <out folder>        (needs the bpy module)
# Z-Anatomy: https://github.com/Z-Anatomy/Models-of-human-anatomy (Z-Anatomy.zip), CC BY-SA 4.0,
# from BodyParts3D (c) The Database Center for Life Science, CC BY-SA 2.1 Japan.
import bpy, json, os, struct, sys

blend, out = sys.argv[-2], sys.argv[-1]
os.makedirs(out, exist_ok=True)
bpy.ops.wm.open_mainfile(filepath=blend)
dg = bpy.context.evaluated_depsgraph_get()
INCH = 1 / 0.0254
index = []
for col, kind in [('1: Skeletal system', 'bone'), ('8: Visceral systems', 'organ'), ('5: Cardiovascular system', 'vessel'),
                  ('4: Muscular system', 'muscle'), ('7: Nervous system & Sense organs', 'nerve'), ('6: Lymphoid organs', 'lymph')]:
    for o in bpy.data.collections[col].all_objects:
        if o.type not in ('MESH', 'CURVE') or o.name.endswith(('.j', '.g')) or o.name.startswith('('):
            continue
        e = o.evaluated_get(dg)
        try:
            m = e.to_mesh()
        except Exception:
            continue
        if not m or not m.polygons:
            e.to_mesh_clear()
            continue
        m.calc_loop_triangles()
        W = e.matrix_world
        v = [W @ p.co for p in m.vertices]
        g = [(-p[1] * INCH, p[0] * INCH, p[2] * INCH) for p in v]
        data = bytearray()
        for t in m.loop_triangles:
            for k in t.vertices:
                data += struct.pack('<3f', *g[k])
        fn = '%s_%04d.raw' % (kind, len(index))
        open(os.path.join(out, fn), 'wb').write(data)
        lo = [min(p[k] for p in g) for k in range(3)]
        hi = [max(p[k] for p in g) for k in range(3)]
        index.append({'name': o.name, 'kind': kind, 'file': fn, 'tris': len(m.loop_triangles), 'lo': lo, 'hi': hi})
        e.to_mesh_clear()
json.dump(index, open(os.path.join(out, 'index.json'), 'w'), indent=0)
print(len(index), 'pieces')
