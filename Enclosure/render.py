"""Quick matplotlib previews (no CAD viewer needed): iso view + half section."""

from __future__ import annotations

from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402
import numpy as np  # noqa: E402
from mpl_toolkits.mplot3d.art3d import Poly3DCollection  # noqa: E402

from build123d import Align, Box  # noqa: E402

LIGHT = np.array([0.4, -0.6, 0.7])
LIGHT = LIGHT / np.linalg.norm(LIGHT)


def _tris(shape, tol=0.1):
    try:
        verts, tris = shape.tessellate(tol, 0.3)
    except ValueError:  # empty shape (e.g. a part wholly removed by the section cut)
        return np.zeros((0, 3, 3))
    if not tris:
        return np.zeros((0, 3, 3))
    v = np.array([[p.X, p.Y, p.Z] for p in verts])
    return v[np.array(tris)]


def _draw(ax, items, elev, azim):
    polys, cols = [], []
    for shape, rgb in items:
        tri = _tris(shape)
        if len(tri) == 0:
            continue
        n = np.cross(tri[:, 1] - tri[:, 0], tri[:, 2] - tri[:, 0])
        nn = np.linalg.norm(n, axis=1, keepdims=True)
        n = np.divide(n, nn, out=np.zeros_like(n), where=nn > 0)
        shade = 0.35 + 0.65 * np.abs(n @ LIGHT)
        polys.append(tri)
        cols.append(np.clip(np.outer(shade, rgb), 0, 1))
    allp, allc = np.concatenate(polys), np.concatenate(cols)
    ax.add_collection3d(Poly3DCollection(allp, facecolors=allc, edgecolors="none"))
    lo, hi = allp.reshape(-1, 3).min(0), allp.reshape(-1, 3).max(0)
    c, r = (lo + hi) / 2, (hi - lo).max() / 2
    ax.set_xlim(c[0] - r, c[0] + r)
    ax.set_ylim(c[1] - r, c[1] + r)
    ax.set_zlim(c[2] - r, c[2] + r)
    ax.set_box_aspect((1, 1, 1))
    ax.view_init(elev=elev, azim=azim)
    ax.set_axis_off()


def _half(shape):
    """Remove the +Y half so the section is visible."""
    keep = Box(400, 400, 400, align=(Align.CENTER, Align.MAX, Align.CENTER))
    return shape & keep


def render_views(items, out: Path, title: str = ""):
    fig = plt.figure(figsize=(15, 5))
    views = [
        ("iso (from above)", items, 25, -60),
        ("iso (from below)", items, -30, -60),
        ("half section", [(_half(s), c) for s, c in items], 15, 90),
    ]
    for i, (name, its, el, az) in enumerate(views, 1):
        ax = fig.add_subplot(1, 3, i, projection="3d")
        _draw(ax, its, el, az)
        ax.set_title(name)
    if title:
        fig.suptitle(title)
    fig.tight_layout()
    fig.savefig(out, dpi=110)
    plt.close(fig)
    print(f"rendered {out}")
