/* Corner shading and glow, worked out next to the anti-aliasing of a tile.
 * Shared by the SPU job and the PC test, like aa_core.h, whose working memory
 * it borrows: call fx_shade and fx_glow before aa_tile, and fx_mix after it.
 *
 * Corner shading reads the scene's depth at half the size. One over the
 * distance is linear across a flat surface on the screen, so where the middle
 * of two opposite points is nearer than the point between them, there is a
 * corner.
 * Glow: the bright parts of the picture at an eighth of the size, spread by a
 * narrow and a wide curve. */
#ifndef FX_CORE_H
#define FX_CORE_H
#include <math.h>

typedef float fx_vf __attribute__((vector_size(16)));
typedef int fx_vi __attribute__((vector_size(16)));
typedef unsigned int fx_vu __attribute__((vector_size(16)));
typedef unsigned short fx_vh __attribute__((vector_size(16)));

static inline fx_vf fx_splat(float a) { fx_vf v = { a, a, a, a }; return v; }
#ifdef __SPU__
static inline fx_vf fx_float(fx_vu a) { return (fx_vf)spu_convtf((vec_uint4)a, 0); }
static inline fx_vu fx_int(fx_vf a) { return (fx_vu)spu_convtu((vec_float4)a, 0); }
static inline fx_vf fx_rsqrt(fx_vf a)
{
	const fx_vf e = (fx_vf)spu_rsqrte((vec_float4)a);
	return e + e * (fx_splat(0.5f) - fx_splat(0.5f) * a * e * e);
}
/* The compiler would do a > b one by one. */
static inline fx_vi fx_more(fx_vf a, fx_vf b) { return (fx_vi)spu_cmpgt((vec_float4)a, (vec_float4)b); }
static inline fx_vf fx_choose(fx_vi m, fx_vf a, fx_vf b) { return (fx_vf)spu_sel((vec_float4)b, (vec_float4)a, (vec_uint4)m); }
/* Four floats from p + step; p is aligned, step is in bytes. */
static const vec_uchar16 fx_turn[4] = {
	{ 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 },
	{ 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19 },
	{ 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23 },
	{ 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27 } };
static inline fx_vf fx_near(const float *p, int step)
{
	const qword base = si_from_ptr((void *)p), at = si_from_int(step);
	return (fx_vf)si_shufb(si_lqx(base, at), si_lqx(base, si_ai(at, 12)),
		si_lqx(si_from_ptr((void *)fx_turn), si_shli(si_andi(at, 12), 2)));
}
#else
static inline fx_vf fx_float(fx_vu a) { fx_vf r = { a[0], a[1], a[2], a[3] }; return r; }
static inline fx_vu fx_int(fx_vf a) { fx_vu r = { (unsigned)a[0], (unsigned)a[1], (unsigned)a[2], (unsigned)a[3] }; return r; }
static inline fx_vf fx_rsqrt(fx_vf a) { fx_vf r = { 1 / sqrtf(a[0]), 1 / sqrtf(a[1]), 1 / sqrtf(a[2]), 1 / sqrtf(a[3]) }; return r; }
static inline fx_vi fx_more(fx_vf a, fx_vf b) { return (fx_vi)(a > b); }
static inline fx_vf fx_choose(fx_vi m, fx_vf a, fx_vf b) { return (fx_vf)(((fx_vi)a & m) | ((fx_vi)b & ~m)); }
static inline fx_vf fx_near(const float *p, int step) { fx_vf r; memcpy(&r, (const char *)p + step, 16); return r; }
#endif
static inline fx_vf fx_min(fx_vf a, fx_vf b) { return fx_choose(fx_more(b, a), a, b); }
static inline fx_vf fx_max(fx_vf a, fx_vf b) { return fx_choose(fx_more(a, b), a, b); }

/* Shuffles that widen (16 picks a zero) and narrow. */
#ifdef __SPU__
#define FX_2(a) 16, a
#define FX_24(a, b) 16, 16, a, b
#define FX_4(a) 16, 16, 16, a
#define FX_LOW(a) (a) + 3
#else
#define FX_2(a) a, 16
#define FX_24(a, b) a, b, 16, 16
#define FX_4(a) a, 16, 16, 16
#define FX_LOW(a) a
#endif

/* ---- corner shading ---- */
#define FX_W (AA_TILE_W / 2)
#define FX_H (AA_TILE_H / 2)
#define FX_HALO 32
#define FX_REACH 28
#define FX_IN_W (FX_W + 2 * FX_HALO)	/* 128 */
#define FX_IN_H (FX_H + 2 * FX_HALO)	/* 88 */
#define FX_PAIRS 6

