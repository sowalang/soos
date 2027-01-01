// Rejestry wektorowe i liczby z przecinkiem: część procesora z cpu.c. 0 znaczy, że takiej instrukcji nie ma.
#define VD S->v[i & 31]
#define VN S->v[i >> 5 & 31]
#define VM S->v[i >> 16 & 31]
#define BIT(n) (i >> (n) & 1)
#define PUT(r, q) do { V r_ = (r); if (!(q)) r_.d[1] = 0; VD = r_; return 1; } while (0)
#define BY_SIZE(e8, e16, e32, e64) do { switch (size) { case 0: e8; break; case 1: e16; break; case 2: e32; break; default: e64; } } while (0)
#define EACH(r, a, b, op) BY_SIZE(r.vb = (B16)(a.vb op b.vb), r.vh = (H8)(a.vh op b.vh), r.vs = (S4)(a.vs op b.vs), r.vd = (D2)(a.vd op b.vd))
#define EACH_SIGNED(r, a, b, op) BY_SIZE(r.vb = (B16)(a.ib op b.ib), r.vh = (H8)(a.ih op b.ih), r.vs = (S4)(a.is op b.is), r.vd = (D2)(a.id op b.id))

static u64 lane(const V *v, u32 size, u32 k) { return size == 0 ? v->b[k] : size == 1 ? v->h[k] : size == 2 ? v->s[k] : v->d[k]; }
static i64 lane_signed(const V *v, u32 size, u32 k) { u32 n = 64 - (8u << size); return (i64)(lane(v, size, k) << n) >> n; }
static void set_lane(V *v, u32 size, u32 k, u64 x) { if (size == 0) v->b[k] = (u8)x; else if (size == 1) v->h[k] = (u16)x; else if (size == 2) v->s[k] = (u32)x; else v->d[k] = x; }

// ---------- trzy rejestry tej samej wielkości ----------
static u64 shifted(u64 a, int by, u32 size, int is_signed) {
    int bits = 8 << size;
    if (by >= bits) return 0;
    if (by >= 0) return a << by;
    if (is_signed) { i64 s = (i64)(a << (64 - bits)) >> (64 - bits); return (u64)(s >> (-by > 63 ? 63 : -by)); }
    return -by >= bits ? 0 : a >> -by;
}
static int same(u32 i, u32 q) {
    u32 size = i >> 22 & 3, u = BIT(29), o = i >> 11 & 31, n = (q ? 16u : 8u) >> size;
    V a = VN, b = VM, r = { .d = { 0, 0 } };
    if (o == 3) {
        switch (u << 2 | size) {
        case 0: r.vd = a.vd & b.vd; break;
        case 1: r.vd = a.vd & ~b.vd; break;
        case 2: r.vd = a.vd | b.vd; break;
        case 3: r.vd = a.vd | ~b.vd; break;
        case 4: r.vd = a.vd ^ b.vd; break;
        case 5: r.vd = (a.vd & VD.vd) | (b.vd & ~VD.vd); break;
        case 6: r.vd = (a.vd & b.vd) | (VD.vd & ~b.vd); break;
        default: r.vd = (a.vd & ~b.vd) | (VD.vd & b.vd); break;
        }
        PUT(r, q);
    }
    if (size == 3 && !q) return 0;
    switch (o) {
    case 1: case 5:     // dodawanie i odejmowanie, które zatrzymuje się na granicy
        for (u32 k = 0; k < n; k++) {
            u32 bits = 64 - (8u << size);
            u64 x = lane(&a, size, k) << bits, y = lane(&b, size, k) << bits, z = o == 1 ? x + y : x - y;
            int over = u ? (o == 1 ? z < x : x < y) : (i64)((o == 1 ? ~(x ^ y) : x ^ y) & (x ^ z)) < 0;
            if (over) { z = u ? (o == 1 ? ~0ull : 0) : (u64)((i64)x >> 63) ^ 0x7fffffffffffffffull; S->fpsr |= 1 << 27; }
            set_lane(&r, size, k, z >> bits);
        }
        PUT(r, q);
    case 6: if (u) EACH(r, a, b, >); else EACH_SIGNED(r, a, b, >); PUT(r, q);
    case 7: if (u) EACH(r, a, b, >=); else EACH_SIGNED(r, a, b, >=); PUT(r, q);
    case 8: for (u32 k = 0; k < n; k++) set_lane(&r, size, k, shifted(lane(&a, size, k), (signed char)lane(&b, size, k), size, !u)); PUT(r, q);
    case 12: case 13: case 20: case 21:
        if (size == 3) return 0;
        for (u32 k = 0; k < n; k++) {
            V *p = o < 16 || k < n / 2 ? &a : &b;
            u32 at = o < 16 ? k : 2 * k % n;
            V *p2 = o < 16 ? &b : p;
            u32 at2 = o < 16 ? k : at + 1;
            u64 x = lane(p, size, at), y = lane(p2, size, at2);
            int more = u ? x > y : lane_signed(p, size, at) > lane_signed(p2, size, at2);
            set_lane(&r, size, k, more == !(o & 1) ? x : y);
        }
        PUT(r, q);
    case 16: if (u) EACH(r, a, b, -); else EACH(r, a, b, +); PUT(r, q);
    case 17:
        if (u) EACH(r, a, b, ==);
        else { V t, zero = { .d = { 0, 0 } }; t.vd = a.vd & b.vd; EACH(r, t, zero, !=); }
        PUT(r, q);
    case 18: { if (size == 3) return 0; V t, d = VD; EACH(t, a, b, *); if (u) EACH(r, d, t, -); else EACH(r, d, t, +); PUT(r, q); }
    case 19: if (size == 3 || u) return 0; EACH(r, a, b, *); PUT(r, q);
    case 23: if (u) return 0; for (u32 k = 0; k < n; k++) { V *p = k < n / 2 ? &a : &b; u32 at = 2 * k % n; set_lane(&r, size, k, lane(p, size, at) + lane(p, size, at + 1)); } PUT(r, q);
    }
    return 0;
}

