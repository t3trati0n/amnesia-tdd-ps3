/* Morphological anti-aliasing of one tile (after Reshetov, "Morphological
 * Antialiasing", 2009). Edges are found from the difference to the next pixel;
 * the steps at the two ends of an edge say how far the true line cut into the
 * pixels along it, and those take that share of their neighbour's colour.
 * Plain C with vector extensions: the SPU job and the PC test share it.
 * Pixels are four bytes, X R G B. */
#include <string.h>

#define AA_TILE_W 128
#define AA_TILE_H 48
#define AA_HALO_X 32		/* read around a tile; also the longest search */
#define AA_HALO_Y 26
#define AA_REACH_Y 24
#define AA_IN_W (AA_TILE_W + 2 * AA_HALO_X)
#define AA_IN_H (AA_TILE_H + 2 * AA_HALO_Y)

typedef unsigned char aa_v16 __attribute__((vector_size(16)));
typedef unsigned char aa_u8;

static aa_u8 aa_in[AA_IN_H][AA_IN_W * 4] __attribute__((aligned(128)));
static aa_u8 aa_out[AA_TILE_H][AA_TILE_W * 4] __attribute__((aligned(128)));
/* V: edge to the pixel on the left, H: edge to the pixel below. */
static aa_u8 aa_work[3][AA_IN_H][AA_IN_W] __attribute__((aligned(128)));
#define aa_dv aa_work[0]
#define aa_dh aa_work[1]
#define aa_lum aa_work[2]
static aa_u8 aa_v[AA_IN_H][AA_IN_W + 16] __attribute__((aligned(16)));
static aa_u8 aa_h[AA_IN_H][AA_IN_W + 16] __attribute__((aligned(16)));
static aa_u8 aa_up[AA_TILE_H][AA_IN_W] __attribute__((aligned(16)));
static aa_u8 aa_area[AA_HALO_X * 2 + 2][AA_HALO_X + 1];
static aa_u8 aa_rowdown[AA_TILE_H + 1][AA_IN_W] __attribute__((aligned(16)));

static inline aa_v16 aa_splat(aa_u8 a) { aa_v16 v = { a, a, a, a, a, a, a, a, a, a, a, a, a, a, a, a }; return v; }
#ifdef __SPU__
/* The compiler does a shift of bytes one by one (138 instructions). */
static inline aa_v16 aa_max(aa_v16 a, aa_v16 b) { return (aa_v16)spu_sel((vec_uchar16)b, (vec_uchar16)a, spu_cmpgt((vec_uchar16)a, (vec_uchar16)b)); }
static inline aa_v16 aa_absdiff(aa_v16 a, aa_v16 b) { return (aa_v16)spu_absd((vec_uchar16)a, (vec_uchar16)b); }
#define aa_shr(a, n) ((aa_v16)spu_and((vec_uchar16)spu_rlmask((vec_ushort8)(a), -(n)), (unsigned char)(0xff >> (n))))
/* 16 bytes of 0 or 1 -> 16 bits, the first on top. */
static inline unsigned int aa_gather(const aa_u8 *p) { return spu_extract(spu_gather(*(const vec_uchar16 *)(const void *)p), 0); }
#else
static inline aa_v16 aa_max(aa_v16 a, aa_v16 b) { aa_v16 m = (aa_v16)(a > b); return (a & m) | (b & ~m); }
static inline aa_v16 aa_absdiff(aa_v16 a, aa_v16 b)
{
	aa_v16 m = (aa_v16)(a > b);
	return ((a - b) & m) | ((b - a) & ~m);
}
#define aa_shr(a, n) ((a) >> aa_splat(n))
static inline unsigned int aa_gather(const aa_u8 *p)
{
	unsigned int r = 0, i;
	for (i = 0; i < 16; ++i) r = r * 2 + (p[i] & 1);
	return r;
}
#endif
/* A row of edges as bits, and the next column from x on that has one (or, with
 * flip, that has none); AA_IN_W if there is no such column. */
