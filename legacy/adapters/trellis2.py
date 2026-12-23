"""Image -> GLB with TRELLIS.2 (run inside its own Linux/WSL2 environment: 24 GB GPU).
Follows the example on the model card; check it against the version you install.
LICENCE: the original pipeline needs nvdiffrast/nvdiffrec, which are non-commercial. The ComfyUI route avoids them."""
import sys
def main(inp, out, seed=1, tris=100000):
    from PIL import Image
    from trellis2.pipelines import Trellis2ImageTo3DPipeline
    import o_voxel, torch
    torch.manual_seed(int(seed)); p = Trellis2ImageTo3DPipeline.from_pretrained("microsoft/TRELLIS.2-4B"); p.cuda()
    m = p.run(Image.open(inp))[0]; m.simplify(16777216)
    o_voxel.postprocess.to_glb(vertices=m.vertices, faces=m.faces, attr_volume=m.attrs, coords=m.coords, attr_layout=m.layout, voxel_size=m.voxel_size,
        aabb=[[-.5, -.5, -.5], [.5, .5, .5]], decimation_target=int(tris), texture_size=2048, remesh=True).export(out)
if __name__ == "__main__": main(*sys.argv[1:])
