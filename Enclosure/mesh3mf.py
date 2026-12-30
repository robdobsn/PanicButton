"""3MF export shared by the part scripts.

3MF stores each vertex once and is zip-compressed, so it is much smaller than
STL. The tolerances are far finer than a 0.4 mm nozzle can print, but well
above build123d's 0.001 mm default, which made the lettering alone ~400k triangles.

The file is written here (it is just zipped XML) rather than with build123d's
Mesher, which splits compounds into children and rejects the whole export if one
of them meshes to nothing. One shape -> one mesh object; open edges are reported.
"""

from __future__ import annotations

import zipfile
from collections import Counter

from build123d import Mesher, Shape

LINEAR_TOL = 0.01      # mm, max chord deviation
ANGULAR_TOL = 0.2      # rad, max angle between adjacent facets on a curve
MERGE_DIGITS = 5       # vertices equal to 1e-5 mm are shared

_TYPES = ('<?xml version="1.0" encoding="UTF-8"?>\n'
          '<Types xmlns="http://schemas.openxmlformats.org/package/2006/content-types">'
          '<Default Extension="rels" ContentType="application/vnd.openxmlformats-package.relationships+xml"/>'
          '<Default Extension="model" ContentType="application/vnd.ms-package.3dmanufacturing-3dmodel+xml"/>'
          '</Types>')
_RELS = ('<?xml version="1.0" encoding="UTF-8"?>\n'
         '<Relationships xmlns="http://schemas.openxmlformats.org/package/2006/relationships">'
         '<Relationship Target="/3D/3dmodel.model" Id="rel0" '
         'Type="http://schemas.microsoft.com/3dmanufacturing/2013/01/3dmodel"/>'
         '</Relationships>')


def export_3mf(shape: Shape, path: str, name: str | None = None) -> None:
    raw_v, raw_t = Mesher._mesh_shape(shape, LINEAR_TOL, ANGULAR_TOL)

    index, verts, remap = {}, [], []
    for x, y, z in raw_v:
        key = (round(x, MERGE_DIGITS), round(y, MERGE_DIGITS), round(z, MERGE_DIGITS))
        if key not in index:
            index[key] = len(verts)
            verts.append(key)
        remap.append(index[key])
    tris = []
    for a, b, c in raw_t:
        a, b, c = remap[a], remap[b], remap[c]
        if a != b and b != c and c != a:
            tris.append((a, b, c))
    if not tris:
        raise RuntimeError(f"{path}: shape meshed to nothing")

    # every edge of a closed, consistently wound mesh is used once each way
    edges = Counter((a, b) for t in tris for a, b in zip(t, t[1:] + t[:1]))
    bad = sum(1 for (a, b), n in edges.items() if n != 1 or edges.get((b, a)) != 1)
    if bad:
        print(f"  warning: {path}: {bad} non-manifold edges")

    title = name or (shape.label if getattr(shape, "label", "") else "part")
    parts = ['<?xml version="1.0" encoding="UTF-8"?>\n'
             '<model unit="millimeter" xml:lang="en-US" '
             'xmlns="http://schemas.microsoft.com/3dmanufacturing/core/2015/02">'
             f'<resources><object id="1" type="model" name="{title}"><mesh><vertices>']
    parts += [f'<vertex x="{x:g}" y="{y:g}" z="{z:g}"/>' for x, y, z in verts]
    parts.append('</vertices><triangles>')
    parts += [f'<triangle v1="{a}" v2="{b}" v3="{c}"/>' for a, b, c in tris]
    parts.append('</triangles></mesh></object></resources>'
                 '<build><item objectid="1"/></build></model>')

    with zipfile.ZipFile(path, "w", zipfile.ZIP_DEFLATED) as z:
        z.writestr("[Content_Types].xml", _TYPES)
        z.writestr("_rels/.rels", _RELS)
        z.writestr("3D/3dmodel.model", "".join(parts))