// ---------- jeden rejestr ----------
static u64 flip(u64 v, u32 to, u32 size) {      // kolejność kawałków wielkości size w kawałku wielkości to
    u64 r = 0;
    u32 bits = 8u << size;
    for (u32 k = 0; k < 1u << (to - size); k++) { r = r << bits | (v & low(bits)); v >>= bits; }
    return r;
}
static int one(u32 i, u32 q) {
    u32 size = i >> 22 & 3, u = BIT(29), o = i >> 12 & 31, n = (q ? 16u : 8u) >> size;
    V a = VN, r = { .d = { 0, 0 } }, zero = { .d = { 0, 0 } };
    switch (o) {
    case 0: case 1: {
        u32 to = o ? 1 : u ? 2 : 3;
        if (size >= to || (o && u)) return 0;
        for (u32 k = 0; k < 16u >> to; k++) set_lane(&r, to, k, flip(lane(&a, to, k), to, size));
        PUT(r, q);
    }
    case 2:
        if (size == 3) return 0;
        for (u32 k = 0; k < n; k += 2) set_lane(&r, size + 1, k / 2, u ? lane(&a, size, k) + lane(&a, size, k + 1) : (u64)(lane_signed(&a, size, k) + lane_signed(&a, size, k + 1)));
        PUT(r, q);
    case 4:
        if (size == 3) return 0;
        for (u32 k = 0; k < n; k++) {
            i64 s = lane_signed(&a, size, k);
            u64 x = u ? lane(&a, size, k) : (u64)(s ^ s >> 63);
            set_lane(&r, size, k, (x ? (u64)__builtin_clzll(x) : 64) - (64 - (8u << size)) - !u);
        }
        PUT(r, q);
    case 5:
        if (u && size > 1) return 0;
        if (u && !size) r.vd = ~a.vd;
        else if (size) return 0;
        else for (u32 k = 0; k < 16; k++) r.b[k] = (u8)__builtin_popcount(a.b[k]);
        PUT(r, q);
    case 18:
        if (size == 3 || u) return 0;
        if (q) r.d[0] = VD.d[0];
        for (u32 k = 0; k < 8u >> size; k++) set_lane(&r, size, k + (q ? 8u >> size : 0), lane(&a, size + 1, k));
        VD = r;
        return 1;
    }
    if (size == 3 && !q) return 0;
    switch (o) {
    case 8: if (u) EACH_SIGNED(r, a, zero, >=); else EACH_SIGNED(r, a, zero, >); PUT(r, q);
    case 9: if (u) EACH_SIGNED(r, a, zero, <=); else EACH(r, a, zero, ==); PUT(r, q);
    case 10: if (u) return 0; EACH_SIGNED(r, a, zero, <); PUT(r, q);
    case 11: for (u32 k = 0; k < n; k++) set_lane(&r, size, k, u || lane_signed(&a, size, k) < 0 ? 0 - lane(&a, size, k) : lane(&a, size, k)); PUT(r, q);
    }
    return 0;
}
static int across(u32 i, u32 q) {
    u32 size = i >> 22 & 3, u = BIT(29), o = i >> 12 & 31, n = (q ? 16u : 8u) >> size;
    V a = VN, r = { .d = { 0, 0 } };
    if (size == 3 || (size == 2 && !q)) return 0;
    u64 best = lane(&a, size, 0), sum = 0;
    i64 best_signed = lane_signed(&a, size, 0);
    for (u32 k = 0; k < n; k++) {
        u64 x = lane(&a, size, k);
        i64 y = lane_signed(&a, size, k);
        sum += u ? x : (u64)y;
        if (o == 10 ? x > best : x < best) best = x;
        if (o == 10 ? y > best_signed : y < best_signed) best_signed = y;
    }
    if (o == 27 && !u) set_lane(&r, size, 0, sum);
    else if (o == 3) set_lane(&r, size + 1, 0, sum);
    else if (o == 10 || o == 26) set_lane(&r, size, 0, u ? best : (u64)best_signed);
    else return 0;
    PUT(r, 1);
}