static inline unsigned int aa_bits(const aa_u8 *row, unsigned int *bits)
{
	unsigned int any = 0;
	int i;
	for (i = 0; i < AA_IN_W / 32; ++i) {
		bits[i] = aa_gather(row + i * 32) << 16 | aa_gather(row + i * 32 + 16);
		any |= bits[i];
	}
	return any;
}
static inline int aa_next(const unsigned int *bits, int x, unsigned int flip)
{
	int i = x >> 5;
	unsigned int now;
	if (x >= AA_IN_W) return AA_IN_W;
	now = (bits[i] ^ flip) & (0xffffffffu >> (x & 31));
	while (!now) {
		if (++i == AA_IN_W / 32) return AA_IN_W;
		now = bits[i] ^ flip;
	}
	return i * 32 + __builtin_clz(now);
}
static inline int aa_any(const aa_u8 *p)
{
	const unsigned int *w = (const unsigned int *)(const void *)p;
	return (w[0] | w[1] | w[2] | w[3]) != 0;
}

static void aa_init(void)
{
	int l, d;
	for (l = 0; l < AA_HALO_X * 2 + 2; ++l)
		for (d = 0; d <= AA_HALO_X; ++d) {
			float a = l ? 0.5f - (d + 0.5f) / l : 0;
			if (l == 1) a = 0.125f;
			aa_area[l][d] = a > 0 ? (aa_u8)(a * 256 + 0.5f) : 0;
		}
}

/* Biggest of R, G and B of 16 pixels. */
static inline aa_v16 aa_max16(aa_v16 d0, aa_v16 d1, aa_v16 d2, aa_v16 d3)
{
	static const aa_v16 low = { 0, 4, 8, 12, 16, 20, 24, 28, 0, 4, 8, 12, 16, 20, 24, 28 };
	static const aa_v16 join = { 0, 1, 2, 3, 4, 5, 6, 7, 16, 17, 18, 19, 20, 21, 22, 23 };
	aa_v16 r = aa_splat(0);
	int c;
	for (c = 1; c < 4; ++c) {
		const aa_v16 pick = low + aa_splat((aa_u8)c);
		r = aa_max(r, __builtin_shuffle(__builtin_shuffle(d0, d1, pick), __builtin_shuffle(d2, d3, pick), join));
	}
	return r;
}

static inline aa_v16 aa_diff16(const aa_v16 *a, const aa_v16 *b)
{
	return aa_max16(aa_absdiff(a[0], b[0]), aa_absdiff(a[1], b[1]), aa_absdiff(a[2], b[2]), aa_absdiff(a[3], b[3]));
}

static inline void aa_blend(int y, int x, int oy, int ox, int area)
{
	/* The pixel (y, x) of the tile takes area / 256 of (oy, ox). */
	aa_u8 *to;
	const aa_u8 *from, *with;
	if (area == 0 || y < AA_HALO_Y || y >= AA_HALO_Y + AA_TILE_H || x < AA_HALO_X || x >= AA_HALO_X + AA_TILE_W) return;
	to = &aa_out[y - AA_HALO_Y][(x - AA_HALO_X) * 4];
	from = &aa_in[y][x * 4];
	with = &aa_in[oy][ox * 4];
#ifdef __SPU__
	{
		/* R, G, B and X as words; X keeps its value. */
		static const vec_uchar16 colours = { 128, 128, 128, 1, 128, 128, 128, 2, 128, 128, 128, 3, 128, 128, 128, 128 };
		static const vec_uchar16 all = { 128, 128, 128, 1, 128, 128, 128, 2, 128, 128, 128, 3, 128, 128, 128, 0 };
		static const vec_uchar16 back = { 15, 3, 7, 11, 15, 3, 7, 11, 15, 3, 7, 11, 15, 3, 7, 11 };
		const qword pt = si_from_ptr(to), pf = si_from_ptr((void *)from), pw = si_from_ptr((void *)with);
		const qword old = si_lqd(pt, 0);
		const qword t = si_rotqby(old, pt), f = si_rotqby(si_lqd(pf, 0), pf), w = si_rotqby(si_lqd(pw, 0), pw);
		const vec_int4 d = spu_sub((vec_int4)si_shufb(w, w, (qword)colours), (vec_int4)si_shufb(f, f, (qword)colours));
		const vec_int4 part = spu_rlmaska(spu_add(spu_mulo((vec_short8)d, spu_splats((short)area)), 128), -8);
		vec_int4 v = spu_add((vec_int4)si_shufb(t, t, (qword)all), part);
		v = spu_andc(v, spu_rlmaska(v, -31));
		v = spu_sel(v, spu_splats(255), spu_cmpgt(v, 255));
		si_stqd(si_shufb(si_shufb((qword)v, (qword)v, (qword)back), old, si_cwd(pt, 0)), pt, 0);
	}
#else
	{
		int c;
		for (c = 1; c < 4; ++c) {
			int v = to[c] + (((with[c] - from[c]) * area + 128) >> 8);
			to[c] = (aa_u8)(v < 0 ? 0 : v > 255 ? 255 : v);
		}
	}
#endif
}

