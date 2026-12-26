#!/usr/bin/env python3
"""hero.glb をセガサターン用のデータ (src/hero_data.c) に変換する。

    python tools/convert.py [hero.glb] [--tris 1100]

必要なもの: Python 3 + Pillow、PC 用の gcc
"""
import argparse
import io
import json
import math
import os
import struct
import subprocess
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / "build"
FPS = 24
UNIT = 16           # 1m = 16.0 (src/fx.h の UNIT と同じ)
COMPONENT = {5120: "b", 5121: "B", 5122: "h", 5123: "H", 5125: "I", 5126: "f"}
WIDTH = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4, "MAT4": 16}
CLIPS = ("Idle", "Wave", "Walk")


class Glb:
    def __init__(self, path):
        data = Path(path).read_bytes()
        if data[:4] != b"glTF":
            raise SystemExit(f"GLB ではありません: {path}")
        n = struct.unpack_from("<I", data, 12)[0]
        self.json = json.loads(data[20:20 + n])
        self.bin = data[28 + n:]

    def view(self, i):
        v = self.json["bufferViews"][i]
        o = v.get("byteOffset", 0)
        return self.bin[o:o + v["byteLength"]]

    def raw(self, i):
        """隙間なく詰まったアクセサのバイト列"""
        a = self.json["accessors"][i]
        v = self.json["bufferViews"][a["bufferView"]]
        size = WIDTH[a["type"]] * struct.calcsize(COMPONENT[a["componentType"]])
        if v.get("byteStride", size) != size:
            raise SystemExit("未対応の並びです")
        o = a.get("byteOffset", 0)
        return self.view(a["bufferView"])[o:o + size * a["count"]]

    def values(self, i):
        a = self.json["accessors"][i]
        w = WIDTH[a["type"]]
        x = struct.unpack(f"<{a['count'] * w}{COMPONENT[a['componentType']]}", self.raw(i))
        return [x[k:k + w] for k in range(0, len(x), w)]

    def image(self, texture):
        src = self.json["textures"][texture["index"]]["source"]
        return Image.open(io.BytesIO(self.view(self.json["images"][src]["bufferView"]))).convert("RGB")


def kind(name):
    if name.startswith("Cape"):
        return 1
    if name == "Head":
        return 2
    if name.endswith(("Hand", "Fingers")):
        return 3
    return 0


def sample(times, values, t, step):
    i = 0
    while i + 1 < len(times) - 1 and times[i + 1][0] <= t:
        i += 1
    a, b = values[i], values[min(i + 1, len(values) - 1)]
    d = times[min(i + 1, len(times) - 1)][0] - times[i][0]
    u = 0 if step or d <= 0 else min(1, max(0, (t - times[i][0]) / d))
    if len(a) == 4 and sum(x * y for x, y in zip(a, b)) < 0:
        b = [-x for x in b]
    r = [x + (y - x) * u for x, y in zip(a, b)]
    if len(a) == 4:
        n = sum(x * x for x in r) ** 0.5
        r = [x / n for x in r]
    return r


def fx(x):
    return round(x * 65536)


def rows(m):
    """glTF の行列 (列ごと) を、行ごとの 3x4 にする"""
    return [[m[c * 4 + r] for c in range(4)] for r in range(3)]


def read_mesh(path):
    data = path.read_bytes()
    nv, nq, nt, ntri = struct.unpack_from("<4i", data)
    o = 16
    verts = [struct.unpack_from("<10f4i", data, o + i * 56) for i in range(nv)]
    o += nv * 56
    quads = [struct.unpack_from("<6HI", data, o + i * 16) for i in range(nq)]
    o += nq * 16
    return verts, quads, struct.unpack_from(f"<{nt}H", data, o), ntri


def lines(values, per=16):
    return ",\n".join("    " + ",".join(values[i:i + per]) for i in range(0, len(values), per))


