"""Bake continuous planter relief for dark, loose loam. Run from the repository root."""
import copy
import json
from pathlib import Path
from types import SimpleNamespace

import numpy as np
from PIL import Image

from macro_sand_grass import normal_map, srgb
from macro_vegetation_profiles import SOIL_RELIEF, soil_profile
from museum_showcase import Scene
from soil_surface import soil_surface

SOIL_TEXTURE_SIZE = 256
# Relief tiles (crumb geometry) around the eye: (2*RELIEF_HALF+1)^2 cells of 4 cm. Crumbs are full in the
# inner (2*RELIEF_HALF-1)^2 cells and fade out across the outer ring, so the group meets the smoother
# transition ring without a line.
RELIEF_HALF = 1


def bake(out):
    tile = .040
    color, height, rough = soil_surface(512, SOIL_RELIEF)
    # The mineral field contributes fine inclusions. Connected, multi-scale
    # clumps and recessed seams dominate the organic layer of the planter.
    rng = np.random.default_rng(3191629)

    def field(cells):
        grid = rng.standard_normal((cells, cells)).astype("f")
        return np.asarray(Image.fromarray(grid).resize((1024, 1024), Image.Resampling.BICUBIC))

    # Stamp embedded, fractured clods in loose patches. Vary their size,
    # packing and elevation independently to leave exposed soil between them.
    bank = .62*field(12) + .32*field(27)
    aggregate = field(115)*.42 + field(226)*.19
    edge = field(87)*.13 + field(202)*.07
    packing = np.clip(.58 + .27*field(9), .16, .95)
    clods = np.zeros_like(bank)
    tint = np.ones_like(bank)
    for count, small, large, rise in ((530, 9, 36, .00042), (4300, 3, 13, .00017)):
        for _ in range(count):
            x,y = rng.integers(0,1024,2)
            if rng.random() > packing[y,x]:
                continue
            radius = rng.uniform(small,large)
            aspect = rng.uniform(.42,.94)
            a = rng.uniform(0,np.pi)
            k = int(radius*1.3)+1
            patch = np.s_[max(y-k,0):min(y+k+1,1024),max(x-k,0):min(x+k+1,1024)]
            v,u = np.mgrid[patch]
            u,v = (u-x)/radius,(v-y)/radius
            dx = u*np.cos(a) + v*np.sin(a)
            dy = (v*np.cos(a) - u*np.sin(a))/aspect
            dome = np.clip(1 - dx*dx - dy*dy + edge[patch], 0., 1.)
            top = rise * rng.uniform(.42,1.) * dome**.72
            tint[patch] = np.where(top > clods[patch],rng.uniform(.54,1.42),tint[patch])
            clods[patch] = np.maximum(clods[patch],top)
    relief = np.clip(clods/.00031 + .28*bank + .18*aggregate,-1.,1.)
    seam = np.clip(.5 - .42*bank - relief,0.,1.)
    height = .000025 + .000115*bank + .000052*aggregate + clods + .13*(height-.00015)
    # Fractured aggregates share the underlying bed. Break their domed
    # tops into adjoining crumbs and bury the lower portions in the bed.
    fragments = .72*field(159) + .49*field(316) + .27*field(457)
    fissure = np.exp(-((fragments + .12*aggregate)/.29)**2)
    clusters = .64*field(37) + .36*field(72)
    loose = np.clip(.68 + .46*clusters, .22, 1.)
    height += (loose*(.000059*np.tanh(fragments) - .000064*fissure)
               - .34*clods + .000048*aggregate + .000134*clusters)
    # Pack chips preferentially on the shoulders of the existing clods.
    # Periodic splats form a single envelope, so overlapping crumbs cannot
    # z-fight. Use the same envelope for geometry, cavities and normal maps.
    chips = np.zeros_like(height)
    for count, radius, rise in ((5100, 13, .00028), (18500, 6, .00014)):
        row, col = rng.integers(0, len(height), (2, count))
        keep = rng.random(count) < np.clip(.73 + .2*relief[row,col], .35, .96)
        row, col = row[keep,None], col[keep,None]
        dv, du = np.mgrid[-radius:radius+1, -radius:radius+1].reshape(2,-1)
        angle = rng.uniform(0,np.pi,row.shape)
        scale = rng.uniform(.44,1.,row.shape)*radius
        x = (du*np.cos(angle) + dv*np.sin(angle))/scale
        z = (dv*np.cos(angle) - du*np.sin(angle))/(scale*rng.uniform(.5,1.,row.shape))
        inside = np.nonzero(x*x + z*z < 1.)
        ij = ((row + dv)[inside] % len(height), (col + du)[inside] % len(height))
        cap = np.clip(1.-(x*x+z*z)[inside] + .16*fragments[ij], 0., 1.)
        np.maximum.at(chips, ij, rise*(scale[:,0][inside[0]]/radius)*cap**.54)
    height = .64*height + 1.36*chips - .000064
    tint *= .84 + .54*np.clip(chips/.00018,0.,1.)
    # Fine pores affect pigment and roughness only. Keep them out of the
    # displaced silhouette so highlights do not turn into repeated spikes.
    pore = field(472)
    occlusion = np.clip(.75 + .32*clusters - .43*fissure + .18*relief - .22*seam + .13*aggregate, .12, 1.)
    pigment = np.clip(.86 - .47*fissure + .29*aggregate + .27*pore + .10*bank, .19, 1.7)
    color = color * np.array([.96, .595, .37]) * (pigment*occlusion*tint)[..., None]
    rough = np.clip(.98 + .025*(rough-.9) + .012*pore, .96, 1.)
    # Filter the broad chart in linear space. Grain facets, depth, pigment
    # variation and their shadows are evaluated by MACRO at the ray hit.
    def resample(values, n):
        return np.asarray(Image.fromarray(values.astype("f")).resize((n,n), Image.Resampling.BICUBIC))

    def box(values):
        return values.reshape(512,2,512,2,*values.shape[2:]).mean((1,3))

    # Short-range occlusion survives mip filtering when a clod is smaller
    # than a screen pixel. Measure the surrounding horizon on the periodic
    # substrate without baking a sun direction or painting fake grain edges.
    horizon = np.zeros_like(height)
    for axis in (0,1):
        for direction in (-1,1):
            slope = np.maximum.reduce([(np.roll(height,direction*r,axis=axis)-height)
                                       / (r*tile/len(height)) for r in (6,14,28,56)])
            horizon += np.arctan(np.maximum(0., slope))*.25
    cavities = np.exp(-1.65*horizon)
    occlusion *= cavities
    pigment = box(np.maximum(color, 0)*cavities[...,None])
    peak = pigment.max(axis=-1)
    excess = np.maximum(peak-.011, 0.)
    pigment *= np.minimum(1., (.011 + excess/(1.+excess/.024))/np.maximum(peak, 1e-8))[...,None]
    albedo = srgb(pigment)
    q = np.rint(np.clip(.5 + .5 * height / SOIL_RELIEF, 0, 1) * 255) / 255
    h = (2*q - 1) * SOIL_RELIEF
    scene = Scene()

    def texture(key, values):
        name = "soil_" + key + ".png"
        if values.ndim == 2:
            values = np.repeat(values[..., None], 3, axis=2)
        # Shipped soil maps are 256 x 256: MACRO grains and the relief mesh carry the finer detail.
        while values.shape[0] > SOIL_TEXTURE_SIZE:
            n = values.shape[0] // 2
            values = values.reshape(n, 2, n, 2, values.shape[2]).mean((1, 3))
        Image.fromarray(np.uint8(np.clip(values, 0, 1)*255 + .5)).save(out / name)
        return scene.tex(name)

    # MACRO analytic height accepts at most 512 texels on each axis.
    # All material inputs use the same bounded chart.
    bounded = box(q)
    # A 512-wide chart has 78 µm texels. Ordinary grass shots cover several
    # such texels per pixel, fading height tracing out. Use the same low-pass
    # field for both channels at 625 µm pitch on the flat base mesh.
    broad = bounded.reshape(64,8,64,8).mean(axis=(1,3))
    def save_rgb(key, values):
        Image.fromarray(np.uint8(np.clip(values,0,1)*255+.5)).save(out / ("soil_"+key+".png"))
    save_rgb("base_height", np.repeat(broad[...,None],3,axis=2))
    save_rgb("base_normal", normal_map((2*broad-1)*SOIL_RELIEF, (tile,tile)))
    profile = soil_profile(texture("height", bounded))
    profile["tileMetres"] = [tile, tile]
    # Dense analytic grains sit on the continuous substrate. The relief
    # envelope only covers unresolved detail, not the mesh height again.
    profile.update(density=.94, maxDisplacementMetres=.00014)
    profile["grain"].update(layoutVersion=10, cellMetres=.00012, minDiameter=.000075,
                            maxDiameter=.000218, maxHeight=.000055, minAspect=.61,
                            microShadowStrength=.68)
    # Darker, browner soil: less of the pale grain pigment over the dark chart, half albedo.
    profile["appearance"].update(grainMix=.5, grainTint=.2)
    profile["appearance"].update(roughnessVariation=.015, dielectricIor=1.17, diffuseCoupling=.15)
    # Avoid applying the mesh slope twice. Leave only the residual between
    # the substrate and the 512-wide chart in tangent space.
    chart = (2*bounded-1)*SOIL_RELIEF
    normals = normal_map(.78*(chart-resample(resample(chart,129),512)), (tile,tile))
    orm = box(np.stack((occlusion, rough, np.zeros_like(rough)), axis=-1))
    pbr = dict(baseColorTexture=texture("albedo", albedo), baseColorFactor=[.5, .5, .5, 1], metallicFactor=0,
               metallicRoughnessTexture=texture("orm", orm), roughnessFactor=1)
    scene.materials.append(dict(name="Planter soil relief", pbrMetallicRoughness=pbr,
                                occlusionTexture=pbr["metallicRoughnessTexture"],
                                normalTexture=texture("normal", normals),
                                extras={"aiverseMacro": profile}))
    # Both LODs meet on the same piecewise linear boundary. Preserve the
    # height of the bed there instead of sinking each tile into the disc.
    intervals = 32
    RELIEF_TILES = [(x, z) for x in range(-RELIEF_HALF, RELIEF_HALF+1) for z in range(-RELIEF_HALF, RELIEF_HALF+1)]
    coarse = resample(h, intervals+1).copy()
    coarse[:, 0] = coarse[:, -1] = .5*(coarse[:, 0] + coarse[:, -1])
    coarse[0] = coarse[-1] = .5*(coarse[0] + coarse[-1])
    def surface(coords, elevation, name):
        n = len(coords)
        u,v = np.meshgrid(coords,coords)
        x,z = (u-.5)*tile, (v-.5)*tile
        base = elevation.astype(float)
        # Approach the shared edge over a narrow band without flattening it.
        for plane, field in ((base, coarse), (base.T, coarse.T)):
            edge = np.interp(coords, np.linspace(0, 1, len(field)), field[0])
            for side in (plane, plane[::-1]):
                width = max(1, (n-1)//128)
                w = np.linspace(1.,0.,width+1)[:,None]
                side[:width+1] += w*w*(3-2*w)*(edge-side[0])
        y = .00048 + 1.17*base
        dz,dx = np.gradient(y, coords*tile, coords*tile)
        dz[0] = dz[-1] = (y[1]-y[-2])/(2*tile*coords[1])
        dx[:,0] = dx[:,-1] = (y[:,1]-y[:,-2])/(2*tile*coords[1])
        for field in (y,dz,dx):
            assert np.allclose(field[0],field[-1]) and np.allclose(field[:,0],field[:,-1])
        normals = np.stack((-dx,np.ones_like(y),-dz), -1)
        a = np.arange(n*n).reshape(n,n)[:-1,:-1]
        indices = np.stack((a,a+n,a+n+1,a,a+n+1,a+1), -1)
        mesh = SimpleNamespace(p=np.stack((x,y,z),-1).reshape(-1,3),
                  n=normals.reshape(-1,3), uv=np.stack((u,v),-1).reshape(-1,2),
                  i=indices.ravel().tolist())
        if name == "soil-relief":
            # One mesh per tile of the relief group: the crumbs flatten and thin out across the
            # outer ring of tiles, so the group meets the smooth transition ring without a visible line.
            # The centre tile (mesh 0) keeps every crumb; the same rng state gives every tile the same
            # crumb layout.
            state = rng.bit_generator.state
            for tx, tz in RELIEF_TILES:
                rng.bit_generator.state = state
                variant = copy.deepcopy(mesh)
                add_crumbs(variant, y, (tx, tz))
                scene.add(name if (tx, tz) == (0, 0) else f"{name}-{tx}-{tz}", variant, 0)
            return
        scene.add(name, mesh, 0)

    def add_crumbs(mesh, bed, offset=(0, 0)):
        # Spend the difference between the 193 and 129 grids on irregular
        # shoulders and crowns. Sample the actual supporting triangle at
        # every rim vertex, including on slopes. No separate draw per chip.
        count = 1850
        weight = box(chips).copy()
        weight[:9] = weight[-9:] = weight[:, :9] = weight[:, -9:] = 0
        sites = rng.choice(weight.size, count, replace=False, p=weight.ravel()/weight.sum())
        centres = (np.stack((sites%512,sites//512),1)+.5)/512
        radius = rng.uniform(.00013,.00052,(count,1))
        angle = rng.uniform(0,2*np.pi,(count,1)) + np.arange(5)*2*np.pi/5
        ring = np.stack((np.cos(angle),np.sin(angle)),2)*rng.uniform(.76,1.2,(count,5,1))
        ring[:,:,1] *= rng.uniform(.70,1.,(count,1))
        offsets = np.concatenate((ring,ring*rng.uniform(.52,.84,(count,5,1)),
                                  rng.uniform(-.15,.15,(count,1,2))),1)
        uv = centres[:,None,:] + offsets*radius[:,:,None]/tile
        # Distance of each crumb to the outer edge of the relief group, in tiles: full crumbs inside the
        # centre tile, none at the edge. Faded crumbs shrink and flatten; the faintest are dropped.
        edge = RELIEF_HALF + .5 - np.max(np.abs(centres - .5 + np.asarray(offset, float)), axis=1)
        fade = np.clip(edge, 0., 1.)
        fade = fade*fade*(3 - 2*fade)
        keep = fade > .04
        centres, fade = centres[keep], fade[keep]
        radius = radius[keep]*(.45 + .55*fade[:,None])
        uv = centres[:,None,:] + (uv[keep] - centres[:,None,:])*(.45 + .55*fade[:,None,None])
        grid = uv*(len(bed)-1)
        ix,iz = grid.astype(int).transpose(2,0,1)
        fx,fz = grid.transpose(2,0,1) - (ix,iz)
        ground = (bed[iz,ix]*(1-np.maximum(fx,fz)) + bed[iz+1,ix+1]*np.minimum(fx,fz)
                  + bed[iz,ix+1]*np.maximum(fx-fz,0) + bed[iz+1,ix]*np.maximum(fz-fx,0))
        lift = np.column_stack((np.full((count,5),-.36),rng.uniform(.21,.43,(count,5)),
                                rng.uniform(.39,.56,count)))
        lift = lift[keep]*fade[:,None]
        count = int(keep.sum())
        px,pz = ((uv-.5)*tile).transpose(2,0,1)
        pos = np.stack((px,ground+lift*radius,pz),2).reshape(-1,3)
        a = np.arange(5)
        b = (a+1)%5
        faces = np.stack((a,a+5,b, b,a+5,b+5, a+5,np.full(5,10),b+5),1).reshape(-1,3)
        faces = (faces + 11*np.arange(count)[:,None,None]).reshape(-1,3)
        p0,p1,p2 = pos[faces].transpose(1,0,2)
        normals = np.zeros_like(pos)
        area = np.cross(p1-p0,p2-p0)
        for ids in faces.T:
            np.add.at(normals,ids,area)
        mesh.i.extend((faces+len(mesh.p)).ravel().tolist())
        mesh.p = np.vstack((mesh.p,pos))
        # Give the sloping sides a little more chart area than a vertical
        # projection to keep the mineral pattern from stretching downhill.
        chip_uv = centres[:,None,:] + 1.18*(uv-centres[:,None,:])
        mesh.uv = np.vstack((mesh.uv,chip_uv.reshape(-1,2)))
        mesh.n = np.vstack((mesh.n,normals))

    surface(np.linspace(0,1,129), resample(h,129), "soil-relief")
    surface(np.linspace(0,1,intervals+1), coarse, "soil-distance")
    surface(np.linspace(0,1,129), resample(h,129), "soil-middle")
    # MACRO 2 retains the continuous chart outside the nine grain tiles.
    # Taper its height and slope radially into the main disc. The inner edge
    # samples the same coarse vertices as both neighbouring mesh LODs.
    middle = copy.deepcopy(scene.materials[0])
    # Only the close material resolves secondary strata of the same chart.
    # Leave the filtered base and transition ring at their previous contrast.
    profile["appearance"]["strength"] = .52
    middle["name"] = "Planter continuous height"
    middle["extras"]["aiverseMacro"]["maxDetail"] = 2
    # Height tracing requires a matched normal/height pair on the same grid.
    middle["normalTexture"] = texture("transition_normal", normal_map(
        (2*bounded-1)*SOIL_RELIEF, (tile,tile)))
    scene.materials.append(middle)
    half = (2*RELIEF_HALF+9)*intervals//2
    z,x = np.mgrid[-half:half+1,-half:half+1]
    u,v = x/intervals, z/intervals
    distance = np.hypot(u,v)
    a = np.clip((distance-(RELIEF_HALF+1.15))/3.25, 0., 1.)
    weight = 1.-a*a*(3.-2.*a)
    level = coarse[(z+intervals//2)%intervals,(x+intervals//2)%intervals]
    y = (.00056 + 1.17*level)*weight - .00008
    dz,dx = np.gradient(y, tile/intervals)
    n = np.stack((-dx,np.ones_like(y),-dz),-1)
    side = 2*half+1
    cells = np.arange(side*side).reshape(side,side)[:-1,:-1]
    keep = ((np.maximum(abs(x[:-1,:-1]+.5),abs(z[:-1,:-1]+.5))>(RELIEF_HALF+.5)*intervals)
            & (distance[:-1,:-1]<RELIEF_HALF+4.46))
    i = cells[keep]
    idx = np.stack((i,i+side,i+side+1,i,i+side+1,i+1),-1)
    scene.add("soil-transition", SimpleNamespace(p=np.stack((u*tile,y,v*tile),-1).reshape(-1,3),
              n=n.reshape(-1,3), uv=np.stack((u+.5,v+.5),-1).reshape(-1,2),
              i=idx.ravel().tolist()), 1)
    path = out / "soil-relief.gltf"
    scene.write(path)
    doc = json.loads(path.read_bytes())
    # Keep the centre relief tile as mesh 0 and the shared LODs (distance, middle, transition) as 1..3,
    # then the eight faded relief tiles; each relief tile switches to the same shared LODs.
    names = [m.get("name") for m in doc["meshes"]]
    order = [names.index(n) for n in ("soil-relief", "soil-distance", "soil-middle", "soil-transition")]
    order += [names.index(f"soil-relief-{x}-{z}") for x, z in RELIEF_TILES if (x, z) != (0, 0)]
    transition = next(n for n in doc["nodes"] if n.get("mesh") == order[3])
    transition["mesh"] = 3
    doc["meshes"] = [doc["meshes"][i] for i in order]
    for m in doc["meshes"][:1] + doc["meshes"][4:]:
        m["extras"] = {"aiverseLods": [{"mesh": 2, "maxPixels": 440}, {"mesh": 1, "maxPixels": 105}]}
    neighbours = [t for t in RELIEF_TILES if t != (0, 0)]
    def tile_mesh(x, z):
        return 0 if (x, z) == (0, 0) else 4 + neighbours.index((x, z))
    doc["nodes"] = [dict(mesh=tile_mesh(x, z), name=f"soil-{x}-{z}", translation=[x*tile,0,z*tile])
                    for x, z in RELIEF_TILES] + [transition]
    doc["scenes"][0]["nodes"] = list(range(len(doc["nodes"])))
    path.write_text(json.dumps(doc))


if __name__ == "__main__":
    bake(Path("demos/museum/macro/specimens"))