/* Depth as the GPU left it (24 bits and 8 of something else), then 1 / m. */
#define fx_depth ((float (*)[FX_IN_W])(void *)aa_work)
/* Rows -3..26 and columns -4..67 of the tile, then the tile at full size. */
#define fx_ao ((float (*)[FX_W + 8])(void *)aa_v)
static float fx_open[FX_H + 2][FX_W + 8] __attribute__((aligned(16)));
static int fx_offset[FX_REACH / 2 + 1][4][FX_PAIRS];	/* bytes; for every second reach */
static fx_vf fx_curve[24];	/* and a zero */
static fx_vf fx_one_by[FX_REACH + 1];

static void fx_init(void)
{
	static const float part[FX_PAIRS] = { 1.0f, 0.4f, 0.7f, 0.25f, 0.85f, 0.55f };
	int r, p, k;
	float sum = 0, curve[23];
	for (r = 1; r <= FX_REACH; ++r) fx_one_by[r] = fx_splat(1.0f / r);
	for (r = 0; r <= FX_REACH; r += 2)
		for (p = 0; p < 4; ++p)
			for (k = 0; k < FX_PAIRS; ++k) {
				const float a = (k * 30 + p * 7.5f) * 0.0174532925f, l = r * part[k] < 1 ? 1 : r * part[k];
				fx_offset[r / 2][p][k] = 4 * ((int)floorf(sinf(a) * l + 0.5f) * FX_IN_W + (int)floorf(cosf(a) * l + 0.5f));
			}
	for (k = 0; k < 23; ++k) {
		const float d = (float)(k - 11);
		curve[k] = 0.65f * expf(-d * d / (2 * 1.4f * 1.4f)) / 1.4f + 0.35f * expf(-d * d / (2 * 4.2f * 4.2f)) / 4.2f;
		sum += curve[k];
	}
	for (k = 0; k < 23; ++k) fx_curve[k] = fx_splat(curve[k] / sum);
}