def emit_mesh(name, mesh, inverse, order, names):
    """頂点は、ボーンから見た位置 x 重みにしておく。実行時は行列をかけて足すだけになる"""
    verts, quads, _, ntri = mesh
    inf, vout = [], []
    for v in verts:
        p, n, w, b = v[0:3], v[3:6], v[6:10], v[10:14]
        used = [k for k in range(4) if w[k] > 0]
        left = 65536 - sum(fx(w[k]) for k in used[1:])      # 重みの合計をちょうど 1 にする
        m0 = rows(inverse[order[b[0]]])
        nn = [sum(m0[r][c] * n[c] for c in range(3)) for r in range(3)]
        vout.append("{{%d,%d,%d},%d,{%s}}" % (*map(fx, nn), len(used), ",".join(str(b[k]) if k in used else "0" for k in range(3))))
        for k in used:
            m = rows(inverse[order[b[k]]])
            weight = left if k == used[0] else fx(w[k])
            q = [(sum(m[r][c] * p[c] for c in range(3)) + m[r][3]) * UNIT * weight / 65536 for r in range(3)]
            inf.append("{%d,%d,%d,%d}" % (*map(fx, q), weight))

    def is_lining(q):
        """マントの裏地。勇者の側 (前 = +Z) を向いている面"""
        p = [verts[v][:3] for v in q[:4]]
        a, b = ([p[k + 2][i] - p[k][i] for i in range(3)] for k in (0, 1))
        n = [a[(i + 1) % 3] * b[(i + 2) % 3] - a[(i + 2) % 3] * b[(i + 1) % 3] for i in range(3)]
        return all(kind(names[verts[v][10]]) == 1 for v in q[:4]) and n[2] > .25 * sum(c * c for c in n) ** .5

    lining = sum(map(is_lining, quads))
    quads = sorted(quads, key=lambda q: not is_lining(q))       # 裏地を先頭に集める
    qout = ["{{%d,%d,%d,%d},0x%04x,%d}" % (*q[:4], (q[4] // 8) << 8 | q[5], q[6] // 4) for q in quads]
    return (f"static const mesh_influence {name}_inf[] = {{\n{lines(inf, 4)}\n}};\n"
            f"static const mesh_vertex {name}_vert[] = {{\n{lines(vout, 4)}\n}};\n"
            f"static const mesh_quad {name}_quad[] = {{\n{lines(qout, 6)}\n}};\n"
            f"const mesh {name} = {{{len(verts)}, {len(quads)}, {ntri}, {lining}, {name}_vert, {name}_inf, {name}_quad}};\n\n")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("glb", nargs="?", default="C:/apps/DX12_Hero/assets/hero.glb")
    ap.add_argument("--tris", type=int, default=1100, help="勇者の目標ポリゴン数 (三角形)")
    ap.add_argument("--shadow-tris", type=int, default=260, help="影用モデルの目標ポリゴン数 (三角形)")
    ap.add_argument("--density", type=float, default=120, help="テクスチャの細かさ (テクセル/m)")
    ap.add_argument("--cape-weight", type=float, default=6e-5, help="マントの分割の残しやすさ")
    ap.add_argument("--shadow-cape-weight", type=float, default=0.1, help="同、影用モデル")
    ap.add_argument("--gcc", default="C:/DreamSDK/mingw64/bin/gcc.exe")
    args = ap.parse_args()

    BUILD.mkdir(exist_ok=True)
    env = dict(os.environ, PATH=f"{Path(args.gcc).parent}{os.pathsep}{os.environ['PATH']}")
    tool = BUILD / "reduce.exe"
    subprocess.run([args.gcc, "-O2", "-Wall", "-Wextra", "-o", str(tool), str(ROOT / "tools/reduce.c"), "-lm"], check=True, env=env)

    glb = Glb(args.glb)
    j = glb.json
    nodes = j["nodes"]
    joints = j["skins"][0]["joints"]
    parent = {c: i for i, n in enumerate(nodes) for c in n.get("children", ())}

    def depth(n):
        return 0 if n not in parent else 1 + depth(parent[n])

    order = sorted(range(len(joints)), key=lambda b: depth(joints[b]))   # 親が先に来る順
    where = {joints[b]: k for k, b in enumerate(order)}                  # ノード → 新しいボーン番号
    remap = bytes(where[joints[b]] if b < len(joints) else 0 for b in range(256))
    names = [nodes[joints[b]]["name"] for b in order]

    # ---- 形とテクスチャ ----
    prim = j["meshes"][0]["primitives"][0]
    at = prim["attributes"]
    mat = j["materials"][prim["material"]]
    base = glb.image(mat["pbrMetallicRoughness"]["baseColorTexture"]).resize((2048, 2048), Image.BOX)
    orm = glb.image(mat["pbrMetallicRoughness"]["metallicRoughnessTexture"]).resize((2048, 2048), Image.BOX)
    nv = j["accessors"][at["POSITION"]]["count"]
    nf = j["accessors"][prim["indices"]]["count"] // 3
    with open(BUILD / "source.bin", "wb") as f:
        f.write(struct.pack("<8i", nv, nf, 2048, 2048, len(joints), 0, 0, 0))
        f.write(struct.pack(f"<{len(names)}i", *map(kind, names)))
        for key in ("POSITION", "NORMAL", "TEXCOORD_0"):
            f.write(glb.raw(at[key]))
        f.write(glb.raw(at["JOINTS_0"]).translate(remap))
        f.write(glb.raw(at["WEIGHTS_0"]))
        f.write(glb.raw(prim["indices"]))
        f.write(base.tobytes())
        f.write(orm.tobytes())

    def reduce(name, tris, density, cape_weight):
        out = BUILD / f"{name}.bin"
        subprocess.run([str(tool), str(BUILD / "source.bin"), str(out), str(tris), str(density), str(cape_weight)], check=True)
        return read_mesh(out)

    hero = reduce("hero", args.tris, args.density, args.cape_weight)
    shadow = reduce("shadow", args.shadow_tris, 0, args.shadow_cape_weight)      # 影は形だけ

    inverse = glb.values(j["skins"][0]["inverseBindMatrices"])
    out = ["/* tools/convert.py が作ったファイル。直接書き換えないこと */\n#include \"hero_data.h\"\n\n"]
    out.append(emit_mesh("hero_mesh", hero, inverse, order, names))
    out.append(emit_mesh("shadow_mesh", shadow, inverse, order, names))
    out.append(f"const unsigned int hero_texel_count = {len(hero[2])};\n"
               f"const unsigned short hero_texels[] = {{\n{lines([hex(t) for t in hero[2]], 24)}\n}};\n\n")

    # ---- ボーン ----
    bones = []
    for b in order:
        n = nodes[joints[b]]
        if any(abs(s - 1) > 1e-3 for s in n.get("scale", (1, 1, 1))):
            raise SystemExit("拡大縮小のあるボーンには対応していません")
        t = [fx(x * UNIT) for x in n.get("translation", (0, 0, 0))]
        m = ",".join("{%d,%d,%d,%d}" % (fx(r[0]), fx(r[1]), fx(r[2]), fx(r[3] * UNIT)) for r in rows(inverse[b]))
        bones.append('{"%s",%d,{%d,%d,%d},{{%s}}}' % (n["name"], where.get(parent.get(joints[b]), -1), *t, m))
    out.append(f"const model_bone hero_bones[HERO_BONES] = {{\n{lines(bones, 1)}\n}};\n\n")

    # ---- 動き: 24fps のコマにそろえる。回転は 16bit、移動は腰だけ ----
    table = []
    for name in CLIPS:
        a = next(x for x in j["animations"] if x["name"] == name)
        tracks = {}
        for ch in a["channels"]:
            s = a["samplers"][ch["sampler"]]
            tracks[ch["target"]["node"], ch["target"]["path"]] = (
                glb.values(s["input"]), glb.values(s["output"]), s.get("interpolation") == "STEP")
        start = min(t[0][0][0] for t in tracks.values())
        end = max(t[0][-1][0] for t in tracks.values())
        frames = round((end - start) * FPS) + 1
        body = []
        for k in range(frames):
            t = start + k / FPS
            hip = tracks[joints[order[0]], "translation"]
            p = [fx(x * UNIT) for x in sample(hip[0], hip[1], t, hip[2])]
            q = []
            for b in order:
                r = tracks.get((joints[b], "rotation"))
                x = sample(r[0], r[1], t, r[2]) if r else nodes[joints[b]].get("rotation", (0, 0, 0, 1))
                q.append("{%d,%d,%d,%d}" % tuple(round(c * 32767) for c in x))
            body.append("{{%d,%d,%d},{%s}}" % (*p, ",".join(q)))
        out.append(f"static const model_frame clip_{name}[] = {{\n{lines(body, 1)}\n}};\n")
        table.append(f"{{{frames}, clip_{name}}}")
    out.append(f"const model_clip hero_clips[] = {{{', '.join(table)}}};\n\n")

    sines = [str(fx(math.sin(i * math.pi / 512))) for i in range(1024 + 256)]
    out.append(f"const int sine_table[1024 + 256] = {{\n{lines(sines, 16)}\n}};\n")
    text = "".join(out)
    (ROOT / "src/hero_data.c").write_text(text, encoding="utf-8", newline="\n")
    print(f"hero_data.c {len(text):,} bytes / bones {len(order)} / original {nf:,} tris")


if __name__ == "__main__":
    main()
