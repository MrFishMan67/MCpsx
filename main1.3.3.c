/* Gritstone: a small voxel dig-and-build game for PS1 (PSn00bSDK) */
#include <stdint.h>
#include <psxgpu.h>
#include <psxgte.h>
#include <psxpad.h>
#include <psxapi.h>
#include <inline_c.h>
#include <string.h>

#define WX 64
#define WY 10
#define WZ 64
#define BS 256          /* block size in world units */
#define EYE 384
#define OTLEN 4096
#define PRIMLEN 131072
#define NEARZ 16
#define FASTZ 256      /* closer than this, clip in software */

typedef struct {
    DISPENV disp;
    DRAWENV draw;
    uint32_t ot[OTLEN];
    uint8_t prims[PRIMLEN];
} Buffer;

static Buffer buf[2];
static int cur;
static uint8_t *next;
static uint8_t padbuf[2][34];
static uint8_t world[WX][WY][WZ];
static int px, py, pz, vy, yaw, pitch, held = 1;

/* moss, clay, slate, ember ore */
static const uint8_t colors[11][3] = {
    {0,0,0}, {72,140,96}, {168,104,72}, {92,96,120}, {224,160,40},
    {128,92,56}, {56,112,64}, {80,200,176}, {168,128,72}, {184,144,88}, {176,80,64}
};

static int get(int x, int y, int z) {
    if (x < 0 || y < 0 || z < 0 || x >= WX || y >= WY || z >= WZ) return 0;
    return world[x][y][z];
}

static int solid(int x, int y, int z) {   /* positions in world units */
    if (x < 0 || z < 0 || y < 0 || x >= WX*BS || z >= WZ*BS) return 1;
    return get(x / BS, y / BS, z / BS);
}

static int blocked(int x, int y, int z) {
    for (int i = 0; i < 4; i++) {
        int cx = x + ((i & 1) ? 90 : -90), cz = z + ((i & 2) ? 90 : -90);
        if (solid(cx, y, cz) || solid(cx, y + 210, cz) || solid(cx, y + 420, cz))
            return 1;
    }
    return 0;
}

static uint32_t seed = 1;
static int survival, hilly = 1, hp, food, armor, berries, peak, inv[11], pick, axe;

static int hashv(int x, int z) {
    uint32_t h = seed + x * 374761393u + z * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (h >> 16) & 255;
}

static int noise(int x, int z) {   /* smooth value noise, 0..255 */
    int gx = x >> 2, gz = z >> 2, fx = x & 3, fz = z & 3;
    int a = hashv(gx, gz) * (4 - fx) + hashv(gx + 1, gz) * fx;
    int b = hashv(gx, gz + 1) * (4 - fx) + hashv(gx + 1, gz + 1) * fx;
    return (a * (4 - fz) + b * fz) >> 4;
}

static void respawn(void) {
    int h = WY;
    while (h && !get(WX / 2, h - 1, WZ / 2)) h--;
    px = pz = WX / 2 * BS + BS / 2;
    py = peak = h * BS;
    vy = yaw = pitch = 0;
    hp = food = 10;
    armor = 0;
}

static void generate(void) {
    for (int x = 0; x < WX; x++)
        for (int z = 0; z < WZ; z++) {
            int h = hilly ? 2 + noise(x, z) * 5 / 256 : 3 + noise(x, z) * 3 / 256;
            for (int y = 0; y < WY; y++) {
                int b = 0;
                if (y < h) b = y == h - 1 ? 1 : (y == 0 || y < h - 2 ? 3 : 2);
                if (b > 1 && y) {
                    int r = hashv(x * 8 + y, z + 99);
                    if (r < 30) b = 7;                      /* copper */
                    else if (r < 48 && y < h - 2) b = 4;    /* deeper: ember */
                }
                world[x][y][z] = b;
            }
        }
    for (int x = 2; x < WX - 2; x++)          /* trees, away from spawn */
        for (int z = 2; z < WZ - 2; z++) {
            int dx = x - WX / 2, dz = z - WZ / 2, h = WY;
            if (hashv(x + 200, z + 300) >= 3 || dx * dx + dz * dz < 25) continue;
            while (h && !world[x][h - 1][z]) h--;
            if (h + 4 > WY || world[x][h - 1][z] != 1) continue;
            for (int i = -1; i <= 1; i++)
                for (int k = -1; k <= 1; k++) {
                    world[x + i][h + 2][z + k] = 6;
                    if (!i || !k) world[x + i][h + 3][z + k] = 6;
                }
            for (int y = h; y < h + 3; y++) world[x][y][z] = 5;
        }
    pick = axe = 0;
    memset(inv, 0, sizeof(inv));
    berries = 2;
    respawn();
}