/* fx_depth is filled for columns x0..x1-1 and rows y0..y1-1. */
static void fx_shade(int x0, int x1, int y0, int y1, const aa_frame_t *f)
{
	const fx_vf scale = fx_splat(f->depth_scale), bias = fx_splat(f->depth_bias), least = fx_splat(0.001f);
	const fx_vf zero = fx_splat(0), one = fx_splat(1), two = fx_splat(2), half = fx_splat(0.5f);
	const fx_vu eight = { 8, 8, 8, 8 };
	int x, y, k;

	for (y = y0; y < y1; ++y) {
		fx_vf *row = (fx_vf *)fx_depth[y];
		for (x = 0; x < FX_IN_W / 4; x += 4) {
#define FX_DEPTH(i) fx_vf d##i = fx_max(fx_float((fx_vu)row[x + i] >> eight) * scale + bias, least);
			FX_DEPTH(0) FX_DEPTH(1) FX_DEPTH(2) FX_DEPTH(3)
			row[x] = d0; row[x + 1] = d1; row[x + 2] = d2; row[x + 3] = d3;
		}
		for (x = 0; x < x0; ++x) fx_depth[y][x] = fx_depth[y][x0];
		for (x = x1; x < FX_IN_W; ++x) fx_depth[y][x] = fx_depth[y][x1 - 1];
	}
	for (y = 0; y < y0; ++y) memcpy(fx_depth[y], fx_depth[y0], FX_IN_W * 4);
	for (y = y1; y < FX_IN_H; ++y) memcpy(fx_depth[y], fx_depth[y1 - 1], FX_IN_W * 4);

	const fx_vf focal = fx_splat(f->focal), strength = fx_splat(f->shade / FX_PAIRS);
	const fx_vf fade = fx_splat(f->fade_scale), fadebias = fx_splat(f->fade_bias);
	const fx_vf three = fx_splat(3), start = fx_splat(0.08f), stop = fx_splat(1.6f);
	const float radius = f->radius;
	for (y = 0; y < FX_H + 6; ++y)
		for (x = 0; x < FX_W + 8; x += 4) {
			const float *at = &fx_depth[y + FX_HALO - 3][x + FX_HALO - 4];
			const fx_vf near = *(const fx_vf *)(const void *)at;
			float reach = radius * at[1];
			int r = reach > FX_REACH ? FX_REACH : (int)reach;
			if (r < 2) r = 2;
			if (x & 4) r -= r >> 3;
			r &= ~1;
			const int *offset = fx_offset[r / 2][y & 3];
			/* The slope of the surface, from the flatter side. */
			fx_vf a = fx_near(at, 4) - near, b = near - fx_near(at, -4);
			const fx_vf dx = fx_choose(fx_more(b * b, a * a), a, b) * focal;
			a = *(const fx_vf *)(const void *)(at + FX_IN_W) - near;
			b = near - *(const fx_vf *)(const void *)(at - FX_IN_W);
			const fx_vf dy = fx_choose(fx_more(b * b, a * a), a, b) * focal;
			const fx_vf square = near * near, away = fx_rsqrt(square);
			/* Bends in sizes of the radius, measured away from the surface:
			 * radius in metres = r / (focal * near). */
			const fx_vf size = fx_rsqrt(dx * dx + dy * dy + square) * focal * fx_one_by[r];
			/* From nothing, up for a deeper corner, and down again: far more
			 * means something in front instead. */
#define FX_PAIR(k) const int o##k = offset[k]; \
			const fx_vf b##k = ((fx_near(at, o##k) + fx_near(at, -o##k)) * half - near) * size; \
			const fx_vf t##k = fx_max(fx_min(b##k * three - start, stop - b##k * two), zero);
			FX_PAIR(0) FX_PAIR(1) FX_PAIR(2) FX_PAIR(3) FX_PAIR(4) FX_PAIR(5)
			const fx_vf sum = t0 + t1 + (t2 + t3) + (t4 + t5);
			*(fx_vf *)(void *)&fx_ao[y][x] = sum * strength * fx_min(fx_max(away * fade + fadebias, zero), one);
		}
	/* Smooth over 4 x 5: the pattern has four rows. */
	for (y = 0; y < FX_H + 2; ++y) {
		fx_vf line[FX_W / 4 + 2];
		const float *flat = (const float *)line;
		for (x = 0; x < FX_W / 4 + 2; ++x) {
			const fx_vf *in = (const fx_vf *)fx_ao[y] + x;
			const int step = (FX_W + 8) / 4;
			line[x] = in[0] * half + in[step] + in[2 * step] + in[3 * step] + in[4 * step] * half;
		}
		for (x = 4; x < FX_W + 4; x += 4)
			*(fx_vf *)(void *)&fx_open[y][x] = (fx_near(flat + x, -8) + fx_near(flat + x, -4) + line[x / 4] +
				fx_near(flat + x, 4) + fx_near(flat + x, 8)) * fx_splat(0.05f);
		fx_open[y][3] = (flat[1] + flat[2] + flat[3] + flat[4] + flat[5]) * 0.05f;
		fx_open[y][FX_W + 4] = (flat[FX_W + 2] + flat[FX_W + 3] + flat[FX_W + 4] + flat[FX_W + 5] + flat[FX_W + 6]) * 0.05f;
	}
}

/* ---- glow ---- */
#define FX_GLOW_W (AA_TILE_W / 8 + 2)		/* with one more on every side */
#define FX_GLOW_H (AA_TILE_H / 8 + 2)
#define FX_GLOW_IN_W (FX_GLOW_W + 22)	/* 40 */
#define FX_GLOW_IN_H (FX_GLOW_H + 22)	/* 30 */
static fx_vf fx_light[FX_GLOW_H][FX_GLOW_W];
/* What is read around a tile: four numbers for each block, 0 X R G B. */
#define fx_glow_in ((unsigned short (*)[FX_GLOW_IN_W][4])(void *)aa_work)

/* Eight rows of w pixels -> w / 8 blocks. */
static void fx_bright(const aa_u8 *rows, int pitch, int w, int threshold, unsigned short *out)
{
	static const aa_v16 first = { FX_2(0), FX_2(1), FX_2(2), FX_2(3), FX_2(4), FX_2(5), FX_2(6), FX_2(7) };
	static const aa_v16 second = { FX_2(8), FX_2(9), FX_2(10), FX_2(11), FX_2(12), FX_2(13), FX_2(14), FX_2(15) };
	const aa_v16 none = aa_splat(0), limit = aa_splat((aa_u8)threshold);
	int x, y, i, c;
	for (x = 0; x < w; x += 16, out += 8) {
		fx_vh colour[2], most[2], over[2];
		memset(colour, 0, sizeof(colour)); memset(most, 0, sizeof(most)); memset(over, 0, sizeof(over));
		for (y = 0; y < 8; ++y) {
			const aa_v16 *d = (const aa_v16 *)(const void *)(rows + y * pitch + x * 4);
			const aa_v16 m = aa_max16(d[0], d[1], d[2], d[3]);
			const aa_v16 o = (m - limit) & (aa_v16)(m > limit);
			for (i = 0; i < 4; ++i)
				colour[i >> 1] += (fx_vh)__builtin_shuffle(d[i], none, first) + (fx_vh)__builtin_shuffle(d[i], none, second);
			most[0] += (fx_vh)__builtin_shuffle(m, none, first); most[1] += (fx_vh)__builtin_shuffle(m, none, second);
			over[0] += (fx_vh)__builtin_shuffle(o, none, first); over[1] += (fx_vh)__builtin_shuffle(o, none, second);
		}
		for (i = 0; i < 2; ++i) {
			const unsigned short *p = (const unsigned short *)&colour[i], *pm = (const unsigned short *)&most[i], *po = (const unsigned short *)&over[i];
			int m = 1, o = 0;
			for (c = 0; c < 8; ++c) { m += pm[c]; o += po[c]; }
			const float part = o ? (float)o / m : 0;
			for (c = 0; c < 4; ++c) out[i * 4 + c] = o ? (unsigned short)((p[c] + p[c + 4]) * part) : 0;
		}
	}
}

