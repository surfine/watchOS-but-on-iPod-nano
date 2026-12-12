/* ng_blit.c - user-space side of the N31Blit service; see ng_blit.h and n31_blit_abi.h. */
#include "ng_blit.h"

#define RTLD_DEFAULT ((void *)-2)
extern void *dlsym(void *, const char *);

typedef int (*connect_call_t)(unsigned, uint32_t, const uint64_t *, uint32_t, const void *, unsigned long,
                              uint64_t *, uint32_t *, void *, unsigned long *);
typedef int (*map_memory_t)(unsigned, uint32_t, unsigned, unsigned long *, unsigned long *, uint32_t);

static unsigned g_conn;
ngb_stats ngb_st;
int ngb_verify;
static connect_call_t g_call;
static map_memory_t g_map;

int ngb_open(void)
{
	if (g_conn) return 1;
	unsigned (*matching)(const char *) = (unsigned (*)(const char *))dlsym(RTLD_DEFAULT, "IOServiceMatching");
	unsigned (*getsvc)(unsigned, unsigned) = (unsigned (*)(unsigned, unsigned))dlsym(RTLD_DEFAULT, "IOServiceGetMatchingService");
	int (*svcopen)(unsigned, unsigned, unsigned, unsigned *) =
		(int (*)(unsigned, unsigned, unsigned, unsigned *))dlsym(RTLD_DEFAULT, "IOServiceOpen");
	unsigned *self_port = (unsigned *)dlsym(RTLD_DEFAULT, "mach_task_self_");
	g_call = (connect_call_t)dlsym(RTLD_DEFAULT, "IOConnectCallMethod");
	g_map = (map_memory_t)dlsym(RTLD_DEFAULT, "IOConnectMapMemory");
	if (!matching || !getsvc || !svcopen || !self_port || !g_call || !g_map) return 0;
	unsigned dict = matching("N31Blit");
	unsigned svc = dict ? getsvc(0, dict) : 0;   /* consumes dict */
	unsigned conn = 0;
	if (!svc || svcopen(svc, *self_port, 0, &conn) != 0 || !conn) return 0;
	g_conn = conn;
	return 1;
}

uint32_t *ngb_alloc(uint32_t w, uint32_t h, uint32_t *handle)
{
	if (!ngb_open()) { ngb_st.last_step = 1; return 0; }
	uint64_t in[2] = { w, h }, out[2] = { 0, 0 };
	uint32_t nout = 2;
	int kr = g_call(g_conn, N31_BLIT_SEL_ALLOC, in, 2, 0, 0, out, &nout, 0, 0);
	if (kr != 0 || nout < 2) { ngb_st.last_kr = kr; ngb_st.last_step = 2; return 0; }
	unsigned *self_port = (unsigned *)dlsym(RTLD_DEFAULT, "mach_task_self_");
	unsigned long addr = 0, size = 0;
	kr = g_map(g_conn, (uint32_t)out[0], *self_port, &addr, &size, 1u /* kIOMapAnywhere */);
	if (kr != 0 || !addr) { ngb_st.last_kr = kr; ngb_st.last_step = 3; return 0; }
	*handle = (uint32_t)out[0];
	return (uint32_t *)addr;
}

/* ------------------------------------------------- ngl_hw: drawables and clears */

static struct { void *base; uint32_t handle, w, h; } g_tab[N31_BLIT_MAX_BUFS];

void *ngb_hw_alloc(int w, int h)
{
	if (w <= 0 || h <= 0 || w > (int)N31_BLIT_MAX_DIM || h > (int)N31_BLIT_MAX_DIM) return 0;
	unsigned k = 0;
	while (k < N31_BLIT_MAX_BUFS && g_tab[k].base) k++;
	if (k == N31_BLIT_MAX_BUFS) { ngb_st.afail++; return 0; }
	uint32_t hd = 0;
	uint32_t *p = ngb_alloc((uint32_t)w, (uint32_t)h, &hd);
	if (!p) { ngb_st.afail++; return 0; }
	ngb_st.aok++;
	g_tab[k].base = p; g_tab[k].handle = hd; g_tab[k].w = (uint32_t)w; g_tab[k].h = (uint32_t)h;
	return p;
}