static void init(void) {
    ResetGraph(0);
    for (int i = 0; i < 2; i++) {
        SetDefDispEnv(&buf[i].disp, 0, i * 240, 320, 240);
        SetDefDrawEnv(&buf[i].draw, 0, (1 - i) * 240, 320, 240);
        buf[i].draw.isbg = 1;
        setRGB0(&buf[i].draw, 96, 64, 112);   /* dusk sky */
        ClearOTagR(buf[i].ot, OTLEN);
    }
    InitGeom();
    gte_SetGeomOffset(160, 120);
    gte_SetGeomScreen(160);
    InitPAD(padbuf[0], 34, padbuf[1], 34);
    StartPAD();
    ChangeClearPAD(0);
    next = buf[0].prims;
    SetDispMask(1);
}

typedef struct { int x, y, z, u, v; } V3;
static MATRIX view;

/* distance inside the near plane and the four screen edges */
static int inside(const V3 *p, int k) {
    switch (k) {
    case 0:  return p->z - NEARZ;
    case 1:  return p->z - p->x;
    case 2:  return p->z + p->x;
    case 3:  return 3 * p->z - 4 * p->y;
    default: return 3 * p->z + 4 * p->y;
    }
}

static uint16_t tpage;

static void face_clipped(const SVECTOR *v, uint8_t t4[4][2], int c) {
    static const uint8_t ring[4] = {0, 1, 3, 2};
    V3 poly[2][10];
    int n = 4, a = 0, sum = 0;
    for (int i = 0; i < 4; i++) {
        const SVECTOR *s = &v[ring[i]];
        int *o = &poly[0][i].x;
        for (int j = 0; j < 3; j++)
            o[j] = (view.m[j][0]*s->vx + view.m[j][1]*s->vy + view.m[j][2]*s->vz) >> 12;
        sum += poly[0][i].z;
        poly[0][i].u = t4[ring[i]][0];
        poly[0][i].v = t4[ring[i]][1];
    }
    for (int k = 0; k < 5 && n; k++, a ^= 1) {
        int m = 0;
        for (int i = 0; i < n; i++) {
            const V3 *p = &poly[a][i], *q = &poly[a][(i + 1) % n];
            int dp = inside(p, k), dq = inside(q, k);
            if (dp >= 0) poly[a ^ 1][m++] = *p;
            if ((dp >= 0) != (dq >= 0)) {
                V3 *o = &poly[a ^ 1][m++];
                o->x = p->x + (q->x - p->x) * dp / (dp - dq);
                o->y = p->y + (q->y - p->y) * dp / (dp - dq);
                o->z = p->z + (q->z - p->z) * dp / (dp - dq);
                o->u = p->u + (q->u - p->u) * dp / (dp - dq);
                o->v = p->v + (q->v - p->v) * dp / (dp - dq);
            }
        }
        n = m;
    }
    if (n < 3) return;
    int otz = sum / 16;
    if (otz < 1) otz = 1;
    if (otz >= OTLEN) otz = OTLEN - 1;
    short sx[10], sy[10];
    for (int i = 0; i < n; i++) {
        int z = poly[a][i].z < NEARZ ? NEARZ : poly[a][i].z;
        sx[i] = 160 + poly[a][i].x * 160 / z;
        sy[i] = 120 + poly[a][i].y * 160 / z;
    }
    for (int i = 1; i < n - 1; i++) {
        POLY_FT3 *t = (POLY_FT3 *)next;
        if (next + sizeof(POLY_FT3) > buf[cur].prims + PRIMLEN) return;
        setPolyFT3(t);
        t->tpage = tpage;
        setUV3(t, poly[a][0].u, poly[a][0].v, poly[a][i].u, poly[a][i].v, poly[a][i+1].u, poly[a][i+1].v);
        setRGB0(t, c, c, c);
        setXY3(t, sx[0], sy[0], sx[i], sy[i], sx[i+1], sy[i+1]);
        addPrim(&buf[cur].ot[otz], t);
        next += sizeof(POLY_FT3);
    }
}