// ---------- rejestry różnej wielkości, kopie i przestawianie ----------
static int wider(u32 i, u32 q) {
    u32 size = i >> 22 & 3, u = BIT(29), o = i >> 12 & 15, n = 8u >> size;
    V a = VN, b = VM, d = VD, r;
    if (size == 3) return 0;
    for (u32 k = 0; k < n; k++) {
        u32 at = q ? n + k : k;
        u64 x = o & 1 ? lane(&a, size + 1, k) : u ? lane(&a, size, at) : (u64)lane_signed(&a, size, at), y = u ? lane(&b, size, at) : (u64)lane_signed(&b, size, at), z = lane(&d, size + 1, k);
        switch (o) {
        case 0: case 1: z = x + y; break;
        case 2: case 3: z = x - y; break;
        case 8: z += x * y; break;
        case 10: z -= x * y; break;
        case 12: z = x * y; break;
        default: return 0;
        }
        set_lane(&r, size + 1, k, z);
    }
    VD = r;
    return 1;
}
static int copy(u32 i, u32 q) {
    u32 imm = i >> 16 & 31, how = i >> 11 & 15;
    if (!(imm & 15)) return 0;
    u32 size = (u32)__builtin_ctz(imm), k = imm >> (size + 1), n = 16u >> size;
    V a = VN, r = { .d = { 0, 0 } };
    u64 x = S->x[i >> 5 & 31];
    if (BIT(29)) {
        if (!q || how & ((1u << size) - 1)) return 0;
        set_lane(&VD, size, k, lane(&a, size, how >> size));
        return 1;
    }
    switch (how) {
    case 0: case 1:
        if (size == 3 && !q) return 0;
        if (!how) x = lane(&a, size, k);
        for (u32 j = 0; j < n; j++) set_lane(&r, size, j, x);
        PUT(r, q);
    case 3: if (!q) return 0; set_lane(&VD, size, k, x); return 1;
    case 5: if (size > 1 + q) return 0; x = (u64)lane_signed(&a, size, k); S->x[i & 31] = q ? x : (u32)x; S->x[31] = 0; return 1;
    case 7: if ((size == 3) != q) return 0; S->x[i & 31] = lane(&a, size, k); S->x[31] = 0; return 1;
    }
    return 0;
}
static int mix(u32 i, u32 q) {
    u32 size = i >> 22 & 3, o = i >> 12 & 7, n = (q ? 16u : 8u) >> size, second = o >> 2;
    V a = VN, b = VM, r = { .d = { 0, 0 } };
    if ((size == 3 && !q) || !(o & 3)) return 0;
    for (u32 k = 0; k < n; k++) {
        u64 v;
        if ((o & 3) == 1) { u32 at = 2 * k + second; v = at < n ? lane(&a, size, at) : lane(&b, size, at - n); }
        else if ((o & 3) == 2) v = lane(k & 1 ? &b : &a, size, (k & ~1u) + second);
        else v = lane(k & 1 ? &b : &a, size, k / 2 + (second ? n / 2 : 0));
        set_lane(&r, size, k, v);
    }
    PUT(r, q);
}
static int table(u32 i, u32 q) {
    u32 count = ((i >> 13 & 3) + 1) * 16;
    V b = VM, r = { .d = { 0, 0 } };
    if (i >> 22 & 3) return 0;
    for (u32 k = 0; k < 16; k++) r.b[k] = b.b[k] < count ? S->v[((i >> 5) + b.b[k] / 16) & 31].b[b.b[k] & 15] : BIT(12) ? VD.b[k] : 0;
    PUT(r, q);
}
static int extract(u32 i, u32 q) {
    u32 at = i >> 11 & 15, n = q ? 16 : 8;
    V a = VN, b = VM, r = { .d = { 0, 0 } };
    if (i >> 22 & 3 || at >= n) return 0;
    for (u32 k = 0; k < n; k++) r.b[k] = at + k < n ? a.b[at + k] : b.b[at + k - n];
    PUT(r, q);
}