/* fx_glow_in is filled, with zeros outside of the picture. */
static int fx_glow(const aa_frame_t *f)
{
	static const aa_v16 low = { FX_24(0, 1), FX_24(2, 3), FX_24(4, 5), FX_24(6, 7) };
	static const aa_v16 high = { FX_24(8, 9), FX_24(10, 11), FX_24(12, 13), FX_24(14, 15) };
	fx_vf (*wide)[FX_GLOW_W] = (fx_vf (*)[FX_GLOW_W])(void *)aa_h;
	memset(wide[FX_GLOW_IN_H], 0, sizeof(wide[0]));	/* for the curve's zero */
	fx_vf line[FX_GLOW_IN_W + 1];
	line[FX_GLOW_IN_W] = fx_splat(0);
	int x, y, k, some = 0;
	for (y = 0; y < FX_GLOW_IN_H; ++y) {
		const aa_v16 *in = (const aa_v16 *)(const void *)fx_glow_in[y];
		aa_v16 any = aa_splat(0);
		for (x = 0; x < FX_GLOW_IN_W / 2; ++x) any |= in[x];
		if (!aa_any((const aa_u8 *)&any)) { memset(wide[y], 0, sizeof(wide[y])); continue; }
		some = 1;
		for (x = 0; x < FX_GLOW_IN_W / 2; ++x) {
			line[x * 2] = fx_float((fx_vu)__builtin_shuffle(in[x], aa_splat(0), low));
			line[x * 2 + 1] = fx_float((fx_vu)__builtin_shuffle(in[x], aa_splat(0), high));
		}
		for (x = 0; x < FX_GLOW_W; ++x) {
			fx_vf a = fx_splat(0), b = a, c = a, d = a;
			for (k = 0; k < 24; k += 4) {
				a += line[x + k] * fx_curve[k];
				b += line[x + k + 1] * fx_curve[k + 1];
				c += line[x + k + 2] * fx_curve[k + 2];
				d += line[x + k + 3] * fx_curve[k + 3];
			}
			wide[y][x] = a + b + (c + d);
		}
	}
	if (!some) return 0;
	const fx_vf amount = fx_splat(f->glow / 64.0f);
	for (y = 0; y < FX_GLOW_H; ++y)
		for (x = 0; x < FX_GLOW_W; ++x) {
			fx_vf a = fx_splat(0), b = a, c = a, d = a;
			const fx_vf *in = &wide[y][x];
			for (k = 0; k < 24; k += 4, in += 4 * FX_GLOW_W) {
				a += in[0] * fx_curve[k];
				b += in[FX_GLOW_W] * fx_curve[k + 1];
				c += in[2 * FX_GLOW_W] * fx_curve[k + 2];
				d += in[3 * FX_GLOW_W] * fx_curve[k + 3];
			}
			fx_light[y][x] = fx_min((a + b + (c + d)) * amount, fx_splat(255));
		}
	return 1;
}