static void quad(SVECTOR *v, uint8_t t[4][2], int c, int depth) {
    long sz[4], otz;
    if (next + sizeof(POLY_FT4) > buf[cur].prims + PRIMLEN) return;
    POLY_FT4 *p = (POLY_FT4 *)next;
    gte_ldv3(&v[0], &v[1], &v[2]);
    gte_rtpt();
    gte_stsz3(&sz[0], &sz[1], &sz[2]);
    gte_stsxy3(&p->x0, &p->x1, &p->x2);
    gte_ldv0(&v[3]);
    gte_rtps();
    gte_stsz(&sz[3]);
    gte_stsxy(&p->x3);
    long near = sz[0];
    for (int i = 1; i < 4; i++) if (sz[i] < near) near = sz[i];

    if (depth && near < 768) {   /* split close faces to limit texture warping */
        for (int k = 0; k < 4; k++) {
            SVECTOR w[4];
            uint8_t u[4][2];
            for (int i = 0; i < 4; i++) {
                w[i].vx = (v[i].vx + v[k].vx) / 2;
                w[i].vy = (v[i].vy + v[k].vy) / 2;
                w[i].vz = (v[i].vz + v[k].vz) / 2;
                u[i][0] = (t[i][0] + t[k][0]) / 2;
                u[i][1] = (t[i][1] + t[k][1]) / 2;
            }
            quad(w, u, c, depth - 1);
        }
        return;
    }
    if (near < FASTZ) { face_clipped(v, t, c); return; }
    gte_avsz4();
    gte_stotz(&otz);
    if (otz < 1 || otz >= OTLEN) return;
    setPolyFT4(p);
    setRGB0(p, c, c, c);
    setUV4(p, t[0][0], t[0][1], t[1][0], t[1][1], t[2][0], t[2][1], t[3][0], t[3][1]);
    p->tpage = tpage;
    addPrim(&buf[cur].ot[otz], p);
    next += sizeof(POLY_FT4);
}

static void face(int x, int y, int z, int f, int block, int lit) {
    /* corner bits: 1 = +x, 2 = +y, 4 = +z; faces: -x +x -y +y -z +z */
    static const uint8_t c[6][4] = {
        {6,2,4,0}, {3,7,1,5}, {0,1,4,5}, {6,7,2,3}, {2,3,0,1}, {7,6,5,4}
    };
    static const uint8_t shade[6] = {10, 10, 7, 16, 13, 13};
    SVECTOR v[4];
    uint8_t t[4][2];
    /* tiles: moss top, clay, slate, ember, moss side, wood, leaves, copper, bench top/side */
    int tile_no = block - 1;
    if (block == 1 && f != 3) tile_no = f == 2 ? 1 : 4;
    if (block > 4) tile_no = block == 8 ? (f == 3 ? 8 : 9) : block > 8 ? block + 1 : block;
    for (int i = 0; i < 4; i++) {
        int k = c[f][i];
        v[i].vx = (x + (k & 1)) * BS - px;
        v[i].vy = (py + EYE) - (y + ((k >> 1) & 1)) * BS;
        v[i].vz = (z + (k >> 2)) * BS - pz;
        t[i][0] = tile_no * 8 + (i & 1) * 7;
        t[i][1] = (i >> 1) * 7;
    }
    quad(v, t, 128 * shade[f] / 13 + (lit ? 60 : 0), 1);
}

/* original 8x8 tiles, generated here and uploaded to VRAM */
static void make_textures(void) {
    static uint16_t tex[8][96];
    static const uint8_t from[12] = {1, 2, 3, 3, 1, 5, 6, 3, 8, 8, 9, 10};   /* base colour */
    for (int t = 0; t < 12; t++)
    for (int y = 0; y < 8; y++)
    for (int x = 0; x < 8; x++) {
        int n = ((x * 37 + y * 91 + x * y * 13 + t * 17) >> 2) & 7;
        int moss_edge = t == 4 && y < 2 + (x * 5 % 3 == 0);
        const uint8_t *base = colors[moss_edge ? 1 : t == 4 ? 2 : from[t]];
        int d = (n - 3) * (t == 0 || moss_edge || t == 6 ? 8 : 4);
        if ((t == 1 || (t == 4 && !moss_edge)) && y % 3 == 2) d = -28;   /* clay bands */
        if (t == 2 && (x == y * 3 / 4 + 1 || (y == 5 && x > 4))) d = -36;
        if (t == 5 && x % 3 == 0) d = -30;                              /* bark */
        if (t == 6 && n < 2) d = -32;
        if (t == 8 && (!x || !y || x == 7 || y == 7 || x == 4 || y == 4)) d = -44;
        if (t == 9 && y > 2 && x != 1 && x != 6) d = -60;               /* table legs */
        int r = base[0] + d, g = base[1] + d, b = base[2] + d;
        if (t == 3 && (n == 0 || (x - y == 2 && x > 2 && x < 6))) { r = 240; g = 152; b = 40; }
        if (t == 7 && (n == 1 || (x + y == 6 && x > 1 && x < 5))) { r = 80; g = 208; b = 176; }
        if (t == 10 && (y % 4 == 3 || x == (y < 4 ? 2 : 6))) { r -= 40; g -= 36; b -= 28; }
        if (t == 11 && (y % 4 == 3 || x == (y < 4 ? 1 : 5))) { r = 200; g = 188; b = 176; }
        r = r < 0 ? 0 : r; g = g < 0 ? 0 : g; b = b < 8 ? 8 : b;
        tex[y][t * 8 + x] = (r >> 3) | ((g >> 3) << 5) | ((b >> 3) << 10);
    }
    RECT area = {640, 0, 96, 8};
    LoadImage(&area, (uint32_t *)tex);
    DrawSync(0);
    tpage = getTPage(2, 0, 640, 0);
}