// ---------- stałe i przesunięcia o stałą ----------
static u64 small_float(u32 b, int is_double) {
    u32 e = b >> 6 & 1;
    if (is_double) return (u64)(b >> 7) << 63 | (u64)(e ? 0xff : 0x100) << 54 | (u64)(b & 63) << 48;
    return (b >> 7) << 31 | (e ? 0x1fu : 0x20u) << 25 | (b & 63) << 19;
}
static int constant(u32 i, u32 q) {
    u32 mode = i >> 12 & 15, minus = BIT(29);
    u64 b = (i >> 11 & 0xe0) | (i >> 5 & 31), v;
    V r = VD;
    if (BIT(11)) return 0;
    if (mode < 8) { v = b << (mode >> 1) * 8; v |= v << 32; }
    else if (mode < 12) { v = b << (mode >> 1 & 1) * 8; v |= v << 16; v |= v << 32; }
    else if (mode < 14) { v = mode & 1 ? b << 16 | 0xffff : b << 8 | 0xff; v |= v << 32; }
    else if (mode == 14) { v = 0; if (minus) { for (u32 k = 0; k < 8; k++) if (b >> k & 1) v |= 0xffull << 8 * k; } else v = b * 0x0101010101010101ull; minus = 0; }
    else if (minus) { if (!q) return 0; v = small_float((u32)b, 1); minus = 0; }
    else { v = small_float((u32)b, 0); v |= v << 32; }
    if (minus) v = ~v;
    if (mode < 12 && mode & 1) { if (minus) { r.d[0] &= v; r.d[1] &= v; } else { r.d[0] |= v; r.d[1] |= v; } }
    else r.d[0] = r.d[1] = v;
    PUT(r, q);
}
static int shift(u32 i, u32 q, int scalar) {
    u32 imm = i >> 16 & 127, size = 31 - (u32)__builtin_clz(imm >> 3), bits = 8u << size, n = (q ? 16u : 8u) >> size, u = BIT(29), o = i >> 11 & 31, right = 2 * bits - imm, left = imm - bits;
    V a = VN, d = VD, r = { .d = { 0, 0 } };
    if (o == 16 || o == 17) {       // do mniejszych: shrn i rshrn
        if (size == 3 || u || scalar) return 0;
        if (q) r.d[0] = d.d[0];
        for (u32 k = 0; k < 8u >> size; k++) set_lane(&r, size, k + (q ? 8u >> size : 0), (lane(&a, size + 1, k) + (o & 1 ? 1ull << (right - 1) : 0)) >> right);
        VD = r;
        return 1;
    }
    if (o == 20) {                  // do większych: ushll i sshll
        if (size == 3 || scalar) return 0;
        for (u32 k = 0; k < 8u >> size; k++) { u32 at = q ? k + (8u >> size) : k; set_lane(&r, size + 1, k, (u ? lane(&a, size, at) : (u64)lane_signed(&a, size, at)) << left); }
        VD = r;
        return 1;
    }
    if (size == 3 && !q) return 0;
    for (u32 k = 0; k < n; k++) {
        u64 x = lane(&a, size, k), y = lane(&d, size, k), moved = u ? right > 63 ? 0 : x >> right : (u64)(lane_signed(&a, size, k) >> (right > 63 ? 63 : right));
        switch (o) {
        case 0: x = moved; break;
        case 2: x = y + moved; break;
        case 8: if (!u) return 0; x = right > 63 ? y : (y & ~(low(bits) >> right)) | (x & low(bits)) >> right; break;
        case 10: x = u ? (y & low(left)) * (left != 0) | x << left : x << left; break;
        default: return 0;
        }
        set_lane(&r, size, k, x);
    }
    PUT(r, q && !scalar);
}

