"""blender --background --python blender_clean.py -- in.glb out.glb max_triangles
Joins, welds, removes floating crumbs, fills small holes and reduces triangles. Keeps UVs and textures."""
import bpy, bmesh, sys
src, dst, limit = sys.argv[sys.argv.index("--")+1:][:3]; limit = int(limit)
bpy.ops.wm.read_factory_settings(use_empty=True); bpy.ops.import_scene.gltf(filepath=src)
M = [o for o in bpy.context.scene.objects if o.type == "MESH"]
for o in bpy.context.scene.objects: o.select_set(o in M)
bpy.context.view_layer.objects.active = M[0]
for o in M:
    w = o.matrix_world.copy(); o.modifiers.clear(); o.parent = None; o.matrix_world = w
if len(M) > 1: bpy.ops.object.join()
o = bpy.context.view_layer.objects.active; o.vertex_groups.clear(); bpy.ops.object.transform_apply(location=True, rotation=True, scale=True)
b = bmesh.new(); b.from_mesh(o.data); size = max(o.dimensions); bmesh.ops.remove_doubles(b, verts=b.verts, dist=size*1e-5)
seen = set(); isl = []
for v in b.verts:
    if v in seen: continue
    st = [v]; seen.add(v); c = []
    while st:
        x = st.pop(); c.append(x)
        for e in x.link_edges:
            y = e.other_vert(x)
            if y not in seen: seen.add(y); st.append(y)
    isl.append(c)
big = max(map(len, isl)); bmesh.ops.delete(b, geom=[v for c in isl if len(c) < big*.01 for v in c], context="VERTS")
bmesh.ops.holes_fill(b, edges=[e for e in b.edges if e.is_boundary], sides=60); bmesh.ops.triangulate(b, faces=b.faces); n = len(b.faces); b.to_mesh(o.data); b.free()
if n > limit: m = o.modifiers.new("d", "DECIMATE"); m.ratio = limit/n; bpy.ops.object.modifier_apply(modifier="d")
for x in list(bpy.context.scene.objects):
    if x is not o: bpy.data.objects.remove(x)
bpy.ops.export_scene.gltf(filepath=dst, export_format="GLB", export_animations=False, export_skins=False); print("triangles", n, "->", len(o.data.polygons))