static int view_r = 9;   /* view distance in blocks */

/* is a block's bounding sphere inside the camera's field of view? */
static int in_view(int dx, int dy, int dz) {
    int z = (view.m[2][0]*dx + view.m[2][1]*dy + view.m[2][2]*dz) >> 12;
    if (z < -222) return 0;
    int x = (view.m[0][0]*dx + view.m[0][1]*dy + view.m[0][2]*dz) >> 12;
    if ((x < 0 ? -x : x) > z + 314) return 0;
    int y = (view.m[1][0]*dx + view.m[1][1]*dy + view.m[1][2]*dz) >> 12;
    return 4 * (y < 0 ? -y : y) <= 3 * z + 1110;
}

static void draw_world(const int *target) {
    SVECTOR ry = {0, -yaw, 0}, rx = {pitch, 0, 0};
    VECTOR zero = {0, 0, 0};
    MATRIX my, mx;
    RotMatrix(&ry, &my);
    RotMatrix(&rx, &mx);
    MulMatrix0(&mx, &my, &view);
    TransMatrix(&view, &zero);
    gte_SetRotMatrix(&view);
    gte_SetTransMatrix(&view);

    int eye = py + EYE, cx = px / BS, cz = pz / BS;
    for (int x = cx - view_r; x <= cx + view_r; x++)
    for (int z = cz - view_r; z <= cz + view_r; z++) {
        if (x < 0 || z < 0 || x >= WX || z >= WZ) continue;
        if ((x-cx)*(x-cx) + (z-cz)*(z-cz) > view_r * view_r) continue;
        for (int y = 0; y < WY; y++) {
            int b = world[x][y][z];
            if (!b) continue;
            /* faces that touch air and point toward the camera */
            int m = 0;
            if (px < x*BS     && !get(x-1,y,z)) m |= 1;
            if (px > (x+1)*BS && !get(x+1,y,z)) m |= 2;
            if (eye < y*BS     && !get(x,y-1,z)) m |= 4;
            if (eye > (y+1)*BS && !get(x,y+1,z)) m |= 8;
            if (pz < z*BS     && !get(x,y,z-1)) m |= 16;
            if (pz > (z+1)*BS && !get(x,y,z+1)) m |= 32;
            if (!m || !in_view(x*BS + BS/2 - px, eye - y*BS - BS/2, z*BS + BS/2 - pz))
                continue;
            int lit = x == target[0] && y == target[1] && z == target[2];
            for (int f = 0; f < 6; f++)
                if (m & (1 << f)) face(x, y, z, f, b, lit);
        }
    }
}

/* march along the view ray; hit = targeted block, prev = empty cell before it */
static void raycast(int *hit, int *prev) {
    int dx = (isin(yaw) * icos(pitch)) >> 12;
    int dz = (icos(yaw) * icos(pitch)) >> 12;
    int dy = -isin(pitch);
    int last[3] = {-1, -1, -1};
    hit[0] = prev[0] = -1;
    for (int t = 32; t < 4 * BS; t += 4) {
        int x = px + ((dx * t) >> 12);
        int y = py + EYE + ((dy * t) >> 12);
        int z = pz + ((dz * t) >> 12);
        if (x < 0 || y < 0 || z < 0) return;
        int c[3] = {x / BS, y / BS, z / BS};
        if (get(c[0], c[1], c[2])) {
            for (int i = 0; i < 3; i++) { hit[i] = c[i]; prev[i] = last[i]; }
            return;
        }
        for (int i = 0; i < 3; i++) last[i] = c[i];
    }
}