// ---------- liczby z przecinkiem ----------
// Gdy wynik nie jest liczbą, każdy procesor wpisuje inne bity. Tu są takie jak w ARM64. Flag błędów w FPSR nie ma, bo programy w Sowie ich nie czytają.
#define QUIET 0x8000000000000ull
static double as_double(u64 v) { V t; t.d[0] = v; return t.g[0]; }
static u64 as_bits(double v) { V t; t.g[0] = v; return t.d[0]; }
static float as_float(u32 v) { V t; t.s[0] = v; return t.f[0]; }
static u32 as_bits32(float v) { V t; t.f[0] = v; return t.s[0]; }
static int is_nan(u64 v) { return (v & ~0ull >> 1) > 0x7ff0000000000000ull; }
static int is_nan32(u32 v) { return (v & 0x7fffffff) > 0x7f800000; }
static u64 nan_of(u64 a, u64 b) { int first = (is_nan(a) && !(a & QUIET)) || (is_nan(a) && !(is_nan(b) && !(b & QUIET))); return (first ? a : b) | QUIET; }
static u32 nan_of32(u32 a, u32 b) { int first = (is_nan32(a) && !(a & 0x400000)) || (is_nan32(a) && !(is_nan32(b) && !(b & 0x400000))); return (first ? a : b) | 0x400000; }
// fmul, fdiv, fadd, fsub, fmax, fmin, fmaxnm, fminnm, fnmul
#define ARITH(name, T, W, in, out, is_nan, nan_of, SIGN, DEFAULT, QUIET_BIT) \
static W name(u32 o, W a, W b) { \
    if (o == 6 || o == 7) { if (is_nan(a) && a & QUIET_BIT && !is_nan(b)) return b; if (is_nan(b) && b & QUIET_BIT && !is_nan(a)) return a; } \
    if (is_nan(a) || is_nan(b)) return o == 8 ? nan_of(a, b) ^ SIGN : nan_of(a, b); \
    T x = in(a), y = in(b); W r; \
    switch (o) { \
    case 0: case 8: r = out(x * y); break; \
    case 1: r = out(x / y); break; \
    case 2: r = out(x + y); break; \
    case 3: r = out(x - y); break; \
    case 4: case 6: r = x > y ? a : x < y ? b : a & b; break; \
    default: r = x < y ? a : x > y ? b : a | b; \
    } \
    if (is_nan(r)) r = DEFAULT; \
    return o == 8 ? r ^ SIGN : r; \
}
ARITH(arith, double, u64, as_double, as_bits, is_nan, nan_of, (1ull << 63), 0x7ff8000000000000ull, QUIET)
ARITH(arith32, float, u32, as_float, as_bits32, is_nan32, nan_of32, (1u << 31), 0x7fc00000u, 0x400000u)

