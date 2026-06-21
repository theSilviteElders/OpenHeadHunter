"""
Headhunter (Dreamcast) — AOB / AOA / PVR Importer
Blender add-on.  Install: Edit → Preferences → Add-ons → Install, pick the
blender_import/ folder zipped as headhunter_import.zip, enable it, then use
File → Import → Headhunter AOB.

Imports:
  AOB mesh  → Blender Mesh + optional Armature (bones from 3DTM)
  AOA/AIA   → Blender Action(s) on the armature  (auto-detected from same dir)
  PVR       → Blender Image + Material node (auto-detected from same AHF dir)
"""

bl_info = {
    "name":        "Headhunter (Dreamcast) AOB/AOA/PVR Importer",
    "author":      "theSilviteElders",
    "version":     (1, 0, 0),
    "blender":     (4, 0, 0),
    "location":    "File > Import > Headhunter AOB",
    "description": "Import Dreamcast Headhunter .AOB models, .AOA/.AIA animations, .PVR textures",
    "category":    "Import-Export",
}

import bpy
import os
import math
from bpy.props import StringProperty, BoolProperty
from bpy_extras.io_utils import ImportHelper
from mathutils import Vector, Matrix, Quaternion


# ── Helpers ────────────────────────────────────────────────────────────────────

def _co(v):
    """Swap Y/Z for Blender Z-up convention."""
    return (v[0], -v[2], v[1])


def _find_in_dir(directory, stem, extensions):
    """Find stem+ext in directory (case-insensitive). Returns full path or None."""
    try:
        for fname in os.listdir(directory):
            base, ext = os.path.splitext(fname)
            if base.upper() == stem.upper() and ext.upper() in {e.upper() for e in extensions}:
                return os.path.join(directory, fname)
    except OSError:
        pass
    return None


def _find_sibling(directory, stem, extensions):
    """Find stem+ext near directory (case-insensitive).
    Searches: same dir → ../../TEXTURE/<leaf>/ (AHF layout: OBJECT/JACK/ vs TEXTURE/JACK/).
    """
    result = _find_in_dir(directory, stem, extensions)
    if result:
        return result
    # AHF archive layout: OBJECT/<leaf>/ ↔ TEXTURE/<leaf>/
    leaf = os.path.basename(directory)
    texture_dir = os.path.join(directory, os.pardir, os.pardir, 'TEXTURE', leaf)
    return _find_in_dir(os.path.normpath(texture_dir), stem, extensions)


# ── Mesh creation ──────────────────────────────────────────────────────────────

def _build_mesh(model, name, use_yup_swap):
    """Create a Blender Mesh from an aob_reader model dict.
    Returns (mesh_object, {bone_slot: vertex_group}).
    """
    from . import aob_reader

    verts_raw = model['draw_verts'] if model['draw_verts'] else model['vertices']
    has_uv    = bool(model['draw_verts'])

    # Coordinate transform
    if use_yup_swap:
        co = lambda v: (v[0], -v[2], v[1])
    else:
        co = lambda v: (v[0],  v[1],  v[2])

    blender_verts = [co(v) for v in verts_raw]

    # Build face list
    if has_uv:
        faces = aob_reader.prim_restart_to_tris(model['draw_indices'])
    else:
        all_tris = []
        for obj in model['objects']:
            for surf in obj['surfaces']:
                tris = aob_reader.strips_to_tris(
                    surf['indices'], surf['strip_lens'],
                    model['seam_map'], len(model['vertices'])
                )
                all_tris.extend(tris)
        faces = all_tris

    # Create mesh
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata(blender_verts, [], faces)
    mesh.update()

    # UV layer
    if has_uv and faces:
        uv_layer = mesh.uv_layers.new(name="UVMap")
        dv = model['draw_verts']
        for poly in mesh.polygons:
            for li in poly.loop_indices:
                vi = mesh.loops[li].vertex_index
                if vi < len(dv):
                    uv_layer.data[li].uv = (dv[vi][3], 1.0 - dv[vi][4])

    # Vertex colors (ARGB from POIN/ARGB tags)
    if model['vert_argb'] and not has_uv:
        vc = mesh.color_attributes.new(name="Col", type='BYTE_COLOR', domain='POINT')
        for i, argb in enumerate(model['vert_argb']):
            a = ((argb >> 24) & 0xFF) / 255.0
            r = ((argb >> 16) & 0xFF) / 255.0
            g = ((argb >>  8) & 0xFF) / 255.0
            b = ( argb        & 0xFF) / 255.0
            if i < len(vc.data):
                vc.data[i].color = (r, g, b, a)

    obj = bpy.data.objects.new(name, mesh)
    return obj