/* aa_out takes both. Bright pixels are neither darkened nor lit further. */
static void fx_mix(int shade, int glow)
{
#define FX_ALL(a) { a, a, a, a }
	static const fx_vf grain[4][4] = {
		{ FX_ALL(0.03f), FX_ALL(0.53f), FX_ALL(0.16f), FX_ALL(0.66f) },
		{ FX_ALL(0.78f), FX_ALL(0.28f), FX_ALL(0.91f), FX_ALL(0.41f) },
		{ FX_ALL(0.22f), FX_ALL(0.72f), FX_ALL(0.09f), FX_ALL(0.59f) },
		{ FX_ALL(0.97f), FX_ALL(0.47f), FX_ALL(0.84f), FX_ALL(0.34f) } };
	const fx_vf early = fx_splat(0.5f), late = fx_splat(4.5f);
	const fx_vf one = fx_splat(1), per = fx_splat(1 / 255.0f), eighth = fx_splat(0.125f), two = fx_splat(2), three = fx_splat(3);
	const aa_v16 none = aa_splat(0);
	int x, y;
	if (!shade && !glow) return;
	for (y = 0; y < AA_TILE_H; ++y) {
		float dark[AA_TILE_W] __attribute__((aligned(16)));
		fx_vf light[FX_GLOW_W];
		if (shade) {
			const int r = (y + 1) >> 1;	/* rows r and r + 1 of fx_open, whose first is -1 */
			const fx_vf w = y & 1 ? fx_splat(0.25f) : fx_splat(0.75f), u = one - w;
			const fx_vf much = fx_splat(0.75f), little = fx_splat(0.25f);
			const fx_vf *a = (const fx_vf *)(const void *)fx_open[r], *b = (const fx_vf *)(const void *)fx_open[r + 1];
			static const fx_vi prev = { 3, 4, 5, 6 }, next = { 1, 2, 3, 4 }, left = { 0, 4, 1, 5 }, right = { 2, 6, 3, 7 };
			fx_vf *to = (fx_vf *)(void *)dark;
			fx_vf before = a[0] * u + b[0] * w, now = a[1] * u + b[1] * w;
			for (x = 0; x < FX_W / 4; ++x) {
				const fx_vf after = a[x + 2] * u + b[x + 2] * w;
				const fx_vf even = now * much + __builtin_shuffle(before, now, prev) * little;
				const fx_vf odd = now * much + __builtin_shuffle(now, after, next) * little;
				*to++ = __builtin_shuffle(even, odd, left);
				*to++ = __builtin_shuffle(even, odd, right);
				before = now; now = after;
			}
		} else memset(dark, 0, sizeof(dark));
		if (glow) {
			const int r = (y + 4) >> 3;
			const fx_vf w = fx_splat((((y + 4) & 7) + 0.5f) * 0.125f);
			for (x = 0; x < FX_GLOW_W; ++x) light[x] = fx_light[r][x] * (one - w) + fx_light[r + 1][x] * w;
		} else memset(light, 0, sizeof(light));
		aa_v16 *row = (aa_v16 *)(void *)aa_out[y];
		for (x = 0; x < AA_TILE_W; x += 4) {
			const int b = (x + 4) >> 3;
			const fx_vf step = (light[b + 1] - light[b]) * eighth;
			const fx_vf add = light[b] + step * (x & 4 ? early : late);
			static const aa_v16 open0 = { FX_4(0), FX_4(1), FX_4(2), FX_4(3) }, open1 = { FX_4(4), FX_4(5), FX_4(6), FX_4(7) },
				open2 = { FX_4(8), FX_4(9), FX_4(10), FX_4(11) }, open3 = { FX_4(12), FX_4(13), FX_4(14), FX_4(15) };
			static const fx_vi all0 = FX_ALL(0), all1 = FX_ALL(1), all2 = FX_ALL(2), all3 = FX_ALL(3);
			const aa_v16 pixels = row[x / 4];
			const fx_vf shades = *(const fx_vf *)(const void *)&dark[x];
			const fx_vf add0 = add, add1 = add + step, add2 = add + step * two, add3 = add + step * three;
#define FX_PIXEL(i) const fx_vf c##i = fx_float((fx_vu)__builtin_shuffle(pixels, none, open##i)); \
			const fx_vu p##i = fx_int(c##i + grain[y & 3][i] + (add##i - c##i * __builtin_shuffle(shades, all##i)) * (one - c##i * per));
			FX_PIXEL(0) FX_PIXEL(1) FX_PIXEL(2) FX_PIXEL(3)
			static const aa_v16 pair = { FX_LOW(0), FX_LOW(4), FX_LOW(8), FX_LOW(12), FX_LOW(16), FX_LOW(20), FX_LOW(24), FX_LOW(28), FX_LOW(0), FX_LOW(4), FX_LOW(8), FX_LOW(12), FX_LOW(16), FX_LOW(20), FX_LOW(24), FX_LOW(28) };
			static const aa_v16 join = { 0, 1, 2, 3, 4, 5, 6, 7, 16, 17, 18, 19, 20, 21, 22, 23 };
			row[x / 4] = __builtin_shuffle(
				__builtin_shuffle((aa_v16)p0, (aa_v16)p1, pair),
				__builtin_shuffle((aa_v16)p2, (aa_v16)p3, pair), join);
		}
	}
}
#endif