static u64 to_integer(double v, int is_signed, int wide) {  // poza zakresem: najbliższa liczba, a NaN to 0
    if (v != v) return 0;
    if (is_signed) {
        double limit = wide ? 9223372036854775808.0 : 2147483648.0;
        u64 most = wide ? ~0ull >> 1 : 0x7fffffff;
        u64 r = v >= limit ? most : v < -limit ? ~most : (u64)(i64)v;
        return wide ? r : (u32)r;
    }
    return v <= -1 ? 0 : v >= (wide ? 18446744073709551616.0 : 4294967296.0) ? wide ? ~0ull : 0xffffffff : v < 0 ? 0 : (u64)v;
}
static double rounded(double v, u32 how) {  // 0 do parzystej, 1 w górę, 2 w dół, 3 do zera, 4 od zera
    switch (how) {
    case 0: return __builtin_rint(v);
    case 1: return __builtin_ceil(v);
    case 2: return __builtin_floor(v);
    case 3: return __builtin_trunc(v);
    }
    double t = __builtin_trunc(v), rest = v - t;
    return rest >= 0.5 ? t + 1 : rest <= -0.5 ? t - 1 : t;
}
static u32 compare(double a, double b) { return a != a || b != b ? 3 : a < b ? 8 : a == b ? 6 : 2; }
static int set_double(u32 i, u64 v) { VD.d[0] = v; VD.d[1] = 0; return 1; }
static int number(u32 i, u32 *nzcv) {
    u32 type = i >> 22 & 3, wide = i >> 31, d = type, o = i >> 16 & 7, r = i >> 19 & 3, to = i & 31;
    u64 *x = S->x;
    if (BIT(29) || BIT(30)) return 0;
    if (!BIT(21)) {                         // liczby ze stałym miejscem przecinka
        u32 f = 64 - (i >> 10 & 63);
        if (type > 1 || (!wide && f > 32)) return 0;
        double scale = as_double((u64)(1023 + f) << 52);
        if (r == 3 && o < 2) {
            x[to] = to_integer((d ? VN.g[0] : (double)VN.f[0]) * scale, !o, (int)wide); x[31] = 0;
            return 1;
        }
        return 0;
    }
    if (!(i >> 10 & 63)) {
        u64 v = x[i >> 5 & 31];
        if (type == 2 && r == 1 && wide && o == 6) { x[to] = VN.d[1]; x[31] = 0; return 1; }
        if (type == 2 && r == 1 && wide && o == 7) { VD.d[1] = v; return 1; }
        if (type > 1) return 0;
        if (o >= 6) {
            if (r || wide != d) return 0;
            if (o == 7) return set_double(i, wide ? v : (u32)v);
            x[to] = wide ? VN.d[0] : VN.s[0]; x[31] = 0;
            return 1;
        }
        if (o == 2 || o == 3) {
            if (r) return 0;
            if (!wide) v = o == 2 ? (u64)(i64)(i32)v : (u32)v;
            return set_double(i, d ? as_bits(o == 2 ? (double)(i64)v : (double)v) : as_bits32(o == 2 ? (float)(i64)v : (float)v));
        }
        if (o >= 4 && r) return 0;
        x[to] = to_integer(rounded(d ? VN.g[0] : (double)VN.f[0], o >= 4 ? 4 : r), !(o & 1), (int)wide); x[31] = 0;
        return 1;
    }
    if (type > 1 || wide) return 0;
    V a = VN, b = VM;
    if ((i >> 10 & 31) == 16) {
        u32 k = i >> 15 & 63;
        u64 bits = d ? a.d[0] : a.s[0], sign = d ? 1ull << 63 : 1ull << 31;
        if (k == 0) return set_double(i, bits);
        if (k == 1) return set_double(i, bits & ~sign);
        if (k == 2) return set_double(i, bits ^ sign);
        if (k == 4 && d) return set_double(i, is_nan(bits) ? (u32)(bits >> 63) << 31 | 0x7fc00000u | (u32)(bits >> 29 & 0x3fffff) : as_bits32((float)a.g[0]));
        if (k == 5 && !d) return set_double(i, is_nan32((u32)bits) ? (bits >> 31) << 63 | 0x7ff8000000000000ull | (bits & 0x3fffff) << 29 : as_bits((double)a.f[0]));
        if (k == 3) {
            if (d ? is_nan(bits) : is_nan32((u32)bits)) return set_double(i, bits | (d ? QUIET : 0x400000));
            if (bits & sign && bits & ~sign) return set_double(i, d ? 0x7ff8000000000000ull : 0x7fc00000);
            return set_double(i, d ? as_bits(__builtin_sqrt(a.g[0])) : as_bits32(__builtin_sqrtf(a.f[0])));
        }
        if (k >= 8 && k <= 15 && k != 13) {
            if (d ? is_nan(bits) : is_nan32((u32)bits)) return set_double(i, bits | (d ? QUIET : 0x400000));
            double v = rounded(d ? a.g[0] : (double)a.f[0], k > 12 ? 0 : k - 8);
            return set_double(i, (d ? as_bits(v) : as_bits32((float)v)) | (bits & sign));
        }
        return 0;
    }
    if ((i >> 10 & 15) == 8) {
        if (i >> 14 & 3 || i & 7 || (BIT(3) && i >> 16 & 31)) return 0;
        double y = BIT(3) ? 0 : d ? b.g[0] : (double)b.f[0];
        *nzcv = compare(d ? a.g[0] : (double)a.f[0], y);
        return 1;
    }
    if ((i >> 10 & 7) == 4) return i >> 5 & 31 ? 0 : set_double(i, small_float(i >> 13 & 255, (int)d));
    u32 pass = holds[i >> 12 & 15] >> *nzcv & 1;
    switch (i >> 10 & 3) {
    case 1: *nzcv = pass ? compare(d ? a.g[0] : (double)a.f[0], d ? b.g[0] : (double)b.f[0]) : i & 15; return 1;
    case 3: return set_double(i, pass ? d ? a.d[0] : a.s[0] : d ? b.d[0] : b.s[0]);
    case 2: { u32 k = i >> 12 & 15; return k > 8 ? 0 : set_double(i, d ? arith(k, a.d[0], b.d[0]) : arith32(k, a.s[0], b.s[0])); }
    }
    return 0;
}