# ── Matrix helpers ─────────────────────────────────────────────────────────────

def _mat_mul_3x4(a, b):
    """3×4 row-major matrix multiply: a × b (column-vector convention v'=M×v).
    Translation is at indices [3],[7],[11]. Returns 12-element list."""
    out = [0.0] * 12
    for r in range(3):
        for c in range(3):
            out[r*4+c] = a[r*4+0]*b[0*4+c] + a[r*4+1]*b[1*4+c] + a[r*4+2]*b[2*4+c]
        out[r*4+3] = a[r*4+0]*b[3] + a[r*4+1]*b[7] + a[r*4+2]*b[11] + a[r*4+3]
    return out

_MAT_IDENTITY = [1,0,0,0, 0,1,0,0, 0,0,1,0]


# ── Armature creation ──────────────────────────────────────────────────────────

def _build_armature(model, name, use_yup_swap):
    """Create a Blender Armature from the bone list.
    Returns armature object, or None if no bones.
    Bone names: 'bone_{slot}' where slot is the depth-first sequential index.

    3DTM matrices are LOCAL (relative to parent). World positions are computed
    by multiplying through the hierarchy before placing bones in edit mode.
    """
    if not model['bones']:
        return None

    # Build slot → bone_info map for world-matrix accumulation
    slot_to_bone = {b['slot']: b for b in model['bones'] if b['slot'] >= 0}

    # Compute world matrices (game Y-up space) in topological order (parents before children)
    world_mats = {}

    def _get_world(slot):
        if slot in world_mats:
            return world_mats[slot]
        b = slot_to_bone.get(slot)
        if b is None:
            world_mats[slot] = list(_MAT_IDENTITY)
            return world_mats[slot]
        ps = b.get('parent_slot', -1)
        parent_world = _get_world(ps) if ps >= 0 else list(_MAT_IDENTITY)
        world_mats[slot] = _mat_mul_3x4(parent_world, b['mat'])
        return world_mats[slot]

    for b in model['bones']:
        if b['slot'] >= 0:
            _get_world(b['slot'])

    # Create armature in edit mode
    arm = bpy.data.armatures.new(name + "_Armature")
    arm_obj = bpy.data.objects.new(name + "_Armature", arm)
    bpy.context.collection.objects.link(arm_obj)
    bpy.context.view_layer.objects.active = arm_obj
    bpy.ops.object.mode_set(mode='EDIT')

    for bone_info in model['bones']:
        slot = bone_info['slot']
        if slot < 0:
            continue
        bname = f"bone_{slot}"
        if bname in arm.edit_bones:
            continue

        wm = world_mats.get(slot, _MAT_IDENTITY)
        # World translation and local-Y direction (bone points along local Y in game space)
        tx, ty, tz = wm[3], wm[7], wm[11]
        yx, yy, yz = wm[1], wm[5], wm[9]

        if use_yup_swap:
            head = Vector((tx, -tz, ty))
            ydir = Vector((yx, -yz, yy))
        else:
            head = Vector((tx,  ty, tz))
            ydir = Vector((yx,  yy, yz))

        eb = arm.edit_bones.new(bname)
        eb.head = head
        ln = ydir.length
        if ln > 1e-4:
            eb.tail = head + ydir.normalized() * 0.05
        else:
            eb.tail = head + Vector((0.0, 0.0, 0.05))

    # Wire parent-child relationships (parent_slot from TREE/CHLD hierarchy)
    for bone_info in model['bones']:
        slot = bone_info['slot']
        ps   = bone_info.get('parent_slot', -1)
        if ps < 0:
            continue
        bname = f"bone_{slot}"
        pname = f"bone_{ps}"
        if bname in arm.edit_bones and pname in arm.edit_bones:
            arm.edit_bones[bname].parent = arm.edit_bones[pname]

    bpy.ops.object.mode_set(mode='OBJECT')
    return arm_obj


# ── Vertex groups (skinning) ───────────────────────────────────────────────────