static void move(int dx, int dz) {
    if (!blocked(px + dx, py, pz)) px += dx;
    if (!blocked(px, py, pz + dz)) pz += dz;
}

static void tile(int x, int y, int w, int h, const uint8_t *rgb) {
    TILE *t = (TILE *)next;
    if (next + sizeof(TILE) > buf[cur].prims + PRIMLEN) return;
    setTile(t);
    setXY0(t, x, y);
    setWH(t, w, h);
    setRGB0(t, rgb[0], rgb[1], rgb[2]);
    addPrim(&buf[cur].ot[0], t);
    next += sizeof(TILE);
}

static void draw_title(void) {
    /* 5x5 letters: G R I T S T O N E */
    static const uint8_t word[9][5] = {
        {14,16,23,17,14}, {30,17,30,18,17}, {31,4,4,4,31}, {31,4,4,4,4}, {15,16,14,1,30},
        {31,4,4,4,4}, {14,17,17,17,14}, {17,25,21,19,17}, {31,16,30,16,31}
    };
    static const uint8_t light[3] = {240,216,168}, amber[3] = {224,150,56}, dark[3] = {36,20,32};
    for (int pass = 0; pass < 2; pass++)        /* face first: same OT slot draws in reverse */
        for (int l = 0; l < 9; l++)
            for (int y = 0; y < 5; y++)
                for (int x = 0; x < 5; x++)
                    if (word[l][y] & (16 >> x))
                        tile(27 + (l * 6 + x) * 5 + pass * 3, 48 + y * 7 + pass * 3, 5, 7,
                             pass ? dark : (y < 3 ? light : amber));
}

static void pips(int x, int y, int n, const uint8_t *shape, const uint8_t *rgb) {
    static const uint8_t empty[3] = {48, 32, 56};
    for (int i = 0; i < 10; i++)
        for (int r = 0; r < 6; r++)
            tile(x + i * 9 + 4 - shape[r] / 2, y + r, shape[r], 1, i < n ? rgb : empty);
}

static int bar(int *list) {   /* items shown: all in creative, collected in survival */
    int n = 0;
    for (int i = 1; i <= 10; i++)
        if (!survival || inv[i]) list[n++] = i;
    return n;
}

static int step(const int *list, int n, int held, int by) {
    for (int i = 0; i < n; i++)
        if (list[i] == held) return list[(i + by) % n];
    return n ? list[0] : 0;
}

static void slot(int x, int y, int item, int sel) {
    static const uint8_t icon[11] = {0,4,1,2,3,5,6,7,8,10,11};
    static const uint8_t edge[3] = {128,104,144}, amber[3] = {240,168,56}, back[3] = {40,28,52};
    POLY_FT4 *p = (POLY_FT4 *)next;
    if (next + sizeof(POLY_FT4) > buf[cur].prims + PRIMLEN) return;
    int u = icon[item] * 8;
    setPolyFT4(p);
    setRGB0(p, 128, 128, 128);
    setXY4(p, x+2, y+2, x+18, y+2, x+2, y+18, x+18, y+18);
    setUV4(p, u, 0, u+7, 0, u, 7, u+7, 7);
    p->tpage = tpage;
    addPrim(&buf[cur].ot[0], p);   /* added first, so drawn on top */
    next += sizeof(POLY_FT4);
    tile(x + 2, y + 2, 16, 16, back);
    tile(x, y, 20, 20, sel ? amber : edge);
}

static void counts(int font, const int *list, int n) {
    FntPrint(font, "     ");
    for (int i = 0; i < n; i++)
        FntPrint(font, inv[list[i]] < 10 ? " %d " : "%d ", inv[list[i]]);
}