void ngb_hw_release(void *base)
{
	for (unsigned k = 0; k < N31_BLIT_MAX_BUFS; k++) {
		if (g_tab[k].base != base || !base) continue;
		int (*unmap)(unsigned, uint32_t, unsigned, unsigned long) =
			(int (*)(unsigned, uint32_t, unsigned, unsigned long))dlsym(RTLD_DEFAULT, "IOConnectUnmapMemory");
		unsigned *self_port = (unsigned *)dlsym(RTLD_DEFAULT, "mach_task_self_");
		if (unmap && self_port) unmap(g_conn, g_tab[k].handle, *self_port, (unsigned long)base);
		uint64_t in = g_tab[k].handle; uint32_t nout = 0;
		g_call(g_conn, N31_BLIT_SEL_FREE, &in, 1, 0, 0, 0, &nout, 0, 0);
		g_tab[k].base = 0;
		return;
	}
}

int ngb_hw_fill(void *base, int w, int h, int x0, int y0, int x1, int y1, uint32_t px)
{
	for (unsigned k = 0; k < N31_BLIT_MAX_BUFS; k++) {
		if (g_tab[k].base != base || !base) continue;
		if ((uint32_t)w != g_tab[k].w || (uint32_t)h != g_tab[k].h || x0 < 0 || y0 < 0 || x1 > w || y1 > h || x0 >= x1 || y0 >= y1)
			{ ngb_st.fgeom++; return 0; }
		n31_blit_op op = { N31_BLIT_FILL, 0, 0, 0, g_tab[k].handle, (uint32_t)x0, (uint32_t)y0,
		                   (uint32_t)(x1 - x0), (uint32_t)(y1 - y0), px };
		if (ngb_submit(&op, 1) == 1) {
			ngb_st.fok++;
			if (ngb_verify) {   /* buffers are tightly packed (the renderbuffer stride is w * 4) */
				const uint32_t *row = (const uint32_t *)base + (unsigned long)y0 * (unsigned long)w;
				for (int y = y0; y < y1; y++, row += w)
					for (int x = x0; x < x1; x++) { ngb_st.vpx++; if (row[x] != px) ngb_st.vbad++; }
			}
			return 1;
		}
		ngb_st.fsubmit++;
		return 0;
	}
	ngb_st.fnotours++;
	return 0;
}

int ngb_submit(const n31_blit_op *ops, uint32_t n)
{
	if (!g_conn || !n || n > N31_BLIT_MAX_OPS) return -1;
	uint64_t out = 0; uint32_t nout = 1;
	int kr = g_call(g_conn, N31_BLIT_SEL_SUBMIT, 0, 0, ops, n * sizeof(n31_blit_op), &out, &nout, 0, 0);
	return kr == 0 ? (int)out : -1;
}

/* ---------------------------------------------------------------- self test */

static void (*t_log)(const char *);
static char t_line[160];
static int t_n;
static void t_s(const char *s) { while (*s && t_n < (int)sizeof t_line - 1) t_line[t_n++] = *s++; }
static void t_u(unsigned long v) { char d[12]; int m = 0; do { d[m++] = (char)('0' + v % 10); v /= 10; } while (v); while (m) t_line[t_n < (int)sizeof t_line - 1 ? t_n++ : t_n] = d[--m]; }
static void t_x(uint32_t v) { t_s("0x"); for (int i = 28; i >= 0; i -= 4) { char c = "0123456789abcdef"[(v >> i) & 15]; t_line[t_n < (int)sizeof t_line - 1 ? t_n++ : t_n] = c; } }
static void t_end(void) { t_line[t_n] = 0; t_log(t_line); t_n = 0; }

static uint32_t t_seed;
static uint32_t t_rand(void) { t_seed = t_seed * 1103515245u + 12345u; return t_seed ^ (t_seed >> 15); }
static uint32_t t_premul(uint32_t p)
{
	uint32_t a = p >> 24, out = a << 24;
	for (int sh = 0; sh < 24; sh += 8) out |= ((((p >> sh) & 0xffu) * a + 127u) / 255u) << sh;
	return out;
}
static uint32_t t_over(uint32_t S, uint32_t D)
{
	uint32_t sa = S >> 24, out = 0;
	for (int sh = 0; sh < 32; sh += 8) {
		uint32_t v = (((S >> sh) & 0xffu) * 255u + ((D >> sh) & 0xffu) * (255u - sa) + 127u) / 255u;
		out |= (v > 255u ? 255u : v) << sh;
	}
	return out;
}