// ---------- wybór ----------
static int simd(u32 i, u32 *nzcv) {
    u32 q = BIT(30), top = i >> 24 & 31;
    if (i >> 31 || top == 30) {
        if (top != 30) return 0;
        if (!q) return number(i, nzcv);
        if (i >> 31) return 0;
        // Jedna liczba 64-bitowa: to samo co na wektorze, a górna połowa jest zerowa.
        u32 o;
        if (BIT(21) && BIT(10)) {
            o = i >> 11 & 31;
            if ((i >> 22 & 3) != 3 || !(o == 6 || o == 7 || o == 8 || o == 16 || o == 17)) return 0;
            if (!same(i, 1)) return 0;
            VD.d[1] = 0;
            return 1;
        }
        if ((i >> 17 & 31) == 16 && (i >> 10 & 3) == 2) {
            o = i >> 12 & 31;
            u32 d = BIT(22);
            V a = VN;
            if (o == 29 && !BIT(23)) {
                if (BIT(29)) return set_double(i, d ? as_bits((double)a.d[0]) : as_bits32((float)a.s[0]));
                return set_double(i, d ? as_bits((double)(i64)a.d[0]) : as_bits32((float)(i32)a.s[0]));
            }
            if (o == 27 && BIT(23)) return set_double(i, to_integer(d ? a.g[0] : (double)a.f[0], !BIT(29), (int)d));
            if ((i >> 22 & 3) != 3 || o < 8 || o > 11 || !one(i, 1)) return 0;
            VD.d[1] = 0;
            return 1;
        }
        if ((i >> 10 & 0xfff) == 0xc6e && !BIT(29) && BIT(23) && BIT(22)) return set_double(i, VN.d[0] + VN.d[1]);
        if (!(i >> 21 & 7) && !BIT(29) && (i >> 10 & 63) == 1 && i >> 16 & 15) {
            u32 imm = i >> 16 & 31, size = (u32)__builtin_ctz(imm);
            return set_double(i, lane(&VN, size, imm >> (size + 1)));
        }
        return 0;
    }
    if (top == 31) return q && !BIT(23) && BIT(22) && BIT(10) && (i >> 11 & 31) != 16 && (i >> 11 & 31) != 17 ? shift(i, 1, 1) : 0;
    if (top == 15) return BIT(23) || !BIT(10) ? 0 : i >> 19 & 15 ? shift(i, q, 0) : constant(i, q);
    if (top != 14) return 0;
    if (BIT(21)) {
        if (BIT(10)) return same(i, q);
        if (!BIT(11)) return wider(i, q);
        return (i >> 17 & 31) == 16 ? one(i, q) : (i >> 17 & 31) == 24 ? across(i, q) : 0;
    }
    if (BIT(15)) return 0;
    if (BIT(10)) return i >> 22 & 3 ? 0 : copy(i, q);
    if (BIT(29)) return extract(i, q);
    return BIT(11) ? mix(i, q) : table(i, q);
}

