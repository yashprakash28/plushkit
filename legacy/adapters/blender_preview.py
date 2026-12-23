"""blender --background --python blender_preview.py -- model.glb preview.png   -> 2x2 contact sheet for the AI reviewer"""
import bpy, mathutils, os, sys, tempfile
import numpy as np
src, dst = sys.argv[sys.argv.index("--")+1:][:2]; bpy.ops.wm.read_factory_settings(use_empty=True); bpy.ops.import_scene.gltf(filepath=src); sc = bpy.context.scene
arm = next(o for o in sc.objects if o.type == "ARMATURE")
for t in list(arm.animation_data.nla_tracks): arm.animation_data.nla_tracks.remove(t)
for o in sc.objects:
    if o.type == "MESH" and not o.find_armature(): o.hide_render = True
w = bpy.data.worlds.new("w"); sc.world = w; w.use_nodes = True; bg = w.node_tree.nodes["Background"].inputs; bg[0].default_value = (.9, .92, 1, 1); bg[1].default_value = .9
l = bpy.data.objects.new("k", bpy.data.lights.new("k", "AREA")); l.data.energy = 14; l.data.size = 1.2; c = bpy.data.objects.new("c", bpy.data.cameras.new("c")); c.data.lens = 58; sc.camera = c
for o, p, t in ((l, (-.8, -1.1, 1.4), .2), (c, (.42, -1.1, .42), .19)): sc.collection.objects.link(o); o.location = p; o.rotation_euler = (mathutils.Vector((0, 0, t)) - o.location).to_track_quat("-Z", "Y").to_euler()
sc.render.engine = "CYCLES"; sc.cycles.samples = 12; sc.cycles.use_denoising = True; sc.render.resolution_x = sc.render.resolution_y = 384; sc.view_settings.view_transform = "Standard"; tiles = []; tmp = tempfile.mkdtemp()
A = list(bpy.data.actions)
for i, a in enumerate((A*4)[:4]):
    arm.animation_data.action = a
    if a.slots: arm.animation_data.action_slot = a.slots[0]
    sc.frame_set(45); f = os.path.join(tmp, f"{i}.png"); sc.render.filepath = f; bpy.ops.render.render(write_still=True); im = bpy.data.images.load(f); tiles.append(np.array(im.pixels[:]).reshape(384, 384, 4))
g = np.vstack([np.hstack(tiles[2:]), np.hstack(tiles[:2])]); o = bpy.data.images.new("o", 768, 768); o.pixels = g.ravel().tolist(); o.filepath_raw = dst; o.file_format = "PNG"; o.save()
