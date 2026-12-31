/* Gritstone: a small voxel dig-and-build game for PS1 (PSn00bSDK) */
#include <stdint.h>
#include <psxgpu.h>
#include <psxgte.h>
#include <psxpad.h>
#include <psxapi.h>
#include <inline_c.h>

#define WX 16
#define WY 8
#define WZ 16
#define BS 256          /* block size in world units */
#define EYE 384
#define OTLEN 4096
#define PRIMLEN 65536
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
static const uint8_t colors[5][3] = {
    {0,0,0}, {72,140,96}, {168,104,72}, {92,96,120}, {224,160,40}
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

static void generate(void) {
    for (int x = 0; x < WX; x++)
        for (int z = 0; z < WZ; z++) {
            int h = 4 + ((isin(x * 380) + icos(z * 290)) >> 12);
            for (int y = 0; y < WY; y++) {
                int b = 0;
                if (y < h) b = (y == h - 1) ? 1 : (y == 0 ? 3 : 2);
                if (b == 3 && (x * 7 + z * 13) % 11 == 0) b = 4;
                world[x][y][z] = b;
            }
        }
    px = pz = 8 * BS + BS/2;
    py = 6 * BS;
    vy = yaw = pitch = 0;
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

typedef struct { int x, y, z; } V3;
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

static void face_clipped(const SVECTOR *v, int r, int g, int b) {
    static const uint8_t ring[4] = {0, 1, 3, 2};
    V3 poly[2][10];
    int n = 4, a = 0, sum = 0;
    for (int i = 0; i < 4; i++) {
        const SVECTOR *s = &v[ring[i]];
        int *o = &poly[0][i].x;
        for (int j = 0; j < 3; j++)
            o[j] = (view.m[j][0]*s->vx + view.m[j][1]*s->vy + view.m[j][2]*s->vz) >> 12;
        sum += poly[0][i].z;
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
        POLY_F3 *t = (POLY_F3 *)next;
        if (next + sizeof(POLY_F3) > buf[cur].prims + PRIMLEN) return;
        setPolyF3(t);
        setRGB0(t, r, g, b);
        setXY3(t, sx[0], sy[0], sx[i], sy[i], sx[i+1], sy[i+1]);
        addPrim(&buf[cur].ot[otz], t);
        next += sizeof(POLY_F3);
    }
}

static void face(int x, int y, int z, int f, int block, int lit) {
    /* corner bits: 1 = +x, 2 = +y, 4 = +z; faces: -x +x -y +y -z +z */
    static const uint8_t c[6][4] = {
        {6,2,4,0}, {3,7,1,5}, {0,1,4,5}, {6,7,2,3}, {2,3,0,1}, {7,6,5,4}
    };
    static const uint8_t shade[6] = {10, 10, 7, 16, 13, 13};
    SVECTOR v[4];
    long sz0, sz1, sz2, sz3, otz;

    if (next + sizeof(POLY_F4) > buf[cur].prims + PRIMLEN) return;
    for (int i = 0; i < 4; i++) {
        int k = c[f][i];
        v[i].vx = (x + (k & 1)) * BS - px;
        v[i].vy = (py + EYE) - (y + ((k >> 1) & 1)) * BS;  /* GTE Y is down */
        v[i].vz = (z + (k >> 2)) * BS - pz;
    }
    int r, g, b;
    {
    int s = shade[f] + (lit ? 8 : 0);
    r = colors[block][0] * s / 16;
    g = colors[block][1] * s / 16;
    b = colors[block][2] * s / 16;
    }
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;

    POLY_F4 *p = (POLY_F4 *)next;
    gte_ldv3(&v[0], &v[1], &v[2]);
    gte_rtpt();
    gte_stsz3(&sz0, &sz1, &sz2);
    gte_stsxy3(&p->x0, &p->x1, &p->x2);
    gte_ldv0(&v[3]);
    gte_rtps();
    gte_stsz(&sz3);
    gte_stsxy(&p->x3);
    if (sz0 < FASTZ || sz1 < FASTZ || sz2 < FASTZ || sz3 < FASTZ) {
        face_clipped(v, r, g, b);
        return;
    }
    gte_avsz4();
    gte_stotz(&otz);
    if (otz < 1 || otz >= OTLEN) return;

    setPolyF4(p);
    setRGB0(p, r, g, b);
    addPrim(&buf[cur].ot[otz], p);
    next += sizeof(POLY_F4);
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

    int eye = py + EYE;
    for (int x = 0; x < WX; x++)
    for (int y = 0; y < WY; y++)
    for (int z = 0; z < WZ; z++) {
        int b = world[x][y][z];
        if (!b) continue;
        int lit = x == target[0] && y == target[1] && z == target[2];
        /* only faces that touch air and point toward the camera */
        if (px < x*BS     && !get(x-1,y,z)) face(x,y,z,0,b,lit);
        if (px > (x+1)*BS && !get(x+1,y,z)) face(x,y,z,1,b,lit);
        if (eye < y*BS     && !get(x,y-1,z)) face(x,y,z,2,b,lit);
        if (eye > (y+1)*BS && !get(x,y+1,z)) face(x,y,z,3,b,lit);
        if (pz < z*BS     && !get(x,y,z-1)) face(x,y,z,4,b,lit);
        if (pz > (z+1)*BS && !get(x,y,z+1)) face(x,y,z,5,b,lit);
    }
}

/* march along the view ray; hit = targeted block, prev = empty cell before it */
static void raycast(int *hit, int *prev) {
    int dx = (isin(yaw) * icos(pitch)) >> 12;
    int dz = (icos(yaw) * icos(pitch)) >> 12;
    int dy = -isin(pitch);
    int last[3] = {-1, -1, -1};
    hit[0] = prev[0] = -1;
    for (int t = 32; t < 4 * BS; t += 24) {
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

int main(void) {
    static const uint8_t white[3] = {255, 255, 255};
    uint16_t last = 0;
    int hit[3], prev[3];

    init();
    generate();
    while (1) {
        PADTYPE *pad = (PADTYPE *)padbuf[0];
        uint16_t down = pad->stat == 0 ? (uint16_t)~pad->btn : 0;
        uint16_t tap = down & ~last;
        last = down;

        if (down & PAD_LEFT)  yaw -= 32;
        if (down & PAD_RIGHT) yaw += 32;
        if ((down & PAD_L2) && pitch > -900) pitch -= 24;
        if ((down & PAD_R2) && pitch < 900)  pitch += 24;
        int fx = isin(yaw) / 128, fz = icos(yaw) / 128;
        if (down & PAD_UP)   move(fx, fz);
        if (down & PAD_DOWN) move(-fx, -fz);
        if (down & PAD_L1)   move(-fz, fx);
        if (down & PAD_R1)   move(fz, -fx);

        int grounded = blocked(px, py - 1, pz);
        if (grounded && (tap & PAD_CROSS)) vy = 68;
        vy -= 6;
        if (vy < -64) vy = -64;
        if (!blocked(px, py + vy, pz)) {
            py += vy;
        } else {
            int step = vy > 0 ? 1 : -1;
            while (!blocked(px, py + step, pz)) py += step;
            vy = 0;
        }

        raycast(hit, prev);
        if (tap & PAD_SELECT) held = held % 4 + 1;
        if (tap & PAD_START) generate();
        if ((tap & PAD_SQUARE) && hit[0] >= 0 && hit[1] > 0)  /* bedrock stays */
            world[hit[0]][hit[1]][hit[2]] = 0;
        if ((tap & PAD_CIRCLE) && prev[0] >= 0 && prev[0] < WX &&
            prev[1] < WY && prev[2] < WZ) {
            world[prev[0]][prev[1]][prev[2]] = held;
            if (blocked(px, py, pz))      /* don't build inside yourself */
                world[prev[0]][prev[1]][prev[2]] = 0;
        }

        draw_world(hit);
        tile(157, 119, 7, 1, white);
        tile(160, 116, 1, 7, white);
        tile(16, 208, 16, 16, colors[held]);

        DrawSync(0);
        VSync(0);
        PutDispEnv(&buf[cur].disp);
        DrawOTagEnv(&buf[cur].ot[OTLEN - 1], &buf[cur].draw);
        cur ^= 1;
        ClearOTagR(buf[cur].ot, OTLEN);
        next = buf[cur].prims;
    }
    return 0;
}