def _apply_weights(mesh_obj, arm_obj, vert_weights):
    """Add vertex groups for BWGT bone weights."""
    if not vert_weights or arm_obj is None:
        return
    for vi, influences in vert_weights.items():
        for bone_slot, weight in influences:
            group_name = f"bone_{bone_slot}"
            if group_name not in mesh_obj.vertex_groups:
                mesh_obj.vertex_groups.new(name=group_name)
            mesh_obj.vertex_groups[group_name].add([vi], weight, 'REPLACE')


# ── Materials / textures ───────────────────────────────────────────────────────

def _make_material(tex_name, pvr_path):
    """Create a Blender Material with an Image Texture node."""
    from . import pvr_reader

    mat = bpy.data.materials.new(name=tex_name)
    mat.use_nodes = True
    nodes = mat.node_tree.nodes
    links = mat.node_tree.links
    nodes.clear()

    bsdf = nodes.new('ShaderNodeBsdfPrincipled')
    bsdf.location = (200, 300)
    out  = nodes.new('ShaderNodeOutputMaterial')
    out.location  = (500, 300)
    links.new(bsdf.outputs['BSDF'], out.inputs['Surface'])

    result = pvr_reader.decode(pvr_path)
    if result:
        w, h, rgba = result
        img = bpy.data.images.new(tex_name, w, h, alpha=True)
        # Blender expects float RGBA pixels, bottom-up row order
        pixels = [c / 255.0 for c in rgba]
        img.pixels = pixels
        img.pack()

        tex_node = nodes.new('ShaderNodeTexImage')
        tex_node.image    = img
        tex_node.location = (-200, 300)
        links.new(tex_node.outputs['Color'], bsdf.inputs['Base Color'])
        links.new(tex_node.outputs['Alpha'], bsdf.inputs['Alpha'])
        mat.blend_method = 'BLEND'

    return mat


def _assign_materials(mesh_obj, model, aob_dir):
    """Assign materials to mesh object based on surface texture names."""
    try:
        from . import pvr_reader
        has_pvr = True
    except ImportError:
        has_pvr = False

    tex_cache = {}
    face_idx  = 0

    for obj_data in model['objects']:
        for surf in obj_data['surfaces']:
            tex = surf.get('texture', '')
            if not tex:
                face_idx += surf.get('_tri_count', 0)
                continue

            if tex not in mesh_obj.data.materials:
                if tex not in tex_cache:
                    pvr_path = None
                    if has_pvr:
                        pvr_path = _find_sibling(aob_dir, tex, {'.PVR', '.pvr'})
                    if pvr_path:
                        mat = _make_material(tex, pvr_path)
                    else:
                        mat = bpy.data.materials.new(name=tex)
                    tex_cache[tex] = mat
                mesh_obj.data.materials.append(tex_cache[tex])


# ── Animation import ───────────────────────────────────────────────────────────

def _import_animation(arm_obj, clips):
    """Create Blender Actions from AOA/AIA clip list."""
    if not arm_obj or not clips:
        return

    if arm_obj.animation_data is None:
        arm_obj.animation_data_create()

    for clip in clips:
        action = bpy.data.actions.new(clip['name'])
        kf = clip['keyframes']
        fps = bpy.context.scene.render.fps

        # Gather FCurves per bone
        for (bi, fi), (tx, ty, tz, qx, qy, qz, qw) in kf.items():
            bname    = f"bone_{bi}"
            dp_loc   = f'pose.bones["{bname}"].location'
            dp_rot   = f'pose.bones["{bname}"].rotation_quaternion'
            frame    = fi + 1  # Blender frames are 1-based

            for ch, val in enumerate([tx, ty, tz]):
                fc = action.fcurves.find(dp_loc, index=ch)
                if fc is None:
                    fc = action.fcurves.new(dp_loc, index=ch)
                fc.keyframe_points.insert(frame, val)

            for ch, val in enumerate([qw, qx, qy, qz]):
                fc = action.fcurves.find(dp_rot, index=ch)
                if fc is None:
                    fc = action.fcurves.new(dp_rot, index=ch)
                fc.keyframe_points.insert(frame, val)

        for fc in action.fcurves:
            fc.update()

        # Assign first clip immediately; others go into NLA
        if arm_obj.animation_data.action is None:
            arm_obj.animation_data.action = action
        else:
            track = arm_obj.animation_data.nla_tracks.new()
            track.name = clip['name']
            n_frames = clip['frame_count']
            track.strips.new(clip['name'], 1, action)


# ── Main import operator ───────────────────────────────────────────────────────

