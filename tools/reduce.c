/*
 * reduce.c - 高ポリゴンモデルをセガサターン向けに減らす PC 用ツール (convert.py から呼ばれる)
 *
 *   1. 同じ位置の頂点をまとめる
 *   2. QEM (二次誤差) で辺を縮約し、目標のポリゴン数まで減らす (ここまで DC_Hero の tools/reduce.c と同じ)
 *   3. となり合う三角形を組にして四角形にする (VDP1 は四角形しか描けない)
 *   4. 四角形ごとに、元モデルの色を専用の小さなテクスチャへ焼き付ける
 *      (VDP1 には UV がなく、テクスチャ 1 枚が四角形 1 つにそのまま貼られるため)
 */
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct { double x, y, z; } V;
static V vec(double x, double y, double z) { V v = { x, y, z }; return v; }
static V add(V a, V b) { return vec(a.x + b.x, a.y + b.y, a.z + b.z); }
static V sub(V a, V b) { return vec(a.x - b.x, a.y - b.y, a.z - b.z); }
static V mul(V a, double s) { return vec(a.x * s, a.y * s, a.z * s); }
static double dot(V a, V b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static V cross(V a, V b) { return vec(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static double len(V a) { return sqrt(dot(a, a)); }
static V norm(V a) { double l = len(a); return l > 1e-20 ? mul(a, 1 / l) : vec(0, 1, 0); }
static void *xalloc(size_t n) { void *p = calloc(1, n ? n : 1); if(!p) { fprintf(stderr, "out of memory\n"); exit(1); } return p; }
static void need(int ok, const char *msg) { if(!ok) { fprintf(stderr, "reduce: %s\n", msg); exit(1); } }

enum { KIND_BODY, KIND_CAPE, KIND_HEAD, KIND_HAND };
#define MAXB 64

/* ---- 入力 ---- */
static int hv, hf, tw, th, nbone, target;
static double density, capew;     /* 1m あたりのテクセル数、マントの分割の残しやすさ */
static float *hp, *hn, *huv, *hw;
static uint8_t *hj, *base, *orm;
static uint32_t *hi;
static int32_t kind[MAXB];
static V hpos(int v) { return vec(hp[v * 3], hp[v * 3 + 1], hp[v * 3 + 2]); }
static V hnrm(int v) { return vec(hn[v * 3], hn[v * 3 + 1], hn[v * 3 + 2]); }

/* ---- 縮約中のメッシュ ---- */
typedef struct { double q[10]; } Q;
typedef struct { int *d, n, cap; } List;
static int mv, mf, alive;
static V *mp;
static Q *mq;
static float (*mw)[MAXB];     /* ボーンの重み */
static int (*mt)[3];
static List *vf;              /* 頂点につながる面 */
static int *ver;
static uint8_t *dead;

static void push(List *l, int v) {
    if(l->n == l->cap) { l->cap = l->cap ? l->cap * 2 : 8; l->d = realloc(l->d, l->cap * sizeof(int)); need(l->d != NULL, "out of memory"); }
    l->d[l->n++] = v;
}
static void addplane(Q *q, V n, double d, double w) {
    double p[4] = { n.x, n.y, n.z, d };
    int i, j, k = 0;
    for(i = 0; i < 4; i++) for(j = i; j < 4; j++) q->q[k++] += p[i] * p[j] * w;
}
static double evalq(const Q *q, V p) {
    const double *a = q->q;
    double e = a[0]*p.x*p.x + 2*a[1]*p.x*p.y + 2*a[2]*p.x*p.z + 2*a[3]*p.x + a[4]*p.y*p.y + 2*a[5]*p.y*p.z + 2*a[6]*p.y + a[7]*p.z*p.z + 2*a[8]*p.z + a[9];
    return e > 0 ? e : 0;
}
static double kindweight(int v, int k) { double s = 0; int b; for(b = 0; b < nbone; b++) if(kind[b] == k) s += mw[v][b]; return s; }

/* 辺 a-b を縮約するときの費用と、残す点の位置 (a から b への割合) */
static double cost(int a, int b, V *out) {
    Q q; int i; double best = 1e30, l = len(sub(mp[a], mp[b])), dw = 0, cape, wsum;
    for(i = 0; i < 10; i++) q.q[i] = mq[a].q[i] + mq[b].q[i];
    { /* 最適な位置を解く */
        const double *m = q.q;
        double c0 = m[4]*m[7]-m[5]*m[5], c1 = m[2]*m[5]-m[1]*m[7], c2 = m[1]*m[5]-m[2]*m[4], det = m[0]*c0 + m[1]*c1 + m[2]*c2;
        double tr = m[0] + m[4] + m[7];
        if(fabs(det) > 1e-4 * tr * tr * tr) {
            V p = vec(-(c0*m[3] + c1*m[6] + c2*m[8]) / det,
                      -(c1*m[3] + (m[0]*m[7]-m[2]*m[2])*m[6] + (m[1]*m[2]-m[0]*m[5])*m[8]) / det,
                      -(c2*m[3] + (m[1]*m[2]-m[0]*m[5])*m[6] + (m[0]*m[4]-m[1]*m[1])*m[8]) / det);
            if(len(sub(p, mul(add(mp[a], mp[b]), .5))) < l) { best = evalq(&q, p); *out = p; }
        }
    }
    if(best > 1e29) for(i = 0; i <= 4; i++) {
        V p = add(mp[a], mul(sub(mp[b], mp[a]), i / 4.0)); double e = evalq(&q, p);
        if(e < best) { best = e; *out = p; }
    }
    for(i = 0; i < nbone; i++) dw += fabs(mw[a][i] - mw[b][i]);
    cape = (kindweight(a, KIND_CAPE) + kindweight(b, KIND_CAPE)) / 2;
    wsum = 1 + 9 * (kindweight(a, KIND_HEAD) + kindweight(b, KIND_HEAD)) / 2 + 2 * (kindweight(a, KIND_HAND) + kindweight(b, KIND_HAND)) / 2;
    /* 平らなマントも、なめらかに曲がるだけの分割を残す。関節をまたぐ縮約も避ける */
    return best * wsum + l * l * l * l * (1e-6 + capew * cape) + l * l * dw * dw * 2e-7;
}

typedef struct { double c; int a, b, va, vb; } Item;
static Item *heap; static int hn_, hcap;
static void hpush(Item x) {
    int i = hn_++;
    if(hn_ > hcap) { hcap = hcap ? hcap * 2 : 1 << 20; heap = realloc(heap, hcap * sizeof(Item)); need(heap != NULL, "out of memory"); }
    while(i && heap[(i - 1) / 2].c > x.c) { heap[i] = heap[(i - 1) / 2]; i = (i - 1) / 2; }
    heap[i] = x;
}
static Item hpop(void) {
    Item r = heap[0], x = heap[--hn_]; int i = 0;
    for(;;) { int c = i * 2 + 1; if(c >= hn_) break; if(c + 1 < hn_ && heap[c + 1].c < heap[c].c) c++; if(heap[c].c >= x.c) break; heap[i] = heap[c]; i = c; }
    if(hn_) heap[i] = x;
    return r;
}
static void pushedge(int a, int b) { V p; Item x; x.a = a; x.b = b; x.va = ver[a]; x.vb = ver[b]; x.c = cost(a, b, &p); hpush(x); }

static int *mark, stamp;
static int neighbours(int v, int *out) {
    int i, k, n = 0; stamp++; mark[v] = stamp;
    for(i = 0; i < vf[v].n; i++) for(k = 0; k < 3; k++) { int u = mt[vf[v].d[i]][k]; if(mark[u] != stamp) { mark[u] = stamp; out[n++] = u; } }
    return n;
}
static int flips(int v, int other, V p) {
    int i, k;
    for(i = 0; i < vf[v].n; i++) {
        int *t = mt[vf[v].d[i]]; V o[3], q[3], a, b;
        if(t[0] == other || t[1] == other || t[2] == other) continue;
        for(k = 0; k < 3; k++) { o[k] = mp[t[k]]; q[k] = t[k] == v ? p : o[k]; }
        a = cross(sub(o[1], o[0]), sub(o[2], o[0])); b = cross(sub(q[1], q[0]), sub(q[2], q[0]));
        if(dot(norm(a), norm(b)) < .25) return 1;
        { double e = len(sub(q[1], q[0])), f = len(sub(q[2], q[1])), g = len(sub(q[0], q[2])), m = fmax(e, fmax(f, g)); if(len(b) < .04 * m * m) return 1; } /* 細長すぎる三角形 */
    }
    return 0;
}
static int cmpv(const void *a, const void *b) { return memcmp(hp + 3 * *(const int *)a, hp + 3 * *(const int *)b, 12); }

/* つながっていない小さなかけらを捨てる */
static int uf(int *p, int x) { while(p[x] != x) x = p[x] = p[p[x]]; return x; }
static void dropbits(void) {
    int *p = xalloc(mv * sizeof(int)), *n = xalloc(mv * sizeof(int)), i, parts = 0, drop = 0;
    for(i = 0; i < mv; i++) p[i] = i;
    for(i = 0; i < mf; i++) { p[uf(p, mt[i][0])] = uf(p, mt[i][1]); p[uf(p, mt[i][1])] = uf(p, mt[i][2]); }
    for(i = 0; i < mf; i++) n[uf(p, mt[i][0])]++;
    for(i = 0; i < mv; i++) if(n[i]) { parts++; if(n[i] > 300) printf("  part: %d tris\n", n[i]); }
    for(i = 0; i < mf; i++) if(n[uf(p, mt[i][0])] < 60) { dead[i] = 1; alive--; drop++; }
    printf("  %d parts, dropped %d tris in tiny parts\n", parts, drop);
    free(p); free(n);
}

static void simplify(void) {
    int i, k, *ord = xalloc(hv * sizeof(int)), *map = xalloc(hv * sizeof(int)), na[4096], nb[4096];
    for(i = 0; i < hv; i++) ord[i] = i;
    qsort(ord, hv, sizeof(int), cmpv);
    mp = xalloc(hv * sizeof(V)); mw = xalloc(hv * sizeof(*mw));
    for(i = 0; i < hv; i++) {
        int v = ord[i];
        if(!i || memcmp(hp + 3 * v, hp + 3 * ord[i - 1], 12)) { mp[mv] = hpos(v); for(k = 0; k < 4; k++) mw[mv][hj[v * 4 + k]] += hw[v * 4 + k]; mv++; }
        map[v] = mv - 1;
    }
    mq = xalloc(mv * sizeof(Q)); vf = xalloc(mv * sizeof(List)); ver = xalloc(mv * sizeof(int)); mark = xalloc(mv * sizeof(int));
    mt = xalloc(hf * sizeof(*mt)); dead = xalloc(hf);
    for(i = 0; i < hf; i++) { int a = map[hi[i*3]], b = map[hi[i*3+1]], c = map[hi[i*3+2]]; if(a == b || b == c || a == c) continue; mt[mf][0] = a; mt[mf][1] = b; mt[mf][2] = c; mf++; }
    alive = mf;
    dropbits();
    for(i = 0; i < mf; i++) if(!dead[i]) {
        V a = mp[mt[i][0]], n = cross(sub(mp[mt[i][1]], a), sub(mp[mt[i][2]], a)); double ar = len(n) / 2; n = norm(n);
        for(k = 0; k < 3; k++) { push(&vf[mt[i][k]], i); addplane(&mq[mt[i][k]], n, -dot(n, a), ar); }
    }
    for(i = 0; i < mf; i++) if(!dead[i]) for(k = 0; k < 3; k++) { int a = mt[i][k], b = mt[i][(k + 1) % 3]; if(a < b) pushedge(a, b); }
    while(alive > target && hn_) {
        Item x = hpop(); int a = x.a, b = x.b, n1, n2, common = 0, shared = 0; V p; double c;
        if(x.va != ver[a] || x.vb != ver[b]) continue;
        if(vf[a].n > 1000 || vf[b].n > 1000) continue;
        n1 = neighbours(a, na); n2 = neighbours(b, nb); (void)n1; /* mark は b のもの */
        for(i = 0; i < n1; i++) if(mark[na[i]] == stamp && na[i] != b) common++;
        for(i = 0; i < vf[a].n; i++) { int *t = mt[vf[a].d[i]]; if(t[0] == b || t[1] == b || t[2] == b) shared++; }
        if(!shared || common > shared) continue;            /* 形のつながりが壊れる */
        c = cost(a, b, &p); (void)c;
        if(flips(a, b, p) || flips(b, a, p)) continue;
        { V e = sub(mp[b], mp[a]); double t = dot(sub(p, mp[a]), e) / fmax(dot(e, e), 1e-20); t = t < 0 ? 0 : t > 1 ? 1 : t; for(k = 0; k < nbone; k++) mw[a][k] = (float)(mw[a][k] * (1 - t) + mw[b][k] * t); }
        mp[a] = p; for(k = 0; k < 10; k++) mq[a].q[k] += mq[b].q[k];
        for(i = 0; i < vf[b].n; i++) {
            int f = vf[b].d[i], *t = mt[f];
            if(t[0] == a || t[1] == a || t[2] == a) { dead[f] = 1; alive--; continue; }
            for(k = 0; k < 3; k++) if(t[k] == b) t[k] = a;
            push(&vf[a], f);
        }
        vf[b].n = 0; ver[a]++; ver[b]++;
        for(i = k = 0; i < vf[a].n; i++) if(!dead[vf[a].d[i]]) vf[a].d[k++] = vf[a].d[i];
        vf[a].n = k;
        for(i = 0; i < n2; i++) { /* 面の減った隣の頂点も掃除 */
            List *l = &vf[nb[i]]; int m = 0, j; if(nb[i] == a) continue;
            for(j = 0; j < l->n; j++) if(!dead[l->d[j]]) l->d[m++] = l->d[j];
            l->n = m;
        }
        n1 = neighbours(a, na); for(i = 0; i < n1; i++) pushedge(a, na[i]);
    }
    { /* 詰める */
        int *m = xalloc(mv * sizeof(int)), nv = 0, nf = 0;
        for(i = 0; i < mv; i++) m[i] = -1;
        for(i = 0; i < mf; i++) if(!dead[i]) { for(k = 0; k < 3; k++) { int v = mt[i][k]; if(m[v] < 0) m[v] = 0; mt[nf][k] = v; } nf++; }
        for(i = 0; i < mv; i++) if(!m[i]) { mp[nv] = mp[i]; memmove(mw[nv], mw[i], sizeof(mw[0])); m[i] = nv++; }
        for(i = 0; i < nf; i++) for(k = 0; k < 3; k++) mt[i][k] = m[mt[i][k]];
        mv = nv; mf = nf; free(m);
    }
    free(ord); free(map);
}

/* ---- 元モデルの最も近い点を探す ---- */
#define CELL 0.012
static int gx, gy, gz, *ghead, *gnext, *gtri, gn;
static V gmin;
static void buildgrid(void) {
    V mx; int i, k, cap; gmin = mx = hpos(0);
    for(i = 0; i < hv; i++) { V p = hpos(i); gmin.x = fmin(gmin.x, p.x); gmin.y = fmin(gmin.y, p.y); gmin.z = fmin(gmin.z, p.z); mx.x = fmax(mx.x, p.x); mx.y = fmax(mx.y, p.y); mx.z = fmax(mx.z, p.z); }
    gx = (int)((mx.x - gmin.x) / CELL) + 1; gy = (int)((mx.y - gmin.y) / CELL) + 1; gz = (int)((mx.z - gmin.z) / CELL) + 1;
    ghead = xalloc((size_t)gx * gy * gz * sizeof(int)); for(i = 0; i < gx * gy * gz; i++) ghead[i] = -1;
    cap = hf * 12; gnext = xalloc(cap * sizeof(int)); gtri = xalloc(cap * sizeof(int));
    for(i = 0; i < hf; i++) {
        V a = hpos(hi[i*3]), lo = a, up = a; int x, y, z;
        for(k = 1; k < 3; k++) { V p = hpos(hi[i*3+k]); lo.x = fmin(lo.x, p.x); lo.y = fmin(lo.y, p.y); lo.z = fmin(lo.z, p.z); up.x = fmax(up.x, p.x); up.y = fmax(up.y, p.y); up.z = fmax(up.z, p.z); }
        for(z = (int)((lo.z - gmin.z) / CELL); z <= (int)((up.z - gmin.z) / CELL); z++)
        for(y = (int)((lo.y - gmin.y) / CELL); y <= (int)((up.y - gmin.y) / CELL); y++)
        for(x = (int)((lo.x - gmin.x) / CELL); x <= (int)((up.x - gmin.x) / CELL); x++) {
            int c = (z * gy + y) * gx + x; need(gn < cap, "grid overflow");
            gtri[gn] = i; gnext[gn] = ghead[c]; ghead[c] = gn++;
        }
    }
}
static double closest(V p, int f, double bc[3]) {
    V a = hpos(hi[f*3]), b = hpos(hi[f*3+1]), c = hpos(hi[f*3+2]), ab = sub(b, a), ac = sub(c, a), ap = sub(p, a), q;
    double d1 = dot(ab, ap), d2 = dot(ac, ap), d3, d4, d5, d6, va, vb, vc, u = 0, v = 0; V bp, cp;
    if(d1 <= 0 && d2 <= 0) goto done;
    bp = sub(p, b); d3 = dot(ab, bp); d4 = dot(ac, bp);
    if(d3 >= 0 && d4 <= d3) { u = 1; goto done; }
    vc = d1 * d4 - d3 * d2; if(vc <= 0 && d1 >= 0 && d3 <= 0) { u = d1 / (d1 - d3); goto done; }
    cp = sub(p, c); d5 = dot(ab, cp); d6 = dot(ac, cp);
    if(d6 >= 0 && d5 <= d6) { v = 1; goto done; }
    vb = d5 * d2 - d1 * d6; if(vb <= 0 && d2 >= 0 && d6 <= 0) { v = d2 / (d2 - d6); goto done; }
    va = d3 * d6 - d5 * d4; if(va <= 0 && d4 - d3 >= 0 && d5 - d6 >= 0) { v = (d4 - d3) / ((d4 - d3) + (d5 - d6)); u = 1 - v; goto done; }
    { double s = va + vb + vc; if(s > 0) { u = vb / s; v = vc / s; } }
done:
    bc[0] = 1 - u - v; bc[1] = u; bc[2] = v; q = add(a, add(mul(ab, u), mul(ac, v)));
    return dot(sub(p, q), sub(p, q));
}
/* 表裏を取り違えないよう、向きが n と合う面だけを探す */
static int nearest(V p, V n, double bc[3], double *dist) {
    int cx = (int)floor((p.x - gmin.x) / CELL), cy = (int)floor((p.y - gmin.y) / CELL), cz = (int)floor((p.z - gmin.z) / CELL), r, best = -1, pass;
    double bd = 1e30;
    for(pass = 0; pass < 2 && best < 0; pass++) for(r = 0; r < 8; r++) {
        int x, y, z, i, k;
        if(best >= 0 && bd < (r - 1) * CELL * (r - 1) * CELL && r > 0) break;
        for(z = cz - r; z <= cz + r; z++) for(y = cy - r; y <= cy + r; y++) for(x = cx - r; x <= cx + r; x++) {
            if(abs(z - cz) != r && abs(y - cy) != r && abs(x - cx) != r) continue;
            if(x < 0 || y < 0 || z < 0 || x >= gx || y >= gy || z >= gz) continue;
            for(i = ghead[(z * gy + y) * gx + x]; i >= 0; i = gnext[i]) {
                double b[3], d; int f = gtri[i]; V nn = vec(0, 0, 0);
                d = closest(p, f, b); if(d >= bd) continue;
                for(k = 0; k < 3; k++) nn = add(nn, mul(hnrm(hi[f*3+k]), b[k]));
                if(!pass && dot(nn, n) < .3) continue;
                bd = d; best = f; memcpy(bc, b, sizeof(b));
            }
        }
    }
    *dist = sqrt(bd);
    return best;
}

static void sampletex(const uint8_t *t, double u, double v, double out[3]) {
    double x = u * tw - .5, y = v * th - .5; int x0 = (int)floor(x), y0 = (int)floor(y), i, j, k; double fx = x - x0, fy = y - y0;
    out[0] = out[1] = out[2] = 0;
    for(j = 0; j < 2; j++) for(i = 0; i < 2; i++) { int xx = x0 + i, yy = y0 + j; double w = (i ? fx : 1-fx) * (j ? fy : 1-fy); xx = xx < 0 ? 0 : xx >= tw ? tw-1 : xx; yy = yy < 0 ? 0 : yy >= th ? th-1 : yy; for(k = 0; k < 3; k++) out[k] += t[((size_t)yy * tw + xx) * 3 + k] * w; }
}

/* ---- 三角形 2 つ → 四角形 ---- */
static int (*adj)[3], *mate, *mateedge;
static V *fnorm, *ln;

/* 面 f の辺 k をはさんだとなりの面と四角形を作ったときの、頂点の順 */
static void joinquad(int f, int k, int q[4]) {
    int g = adj[f][k], a = mt[f][k], b = mt[f][(k + 1) % 3], j;
    q[0] = a; q[1] = -1; q[2] = b; q[3] = mt[f][(k + 2) % 3];
    for(j = 0; j < 3; j++) if(mt[g][j] != a && mt[g][j] != b) q[1] = mt[g][j];
}
/* 四角形としての良さ (平らで、角がとがっていないほど大きい)。0 なら組にしない */
static double quality(int f, int k) {
    int g = adj[f][k], q[4], i;
    double flat, corner = 1;
    V n;
    if(g < 0) return 0;
    joinquad(f, k, q);
    if(q[1] < 0 || q[1] == q[3]) return 0;
    flat = dot(fnorm[f], fnorm[g]);
    n = norm(add(fnorm[f], fnorm[g]));
    if(flat < .55) return 0;
    for(i = 0; i < 4; i++) {
        V in = norm(sub(mp[q[i]], mp[q[(i + 3) % 4]])), out = norm(sub(mp[q[(i + 1) % 4]], mp[q[i]]));
        corner = fmin(corner, dot(cross(in, out), n));
    }
    return corner < .12 ? 0 : corner * flat * flat;
}
typedef struct { double s; int f, k; } Pair;
static int cmppair(const void *a, const void *b) { double x = ((const Pair *)a)->s, y = ((const Pair *)b)->s; return x < y ? 1 : x > y ? -1 : 0; }
static int edgeof(int f, int g) { int k; for(k = 0; k < 3; k++) if(adj[f][k] == g) return k; return -1; }
static void marry(int f, int k) { int g = adj[f][k]; mate[f] = g; mate[g] = f; mateedge[f] = k; mateedge[g] = edgeof(g, f); }

static void makepairs(void) {
    List *l = xalloc(mv * sizeof(List));
    Pair *p = xalloc(mf * 3 * sizeof(Pair));
    int i, j, k, m, n = 0, changed;

    adj = xalloc(mf * sizeof(*adj)); mate = xalloc(mf * sizeof(int)); mateedge = xalloc(mf * sizeof(int));
    for(i = 0; i < mf; i++) for(k = 0; k < 3; k++) push(&l[mt[i][k]], i);
    for(i = 0; i < mf; i++) {
        mate[i] = -1;
        for(k = 0; k < 3; k++) {
            int a = mt[i][k], b = mt[i][(k + 1) % 3];
            adj[i][k] = -1;
            for(j = 0; j < l[a].n; j++) for(m = 0; m < 3; m++) {
                int g = l[a].d[j];
                if(g != i && mt[g][m] == b && mt[g][(m + 1) % 3] == a) adj[i][k] = g;
            }
        }
    }
    for(i = 0; i < mf; i++) for(k = 0; k < 3; k++) if(adj[i][k] > i && edgeof(adj[i][k], i) >= 0) {
        double s = quality(i, k);
        if(s > 0) { p[n].s = s; p[n].f = i; p[n++].k = k; }
    }
    qsort(p, n, sizeof(Pair), cmppair);
    for(i = 0; i < n; i++) if(mate[p[i].f] < 0 && mate[adj[p[i].f][p[i].k]] < 0) marry(p[i].f, p[i].k);
    do {    /* 余り i - (g h) - 余り m と並んでいたら、(i g) (h m) に組み直す */
        changed = 0;
        for(i = 0; i < mf; i++) for(k = 0; k < 3 && mate[i] < 0; k++) {
            int g = adj[i][k], h = g < 0 ? -1 : mate[g];
            if(h < 0 || quality(i, k) <= 0 || edgeof(g, i) < 0) continue;
            for(j = 0; j < 3; j++) {
                m = adj[h][j];
                if(m >= 0 && m != i && m != g && mate[m] < 0 && quality(h, j) > 0 && edgeof(m, h) >= 0) { marry(i, k); marry(h, j); changed = 1; break; }
            }
        }
    } while(changed);
}

/* convert.py と同じ並び */
typedef struct { float p[3], n[3], w[4]; int32_t bone[4]; } OutVertex;
typedef struct { uint16_t v[4], w, h; uint32_t texel; } OutQuad;

/* 四角形 1 つ分のテクスチャ。左上 = q[0], 右上 = q[1], 右下 = q[2], 左下 = q[3]。1 テクセルを 3x3 点で調べて平均する */
static void bake(const int q[4], int w, int h, uint16_t *out, double *worst) {
    int x, y, s, k;
    for(y = 0; y < h; y++) for(x = 0; x < w; x++) {
        double acc[3] = { 0 }, cnt = 0;
        int c5[3];
        for(s = 0; s < 9; s++) {
            double u = (x + (s % 3 + .5) / 3) / w, v = (y + (s / 3 + .5) / 3) / h, b[4], bc[3], d, us = 0, vs = 0, c[3], o[3], shade;
            V p = vec(0, 0, 0), n = p, hh = p;
            int fc;
            b[0] = (1 - u) * (1 - v); b[1] = u * (1 - v); b[2] = u * v; b[3] = (1 - u) * v;
            for(k = 0; k < 4; k++) { p = add(p, mul(mp[q[k]], b[k])); n = add(n, mul(ln[q[k]], b[k])); }
            n = norm(n);
            fc = nearest(p, n, bc, &d);
            if(fc < 0) continue;
            *worst = fmax(*worst, d);
            for(k = 0; k < 3; k++) { int i = hi[fc * 3 + k]; us += huv[i * 2] * bc[k]; vs += huv[i * 2 + 1] * bc[k]; hh = add(hh, mul(hnrm(i), bc[k])); }
            hh = norm(hh);
            sampletex(base, us, vs, c);
            sampletex(orm, us, vs, o);
            /* 減らして消えた細かい凹凸を、陰影として色に残す */
            shade = (1.0 + .55 * (hh.y - n.y) + .25 * (dot(hh, n) - 1)) * (.55 + .45 * o[0] / 255);
            shade = shade < .4 ? .4 : shade > 1.35 ? 1.35 : shade;
            /* 金属は、空の映り込みの代わりに上向きの面を明るくする */
            shade *= 1 + o[2] / 255 * (.10 + .45 * hh.y);
            for(k = 0; k < 3; k++) acc[k] += fmin(255, c[k] * shade);
            cnt++;
        }
        for(k = 0; k < 3; k++) { c5[k] = cnt > 0 ? (int)(acc[k] / cnt * 31 / 255 + .5) : 0; if(c5[k] > 31) c5[k] = 31; }
        out[y * w + x] = (uint16_t)(0x8000 | c5[2] << 10 | c5[1] << 5 | c5[0]);
    }
}

static int is_head(const OutVertex *v) { return kind[v->bone[0]] == KIND_HEAD; }

/* テクスチャの大きさと、頂点の始まりを決める。幅は 8 の倍数なので、むだの少ない向きを選ぶ */
static void fit(int q[4], int turns, double s, int *w, int *h) {
    int r, k, best = 0, o[4];
    double bestc = 1e30;
    for(r = 0; r < turns; r++) {
        V a = mp[q[r]], b = mp[q[(r + 1) % turns]], c = mp[q[(r + 2) % turns]], d = turns == 4 ? mp[q[(r + 3) % 4]] : c;
        double ww = fmax(len(sub(b, a)), len(sub(c, d))) * s, hh = fmax(len(sub(d, a)), len(sub(c, b))) * s, cst;
        int wi = (int)(ww + 4) / 8 * 8, he = (int)(hh + .5);
        wi = wi < 8 ? 8 : wi > 64 ? 64 : wi;
        he = he < 2 ? 2 : he > 64 ? 64 : he;
        cst = (double)wi * he + 40 * fabs(wi - ww);
        if(cst < bestc) { bestc = cst; best = r; *w = wi; *h = he; }
    }
    for(k = 0; k < 4; k++) o[k] = q[(best + (turns == 3 && k == 3 ? 2 : k)) % turns];
    memcpy(q, o, sizeof(o));
}

int main(int argc, char **argv) {
    FILE *f; int32_t h[8]; int i, k, nq = 0, tris = 0; uint32_t nt = 0; double worst = 0;
    OutVertex *ov; OutQuad *oq; uint16_t *tex;

    need(argc == 6, "usage: reduce in.bin out.bin tris texels_per_meter cape_weight");
    f = fopen(argv[1], "rb"); need(f != NULL, "cannot open input"); need(fread(h, 4, 8, f) == 8, "short input");
    hv = h[0]; hf = h[1]; tw = h[2]; th = h[3]; nbone = h[4];
    target = atoi(argv[3]); density = atof(argv[4]); capew = atof(argv[5]);
    need(nbone <= MAXB, "too many bones");
#define RD(p, n) do { p = xalloc(n); need(fread(p, 1, (n), f) == (size_t)(n), "short input"); } while(0)
    need(fread(kind, 4, nbone, f) == (size_t)nbone, "short input");
    RD(hp, hv * 12); RD(hn, hv * 12); RD(huv, hv * 8); RD(hj, hv * 4); RD(hw, hv * 16); RD(hi, hf * 12);
    RD(base, (size_t)tw * th * 3); RD(orm, (size_t)tw * th * 3); fclose(f);

    printf("input : %d tris, %d vertices\n", hf, hv);
    simplify();
    { int n[4] = { 0 }; for(i = 0; i < mf; i++) { int b = 0; double bw = -1; for(k = 0; k < 4; k++) { double w = kindweight(mt[i][0], k); if(w > bw) { bw = w; b = k; } } n[b]++; }
      printf("output: %d tris, %d vertices (body %d, cape %d, head %d, hand %d)\n", mf, mv, n[0], n[1], n[2], n[3]); }
    need(mv < 65536, "too many vertices");

    /* 法線は元モデルから、ボーンの重みは縮約で混ぜたものから。体は 2 本まで、マントは 3 本まで */
    buildgrid();
    ln = xalloc(mv * sizeof(V)); fnorm = xalloc(mf * sizeof(V)); ov = xalloc(mv * sizeof(OutVertex));
    for(i = 0; i < mf; i++) {
        V a = mp[mt[i][0]], n = cross(sub(mp[mt[i][1]], a), sub(mp[mt[i][2]], a));
        fnorm[i] = norm(n);
        for(k = 0; k < 3; k++) ln[mt[i][k]] = add(ln[mt[i][k]], n);
    }
    for(i = 0; i < mv; i++) {
        double bc[3], d, sum = 0; int fc, max = kindweight(i, KIND_CAPE) > .3 ? 3 : 2; V n = norm(ln[i]), hn2 = vec(0, 0, 0);
        fc = nearest(mp[i], n, bc, &d);
        if(fc >= 0) {
            for(k = 0; k < 3; k++) hn2 = add(hn2, mul(hnrm(hi[fc * 3 + k]), bc[k]));
            if(dot(hn2, n) > 0) n = norm(add(mul(norm(hn2), .5), mul(n, .5)));
        }
        ln[i] = n;
        ov[i].p[0] = (float)mp[i].x; ov[i].p[1] = (float)mp[i].y; ov[i].p[2] = (float)mp[i].z;
        ov[i].n[0] = (float)n.x; ov[i].n[1] = (float)n.y; ov[i].n[2] = (float)n.z;
        for(k = 0; k < max; k++) {
            int j, b = 0;
            for(j = 1; j < nbone; j++) if(mw[i][j] > mw[i][b]) b = j;
            if(k && mw[i][b] < .1) break;
            ov[i].bone[k] = b; ov[i].w[k] = mw[i][b]; sum += mw[i][b]; mw[i][b] = 0;
        }
        for(k = 0; k < 4; k++) ov[i].w[k] = (float)(ov[i].w[k] / sum);
    }

    makepairs();
    oq = xalloc(mf * sizeof(OutQuad)); tex = xalloc(16 << 20);
    for(i = 0; i < mf; i++) {
        int q[4], w = 8, hh = 1, quad = mate[i] >= 0;
        if(quad && mate[i] < i) continue;
        if(quad) joinquad(i, mateedge[i], q);
        else { q[0] = mt[i][0]; q[1] = mt[i][1]; q[2] = q[3] = mt[i][2]; tris++; }  /* 三角形は最後の頂点を重ねる */
        if(density > 0) {
            fit(q, quad ? 4 : 3, density * (is_head(&ov[q[0]]) && is_head(&ov[q[1]]) ? 1.7 : 1), &w, &hh);
            bake(q, w, hh, tex + nt, &worst);
        }
        for(k = 0; k < 4; k++) oq[nq].v[k] = (uint16_t)q[k];
        oq[nq].w = (uint16_t)w; oq[nq].h = (uint16_t)hh; oq[nq].texel = nt; nq++;
        if(density > 0) nt = (nt + w * hh + 3) & ~3u;       /* VDP1 のテクスチャは 8 バイト境界 */
    }
    printf("  %d quads (%d are triangles), textures %u KB, max distance to the original %.1f mm\n", nq, tris, nt * 2 / 1024, worst * 1000);
    f = fopen(argv[2], "wb"); need(f != NULL, "cannot write");
    h[0] = mv; h[1] = nq; h[2] = (int32_t)nt; h[3] = mf;
    fwrite(h, 4, 4, f); fwrite(ov, sizeof(OutVertex), mv, f); fwrite(oq, sizeof(OutQuad), nq, f); fwrite(tex, 2, nt, f); fclose(f);
    return 0;
}