#define TW 240u
#define TH 432u
static uint32_t t_ref[TW * TH];

static int t_cmp(const char *what, const uint32_t *got)
{
	uint32_t bad = 0, first = 0;
	for (uint32_t i = 0; i < TW * TH; i++) if (got[i] != t_ref[i] && bad++ == 0) first = i;
	t_s("[NGB] user "); t_s(what);
	if (bad) { t_s(" FAIL "); t_u(bad); t_s(" px; first ("); t_u(first % TW); t_s(","); t_u(first / TW);
	           t_s(") got "); t_x(got[first]); t_s(" want "); t_x(t_ref[first]); }
	else { t_s(" ok, "); t_u(TW * TH); t_s(" px bit-exact"); }
	t_end();
	return !bad;
}

void ngb_selftest(void (*log)(const char *))
{
	t_log = log;
	if (!ngb_open()) { t_s("[NGB] N31Blit service not available"); t_end(); return; }
	uint32_t hs = 0, hd = 0;
	uint32_t *s = ngb_alloc(TW, TH, &hs), *d = ngb_alloc(TW, TH, &hd);
	if (!s || !d) { t_s("[NGB] alloc failed"); t_end(); return; }
	t_s("[NGB] two 240x432 buffers mapped, handles "); t_u(hs); t_s(" "); t_u(hd); t_end();
	int pass = 1;
	t_seed = 0x5eed;

	/* 1. full-screen fill then an inner fill, one submit */
	for (uint32_t i = 0; i < TW * TH; i++) d[i] = t_rand();
	for (uint32_t i = 0; i < TW * TH; i++) t_ref[i] = 0xff102030u;
	for (uint32_t y = 100; y < 160; y++) for (uint32_t x = 17; x < 217; x++) t_ref[y * TW + x] = 0x80ff8000u;
	n31_blit_op f[2] = { { N31_BLIT_FILL, 0, 0, 0, hd, 0, 0, TW, TH, 0xff102030u },
	                     { N31_BLIT_FILL, 0, 0, 0, hd, 17, 100, 200, 60, 0x80ff8000u } };
	pass &= ngb_submit(f, 2) == 2;
	pass &= t_cmp("fill", d);

	/* 2. copy a rectangle between buffers, with offsets */
	for (uint32_t i = 0; i < TW * TH; i++) { s[i] = t_rand(); d[i] = t_ref[i] = t_rand(); }
	for (uint32_t y = 0; y < 90; y++) for (uint32_t x = 0; x < 150; x++) t_ref[(y + 300) * TW + x + 80] = s[(y + 5) * TW + x + 3];
	n31_blit_op c = { N31_BLIT_COPY, hs, 3, 5, hd, 80, 300, 150, 90, 0 };
	pass &= ngb_submit(&c, 1) == 1;
	pass &= t_cmp("copy", d);

	/* 3. premultiplied over, whole buffer, alphas 0, 255 and random */
	for (uint32_t i = 0; i < TW * TH; i++) {
		uint32_t p = t_rand();
		if ((i & 7u) == 0) p &= 0x00ffffffu;
		if ((i & 7u) == 1) p |= 0xff000000u;
		s[i] = t_premul(p); d[i] = t_rand(); t_ref[i] = t_over(s[i], d[i]);
	}
	n31_blit_op o = { N31_BLIT_OVER, hs, 0, 0, hd, 0, 0, TW, TH, 0 };
	pass &= ngb_submit(&o, 1) == 1;
	pass &= t_cmp("over", d);

	/* 4. the kernel must refuse a rectangle outside the buffer */
	n31_blit_op bad = { N31_BLIT_FILL, 0, 0, 0, hd, 200, 0, 41, 1, 0 };
	int r = ngb_submit(&bad, 1);
	t_s("[NGB] user out-of-bounds rect "); t_s(r < 0 ? "refused (ok)" : "ACCEPTED (FAIL)"); t_end();
	pass &= r < 0;

	t_s("[NGB] user selftest "); t_s(pass ? "PASS" : "FAIL"); t_end();
}