class ImportAOB(bpy.types.Operator, ImportHelper):
    bl_idname      = "import_scene.headhunter_aob"
    bl_label       = "Import Headhunter AOB"
    bl_description = "Import a Headhunter (Dreamcast) .AOB model"
    bl_options     = {'UNDO'}

    filename_ext = ".AOB"
    filter_glob: StringProperty(default="*.AOB;*.aob", options={'HIDDEN'})

    import_aoa: BoolProperty(
        name="Import animations (AOA/AIA)",
        description="Auto-import matching .AOA / .AIA from same directory",
        default=True,
    )
    import_pvr: BoolProperty(
        name="Import textures (PVR)",
        description="Auto-import matching .PVR textures",
        default=True,
    )
    yup_to_zup: BoolProperty(
        name="Y-up → Z-up",
        description="Convert from Dreamcast Y-up to Blender Z-up",
        default=True,
    )

    def execute(self, context):
        from . import aob_reader

        path    = self.filepath
        aob_dir = os.path.dirname(path)
        stem    = os.path.splitext(os.path.basename(path))[0]

        model = aob_reader.load(path)
        if model is None:
            self.report({'ERROR'}, f"Failed to parse '{path}'")
            return {'CANCELLED'}

        if not model['vertices']:
            self.report({'WARNING'}, "AOB has no vertices")
            return {'CANCELLED'}

        # ── Mesh ──
        mesh_obj = _build_mesh(model, stem, self.yup_to_zup)
        context.collection.objects.link(mesh_obj)

        # ── Armature ──
        arm_obj = None
        if model['bones']:
            arm_obj = _build_armature(model, stem, self.yup_to_zup)
            if arm_obj:
                mesh_obj.parent = arm_obj
                mod = mesh_obj.modifiers.new(name="Armature", type='ARMATURE')
                mod.object = arm_obj

        # ── Vertex groups (BWGT skinning) ──
        if model['vert_weights']:
            _apply_weights(mesh_obj, arm_obj, model['vert_weights'])

        # ── Textures / materials ──
        if self.import_pvr:
            _assign_materials(mesh_obj, model, aob_dir)

        # ── Animations ──
        if self.import_aoa and arm_obj:
            from . import aoa_reader
            all_clips = []
            # Prefer same-stem file (JACK.AOB → JACK.AOA); fall back to every
            # AOA/AIA in the directory (JACKHALFACTION.AOB → WALK.AOA, STAND.AOA…)
            aoa_path = (_find_sibling(aob_dir, stem, {'.AOA', '.aoa'}) or
                        _find_sibling(aob_dir, stem, {'.AIA', '.aia'}))
            if aoa_path:
                all_clips.extend(aoa_reader.load(aoa_path) or [])
            else:
                try:
                    for fname in sorted(os.listdir(aob_dir)):
                        if os.path.splitext(fname)[1].upper() in {'.AOA', '.AIA'}:
                            clips = aoa_reader.load(os.path.join(aob_dir, fname))
                            if clips:
                                all_clips.extend(clips)
                except OSError:
                    pass
            if all_clips:
                _import_animation(arm_obj, all_clips)

        # ── Select imported objects ──
        bpy.ops.object.select_all(action='DESELECT')
        mesh_obj.select_set(True)
        if arm_obj:
            arm_obj.select_set(True)
        context.view_layer.objects.active = mesh_obj

        n_verts  = len(model['vertices'])
        n_bones  = len(model['bones'])
        n_tris   = len(mesh_obj.data.polygons)
        has_uv   = bool(model['draw_verts'])
        has_wgts = bool(model['vert_weights'])
        self.report({'INFO'},
            f"Imported '{stem}': {n_verts} verts, {n_tris} tris, "
            f"{n_bones} bones, UV={'yes' if has_uv else 'no'}, "
            f"weights={'yes' if has_wgts else 'no'}")
        return {'FINISHED'}


# ── Registration ───────────────────────────────────────────────────────────────

def menu_func_import(self, context):
    self.layout.operator(ImportAOB.bl_idname, text="Headhunter AOB (.aob)")


def register():
    bpy.utils.register_class(ImportAOB)
    bpy.types.TOPBAR_MT_file_import.append(menu_func_import)


def unregister():
    bpy.types.TOPBAR_MT_file_import.remove(menu_func_import)
    bpy.utils.unregister_class(ImportAOB)


if __name__ == "__main__":
    register()