/* aa_in is filled for the image columns x0..x1-1 and rows y0..y1-1 of the tile. */
static void aa_tile(int x0, int x1, int y0, int y1, int threshold)
{
	/* An edge in the dark is a few shades, in the light many: the limit is
	 * threshold / 4 and a sixteenth of the brightness. */
	const aa_v16 least = aa_splat((aa_u8)(threshold >= 255 ? 240 : threshold / 4));
	int x, y, i;

	/* Differences. */
	for (y = 0; y < AA_IN_H; ++y) {
		aa_v16 *dv = (aa_v16 *)aa_dv[y], *dh = (aa_v16 *)aa_dh[y];
		if (y < y0 || y >= y1) {
			memset(aa_dv[y], 0, AA_IN_W);
			memset(aa_dh[y], 0, AA_IN_W);
			continue;
		}
		const aa_v16 *row = (const aa_v16 *)aa_in[y];
		aa_v16 before = row[0];
		for (x = 0; x < AA_IN_W / 16; ++x, row += 4) {
			static const aa_v16 back = { 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27 };
			aa_v16 left[4];
			left[0] = __builtin_shuffle(before, row[0], back);
			left[1] = __builtin_shuffle(row[0], row[1], back);
			left[2] = __builtin_shuffle(row[1], row[2], back);
			left[3] = __builtin_shuffle(row[2], row[3], back);
			before = row[3];
			dv[x] = aa_diff16(row, left);
			dh[x] = y + 1 < y1 ? aa_diff16(row, row + AA_IN_W / 4) : aa_splat(0);
		}
		row = (const aa_v16 *)aa_in[y];
		for (x = 0; x < AA_IN_W / 16; ++x, row += 4) {
			aa_v16 m = aa_max16(row[0], row[1], row[2], row[3]);
			((aa_v16 *)aa_lum[y])[x] = aa_shr(m, 4) + least;
		}
		for (x = 0; x <= x0; ++x) aa_dv[y][x] = 0;
		for (x = 0; x < x0; ++x) aa_dh[y][x] = 0;
		for (x = x1; x < AA_IN_W; ++x) aa_dv[y][x] = aa_dh[y][x] = 0;
	}
	/* Edges: over the limit, and not beside a far stronger one. */
	for (y = 0; y < AA_IN_H; ++y) {
		const aa_v16 *dv = (const aa_v16 *)aa_dv[y], *dh = (const aa_v16 *)aa_dh[y];
		const aa_v16 *da = (const aa_v16 *)aa_dh[y ? y - 1 : 0], *db = (const aa_v16 *)aa_dh[y + 1 < AA_IN_H ? y + 1 : y];
		const aa_v16 *lum = (const aa_v16 *)aa_lum[y];
		aa_v16 *v = (aa_v16 *)aa_v[y], *h = (aa_v16 *)aa_h[y];
		const aa_v16 one = aa_splat(1), none = aa_splat(0);
		for (x = 0; x < AA_IN_W / 16; ++x) {
			static const aa_v16 prev = { 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30 };
			static const aa_v16 next = { 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };
			const aa_v16 limit = lum[x];
			aa_v16 side = aa_max(__builtin_shuffle(x ? dv[x - 1] : none, dv[x], prev),
				__builtin_shuffle(dv[x], x + 1 < AA_IN_W / 16 ? dv[x + 1] : none, next));
			v[x] = (aa_v16)(dv[x] > limit) & (aa_v16)(dv[x] >= aa_shr(side, 1)) & one;
			side = aa_max(da[x], db[x]);
			h[x] = (aa_v16)(dh[x] > limit) & (aa_v16)(dh[x] >= aa_shr(side, 1)) & one;
		}
		v[x] = h[x] = none;
	}

	for (y = 0; y < AA_TILE_H; ++y)
		memcpy(aa_out[y], &aa_in[y + AA_HALO_Y][AA_HALO_X * 4], AA_TILE_W * 4);

	/* Runs along rows. */
	for (y = AA_HALO_Y - 1; y < AA_HALO_Y + AA_TILE_H; ++y) {
		const aa_u8 *h = aa_h[y], *va = aa_v[y], *vb = aa_v[y + 1];
		unsigned int bits[AA_IN_W / 32];
		if (!aa_bits(h, bits)) continue;
		for (x = aa_next(bits, 0, 0); x < AA_IN_W; x = aa_next(bits, x, 0)) {
			const int from = x;
			x = aa_next(bits, x, 0xffffffffu);
			const int to = x - 1;
			if (to < AA_HALO_X || from >= AA_HALO_X + AA_TILE_W) continue;
			const int left = va[from] - vb[from], right = va[to + 1] - vb[to + 1];
			if (left == 0 && right == 0) continue;
			i = from < AA_HALO_X ? AA_HALO_X : from;
			for (; i <= to && i < AA_HALO_X + AA_TILE_W; ++i) {
				int dl = i - from, dr = to - i, cl = left, cr = right;
				if (dl >= AA_HALO_X) { dl = AA_HALO_X; cl = 0; }
				if (dr >= AA_HALO_X) { dr = AA_HALO_X; cr = 0; }
				const aa_u8 *area = aa_area[dl + dr + 1];
				if (dl <= dr && cl) aa_blend(cl > 0 ? y : y + 1, i, cl > 0 ? y + 1 : y, i, area[dl]);
				if (dr <= dl && cr) aa_blend(cr > 0 ? y : y + 1, i, cr > 0 ? y + 1 : y, i, area[dr]);
			}
		}
	}

	/* Runs along columns: how many edges in a row there are above and below. */
	{
		const aa_v16 reach = aa_splat(AA_REACH_Y + 1), one = aa_splat(1);
		aa_v16 count[AA_IN_W / 16];
		memset(count, 0, sizeof(count));
		for (y = 0; y < AA_HALO_Y + AA_TILE_H; ++y) {
			const aa_v16 *v = (const aa_v16 *)aa_v[y];
			for (x = 0; x < AA_IN_W / 16; ++x) {
				aa_v16 c = count[x] + ((aa_v16)(count[x] < reach) & one);
				count[x] = c & (aa_v16)(v[x] > aa_splat(0));
			}
			if (y >= AA_HALO_Y) memcpy(aa_up[y - AA_HALO_Y], count, AA_IN_W);
		}
		memset(count, 0, sizeof(count));
		for (y = AA_IN_H - 1; y >= AA_HALO_Y; --y) {
			const aa_v16 *v = (const aa_v16 *)aa_v[y];
			for (x = 0; x < AA_IN_W / 16; ++x) {
				aa_v16 c = count[x] + ((aa_v16)(count[x] < reach) & one);
				count[x] = c & (aa_v16)(v[x] > aa_splat(0));
			}
			if (y < AA_HALO_Y + AA_TILE_H) memcpy(aa_rowdown[y - AA_HALO_Y], count, AA_IN_W);
		}
	}
	for (y = AA_HALO_Y; y < AA_HALO_Y + AA_TILE_H; ++y) {
		const aa_u8 *v = aa_v[y], *ups = aa_up[y - AA_HALO_Y], *downs = aa_rowdown[y - AA_HALO_Y];
		unsigned int bits[AA_IN_W / 32];
		if (!aa_bits(v, bits)) continue;
		for (x = aa_next(bits, AA_HALO_X, 0); x <= AA_HALO_X + AA_TILE_W; x = aa_next(bits, x + 1, 0)) {
			int du = ups[x] - 1, dd = downs[x] - 1, cu = 0, cd = 0;
			if (du < AA_REACH_Y) cu = aa_h[y - du - 1][x - 1] - aa_h[y - du - 1][x];
			if (dd < AA_REACH_Y) cd = aa_h[y + dd][x - 1] - aa_h[y + dd][x];
			const aa_u8 *area = aa_area[du + dd + 1];
			if (du <= dd && cu) aa_blend(y, cu > 0 ? x - 1 : x, y, cu > 0 ? x : x - 1, area[du]);
			if (dd <= du && cd) aa_blend(y, cd > 0 ? x - 1 : x, y, cd > 0 ? x : x - 1, area[dd]);
		}
	}
}