// ---------- ld1…ld4 i st1…st4 ----------
// Liczba bajtów; 0, gdy takiej instrukcji nie ma. Bajty leżą po kolei w S->bytes.
typedef struct { u32 count, size, index, every, one; } Plan;    // ile rejestrów, wielkość, który element, do wszystkich, osobno rejestr po rejestrze
static u32 plan(u32 i, Plan *p) {
    u32 q = BIT(30), size = i >> 10 & 3, o = i >> 12 & 15;
    if (!BIT(23) && i >> 16 & 31) return 0;
    if (!BIT(24)) {
        static const u8 registers[16] = { 4, 0, 4, 0, 3, 0, 3, 1, 2, 0, 2, 0, 0, 0, 0, 0 };
        *p = (Plan){ registers[o], size, 0, 0, o == 2 || o == 6 || o == 7 || o == 10 };
        if (BIT(21) || !p->count || (!p->one && size == 3 && !q)) return 0;
        return p->count * (q ? 16 : 8);
    }
    u32 scale = o >> 2, s = o & 1;
    *p = (Plan){ ((o >> 1 & 1) << 1 | BIT(21)) + 1, scale, 0, 0, 0 };
    if (scale == 0) p->index = q << 3 | s << 2 | size;
    else if (scale == 1) { if (size & 1) return 0; p->index = q << 2 | s << 1 | size >> 1; }
    else if (scale == 2) { if (size > 1 || (size && s)) return 0; if (size) { p->size = 3; p->index = q; } else p->index = q << 1 | s; }
    else { if (!BIT(22) || s) return 0; p->every = 1; p->size = size; }
    return p->count << p->size;
}
static u32 simd_plan(u32 i) { Plan p; return plan(i, &p); }
static void simd_loaded(u32 i) {
    Plan p;
    u32 bytes = plan(i, &p), q = BIT(30), es = 1u << p.size, full = q ? 16 : 8;
    V r[4];
    for (u32 k = 0; k < p.count; k++) { r[k] = S->v[(i + k) & 31]; if (!BIT(24)) r[k].d[0] = r[k].d[1] = 0; }
    for (u32 k = 0; k < bytes; k++) {
        u32 e = k / es;
        if (BIT(24)) r[e].b[p.index * es + k % es] = S->bytes[k];
        else if (p.one) r[k / full].b[k % full] = S->bytes[k];
        else r[e % p.count].b[e / p.count * es + k % es] = S->bytes[k];
    }
    for (u32 k = 0; k < p.count; k++) {
        if (p.every) { for (u32 j = es; j < 16; j++) r[k].b[j] = r[k].b[j - es]; if (!q) r[k].d[1] = 0; }
        S->v[(i + k) & 31] = r[k];
    }
}
static void simd_stored(u32 i) {
    Plan p;
    u32 bytes = plan(i, &p), es = 1u << p.size, full = BIT(30) ? 16 : 8;
    for (u32 k = 0; k < bytes; k++) {
        u32 e = k / es;
        S->bytes[k] = BIT(24) ? S->v[(i + e) & 31].b[p.index * es + k % es] : p.one ? S->v[(i + k / full) & 31].b[k % full] : S->v[(i + e % p.count) & 31].b[e / p.count * es + k % es];
    }
}