int main(void) {
    static const uint8_t white[3] = {255,255,255}, amber[3] = {184,112,40}, dark[3] = {48,32,56};
    static const uint8_t crystal[6] = {2,4,6,6,4,2}, berry[6] = {2,4,8,8,6,4}, plate[6] = {8,8,8,6,4,2};
    static const uint8_t red[3] = {232,72,112}, gold[3] = {240,200,64}, steel[3] = {176,192,216};
    static const char *names[11] = {"", "MOSS", "CLAY", "SLATE", "EMBER", "WOOD", "LEAVES", "COPPER", "BENCH", "PLANKS", "BRICK"};
    static const char *picks[5] = {"NO PICK", "WOOD PICK", "STONE PICK", "COPPER PICK", "EMBER PICK"};
    static const uint8_t need[11] = {0,0,0,1,3,0,0,2,0,0,1}, hard[11] = {0,30,30,90,180,90,12,120,40,60,120};
    static const uint8_t green[3] = {56,96,64};
    static const struct { const char *name; uint8_t a, an, b, bn, out, n; } recipe[10] = {
        {"PLANKS X4: 1 WOOD", 5,1, 0,0, 9,4},      {"WORKBENCH: 4 PLANKS", 9,4, 0,0, 8,1},
        {"BRICK X4: 4 CLAY", 2,4, 0,0, 10,4},      /* first 3 work by hand */
        {"WOOD PICK: 3 PLANKS", 9,3, 0,0, 11,1},   {"STONE PICK: 2 PLANKS 3 SLATE", 9,2, 3,3, 11,2},
        {"COPPER PICK: 2 PLANKS 3 COPPER", 9,2, 7,3, 11,3}, {"EMBER PICK: 2 PLANKS 3 EMBER", 9,2, 4,3, 11,4},
        {"STONE AXE: 2 PLANKS 2 SLATE", 9,2, 3,2, 12,1},    {"COPPER ARMOR: 6 COPPER", 7,6, 0,0, 13,5},
        {"EMBER ARMOR: 6 EMBER", 4,6, 0,0, 13,10}};
    int craft = 0, row = 0, prog = 0, mining = -1, lastv = 0;
    static const char *turns[3] = {"TURN: SLOW", "TURN: NORMAL", "TURN: FAST"};
    uint16_t last = 0;
    int hit[3], prev[3];
    int menu = 1, sel = 0, started = 0, turn = 1, invert = 0, held = 1;
    int tick = 0, spin = 0, died = 0, fps = 0, frames = 0, mark = 0;

    init();
    make_textures();
    FntLoad(960, 0);
    int text = FntOpen(0, 112, 320, 120, 0, 300);
    int hud = FntOpen(0, 164, 320, 8, 0, 80);
    int meter = FntOpen(8, 8, 304, 16, 0, 60);
    int bench = FntOpen(0, 24, 320, 200, 0, 600);
    int slots = FntOpen(0, 218, 320, 8, 0, 80);
    generate();
    while (1) {
        PADTYPE *pad = (PADTYPE *)padbuf[0];
        uint16_t down = pad->stat == 0 && pad->btn ? (uint16_t)~pad->btn : 0;
        uint16_t tap = down & ~last;
        last = down;
        int dt = VSync(-1) - lastv;
        lastv += dt;
        dt = dt < 1 ? 1 : dt > 4 ? 4 : dt;

        if (menu) {   /* 1 = main, 2 = play, 3 = settings */
            const char *item[5] = {"PLAY", "SETTINGS", "", "", ""};
            int count = 2;
            if (menu == 2) {
                item[0] = "SURVIVAL"; item[1] = "CREATIVE"; item[2] = "BACK"; item[3] = "CONTINUE";
                count = started ? 4 : 3;
            } else if (menu == 3) {
                item[0] = hilly ? "TERRAIN: HILLY" : "TERRAIN: GENTLE";
                item[1] = turns[turn];
                item[2] = invert ? "TILT: INVERTED" : "TILT: NORMAL";
                item[3] = view_r == 6 ? "VIEW: SHORT" : view_r == 9 ? "VIEW: MEDIUM" : "VIEW: FAR";
                item[4] = "BACK";
                count = 5;
            }
            if (tap & PAD_UP) sel = (sel + count - 1) % count;
            if (tap & PAD_DOWN) sel = (sel + 1) % count;

            int oy = py, oyaw = yaw, op = pitch, none[3] = {-1, -1, -1};
            py = 9 * BS; yaw = spin += 6; pitch = 280;
            draw_title();
            draw_world(none);
            py = oy; yaw = oyaw; pitch = op;
            for (int i = 0; i < count; i++) {
                tile(90, 108 + i * 24, 140, 16, i == sel ? amber : dark);
                for (int c = (40 - strlen(item[i])) / 2; c > 0; c--) FntPrint(text, " ");
                FntPrint(text, "%s\n\n\n", item[i]);
            }

            int back = (tap & PAD_TRIANGLE) && menu > 1;
            if (tap & PAD_CROSS) {
                if (menu == 1) { menu = sel ? 3 : 2; sel = 0; }
                else if (menu == 2) {
                    if (sel < 2) {
                        survival = sel == 0;
                        seed = VSync(-1) * 2654435761u + 7;
                        generate();
                        menu = 0; started = 1; tick = died = 0;
                    } else if (sel == 3) menu = 0;
                    else back = 1;
                } else {
                    if (sel == 0) hilly ^= 1;
                    else if (sel == 1) turn = (turn + 1) % 3;
                    else if (sel == 2) invert ^= 1;
                    else if (sel == 3) view_r = view_r >= 12 ? 6 : view_r + 3;
                    else back = 1;
                }
            }
            if (back) { menu = 1; sel = 0; }
        } else if (craft) {   /* 1 = inventory, 2 = workbench */
            int list[10], n = bar(list);
            int made = survival ? (craft == 2 ? 10 : 3) : 0, rows = made + 1;
            if (row >= rows) row = 0;
            if (tap & PAD_UP) row = (row + rows - 1) % rows;
            if (tap & PAD_DOWN) row = (row + 1) % rows;
            if (tap & (PAD_LEFT | PAD_RIGHT)) held = step(list, n, held, tap & PAD_LEFT ? n - 1 : 1);
            FntPrint(bench, "%s\n BERRIES %d   %s%s\n\n\n\n",
                     craft == 2 ? "               WORKBENCH" : "               INVENTORY",
                     berries, picks[pick], axe ? " + AXE" : "");
            for (int i = 0; i < n; i++) slot(40 + i * 24, 40, list[i], list[i] == held);
            if (survival) counts(bench, list, n);
            FntPrint(bench, "\n %s\n", names[held]);
            int first = row > 6 ? row - 6 : 0;
            for (int i = first; i < rows && i < first + 7; i++) {
                const char *label = i < made ? recipe[i].name : "MAIN MENU";
                int ok = i < made && inv[recipe[i].a] >= recipe[i].an && inv[recipe[i].b] >= recipe[i].bn;
                tile(28, 77 + (i - first) * 16, 264, 14, i == row ? amber : ok ? green : dark);
                for (int c = (40 - strlen(label)) / 2; c > 0; c--) FntPrint(bench, " ");
                FntPrint(bench, "%s\n\n", label);
                if (i != row || !(tap & PAD_CROSS)) continue;
                if (i == made) { craft = 0; menu = 1; sel = 0; break; }
                int out = recipe[i].out, q = recipe[i].n;
                int owned = out == 11 ? pick >= q : out == 12 ? axe : out == 13 ? armor >= q : inv[out] + q > 99;
                if (!ok || owned) continue;
                inv[recipe[i].a] -= recipe[i].an;
                inv[recipe[i].b] -= recipe[i].bn;
                if (out <= 10) inv[out] += q;
                else if (out == 11) pick = q;
                else if (out == 12) axe = 1;
                else armor = q;
            }
            if (tap & (PAD_TRIANGLE | PAD_START)) craft = 0;
            draw_world(hit);
        } else {
            int speed = 20 + turn * 12, tilt = invert ? -24 : 24;
            for (int n = 0; n < dt; n++) {
            if (down & PAD_LEFT)  yaw -= speed;
            if (down & PAD_RIGHT) yaw += speed;
            if (down & PAD_L2) pitch -= tilt;
            if (down & PAD_R2) pitch += tilt;
            if (pitch > 900) pitch = 900;
            if (pitch < -900) pitch = -900;
            int fx = isin(yaw) / 128, fz = icos(yaw) / 128;
            if (down & PAD_UP)   move(fx, fz);
            if (down & PAD_DOWN) move(-fx, -fz);
            if (down & PAD_L1)   move(-fz, fx);
            if (down & PAD_R1)   move(fz, -fx);

            if (survival) {
                if ((tap & PAD_CROSS) && blocked(px, py - 1, pz)) vy = 68;
                vy -= 6;
                if (vy < -64) vy = -64;
            } else {   /* creative flight */
                vy = (down & PAD_CROSS) ? 32 : (down & PAD_TRIANGLE) ? -32 : 0;
                if (vy > 0 && py > 12 * BS) vy = 0;
            }
            if (!blocked(px, py + vy, pz)) py += vy;
            else {
                int step = vy > 0 ? 1 : -1;
                while (vy && !blocked(px, py + step, pz)) py += step;
                vy = 0;
            }

            if (survival) {
                if (py > peak) peak = py;
                if (blocked(px, py - 1, pz)) {
                    int hurt = ((peak - py) / BS - 2) * 2;
                    if (hurt > 0) {
                        int soak = armor < hurt / 2 ? armor : hurt / 2;
                        armor -= soak;
                        hp -= hurt - soak;
                    }
                    peak = py;
                }
                tick++;
                if (tick % 900 == 0 && food > 0) food--;
                if (tick % 180 == 0) {
                    if (!food) hp--;
                    else if (food > 7 && hp < 10) hp++;
                }
                if (!n && (tap & PAD_TRIANGLE) && berries && food < 10) {
                    berries--;
                    food = food > 7 ? 10 : food + 3;
                }
                if (hp <= 0) { respawn(); died = 120; }
            }

            }
            raycast(hit, prev);
            int list[10], cnt = bar(list);
            held = step(list, cnt, held, (tap & PAD_SELECT) ? 1 : 0);
            const char *warn = 0;
            int aim = hit[0] < 0 ? -1 : (hit[0] * WY + hit[1]) * WZ + hit[2];
            if (aim != mining || !(down & PAD_SQUARE)) prog = 0;
            mining = aim;
            if (aim >= 0 && hit[1] > 0 && (down & PAD_SQUARE)) {
                int b = world[hit[0]][hit[1]][hit[2]], broke = 0;
                if (!survival) broke = (tap & PAD_SQUARE) != 0;
                else if (pick < need[b]) warn = picks[need[b]];
                else {
                    int rate = (b == 3 || b == 4 || b == 7 || b == 10) ? 1 + pick
                             : (b == 5 || b == 8 || b == 9) && axe ? 4 : 1;
                    prog += rate * dt;
                    broke = prog >= hard[b];
                    tile(140, 132, prog * 40 / hard[b] > 40 ? 40 : prog * 40 / hard[b], 4, white);
                }
                if (broke) {
                    world[hit[0]][hit[1]][hit[2]] = 0;
                    if (inv[b] < 99) inv[b]++;
                    if ((b == 1 || b == 6) && VSync(-1) % 3 == 0 && berries < 99) berries++;
                    prog = 0;
                }
            }
            if (tap & PAD_CIRCLE) {
                if (survival && hit[0] >= 0 && world[hit[0]][hit[1]][hit[2]] == 8) {
                    craft = 2; row = 0;
                } else if ((!survival || inv[held]) && prev[0] >= 0 &&
                           prev[0] < WX && prev[1] < WY && prev[2] < WZ) {
                    world[prev[0]][prev[1]][prev[2]] = held;
                    if (blocked(px, py, pz)) world[prev[0]][prev[1]][prev[2]] = 0;
                    else if (survival) inv[held]--;
                }
            }

            draw_world(hit);
            tile(157, 119, 7, 1, white);
            tile(160, 116, 1, 7, white);
            cnt = bar(list);
            for (int i = 0; i < cnt; i++) slot(40 + i * 24, 196, list[i], list[i] == held);
            if (survival) counts(slots, list, cnt);
            if (survival) {
                pips(8, 188, hp, crystal, red);
                pips(222, 188, food, berry, gold);
                pips(8, 178, armor, plate, steel);
                if (warn) FntPrint(hud, "          NEEDS %s", warn);
                else if (died) { died--; FntPrint(hud, "            YOU PERISHED"); }
                else FntPrint(hud, " BERRIES %d          %s", berries, names[held]);
            } else FntPrint(hud, " CREATIVE            %s", names[held]);
            if (tap & PAD_START) { craft = 1; row = 0; }
        }

        frames++;
        if (VSync(-1) - mark >= 60) { fps = frames; frames = 0; mark = VSync(-1); }
        if (!menu) FntPrint(meter, "FPS %d          %s%s", fps, picks[pick], axe ? " + AXE" : "");

        DrawSync(0);
        VSync(0);
        PutDispEnv(&buf[cur].disp);
        DrawOTagEnv(&buf[cur].ot[OTLEN - 1], &buf[cur].draw);
        FntFlush(text);
        FntFlush(hud);
        FntFlush(meter);
        FntFlush(bench);
        FntFlush(slots);
        cur ^= 1;
        ClearOTagR(buf[cur].ot, OTLEN);
        next = buf[cur].prims;
    }
    return 0;
}
