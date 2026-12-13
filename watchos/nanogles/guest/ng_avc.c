/*
 * ng_avc.c - an 'avc1' VideoToolbox decoder that decodes on the N31Avc service (the H.264
 * engine, n31_avc_abi.h). watchOS 2.2.2 ships only the Apple Watch's hardware decoder
 * (H264H6, AppleVXD390), which does not register without its hardware, so VTDecompression
 * sessions for avc1 fail with -12906 and the Motion and Time-Lapse faces stay black.
 *
 * The decoder object follows the layout of the stock H264H6.videodecoder in this cache:
 * CMDerivedObjectCreate(alloc, &{NULL, &BaseClass, &VideoDecoderClass}, VTVideoDecoderGetClassID(), &obj),
 * BaseClass {version 1, storage size, equal, invalidate, finalize, copyDebugDescription,
 * copyProperty, setProperty, notificationBarrier}, VideoDecoderClass {version 1, StartSession,
 * DecodeFrame, CopySupportedPropertyDictionary, SetProperties, CopySerializableProperties,
 * CanAcceptFormatDescription, FinishDelayedFrames}, registered with VTRegisterVideoDecoder.
 *
 * Every sample is one engine call; the picture comes back as NV12 and is emitted at once, in
 * decode order, for the sample's own frame token (the display layer orders by PTS).
 */
#include <stdint.h>
#include "n31_avc_abi.h"

#define RTLD_DEFAULT ((void *)-2)
extern void *dlsym(void *, const char *);
extern void *malloc(unsigned long);
extern void *calloc(unsigned long, unsigned long);
extern void free(void *);
extern void *memcpy(void *, const void *, unsigned long);

typedef const void *CFTypeRef;
typedef struct { int32_t width, height; } dims_t;

/* CoreFoundation / CoreMedia / CoreVideo / VideoToolbox, resolved at registration */
static void (*cf_release)(CFTypeRef);
static void *(*cf_dict_create_mutable)(void *, long, const void *, const void *);
static void (*cf_dict_set)(void *, CFTypeRef, CFTypeRef);
static void *(*cf_number_create)(void *, long, const void *);
static const void *cf_key_cb, *cf_val_cb;
static CFTypeRef *k_pixfmt, *k_width, *k_height;
static int (*vt_register)(uint32_t, int (*)(uint32_t, void *, void **));
static void *(*vt_class_id)(void);
static int (*cm_derived_create)(void *, const void *, void *, void **);
static void *(*cm_storage)(void *);
static dims_t (*cm_dims)(void *);
static int (*cm_h264_ps)(void *, unsigned long, const uint8_t **, unsigned long *, unsigned long *, int *);
static int (*vt_set_pb_attrs)(void *, void *);
static void *(*vt_get_pool)(void *);
static int (*vt_emit)(void *, void *, int, uint32_t, void *);
static int (*cv_pool_create)(void *, void *, void **);   /* (allocator, pool, &out) */
static int (*cv_create)(void *, unsigned long, unsigned long, uint32_t, void *, void **);
static int (*cv_lock)(void *, uint64_t);
static int (*cv_unlock)(void *, uint64_t);
static void *(*cv_plane_base)(void *, unsigned long);
static unsigned long (*cv_plane_bpr)(void *, unsigned long);
static unsigned long (*cv_plane_h)(void *, unsigned long);
static void *(*cm_sbuf_data)(void *);
static unsigned long (*cm_bb_len)(void *);
static int (*cm_bb_copy)(void *, unsigned long, unsigned long, void *);

typedef int (*connect_call_t)(unsigned, uint32_t, const uint64_t *, uint32_t, const void *, unsigned long,
                              uint64_t *, uint32_t *, void *, unsigned long *);
static connect_call_t io_call;
static unsigned g_conn;
static void (*g_log)(const char *, long);
static unsigned g_frames, g_bad, g_pbfail;

#define VT_BAD_DATA     (-12909)   /* kVTVideoDecoderBadDataErr */
#define VT_MALFUNCTION  (-12911)   /* kVTVideoDecoderMalfunctionErr */
#define FMT_420V        0x34323076u

typedef struct {
	void *session;
	uint32_t w, h, ls;              /* picture size; bytes of each NAL length */
	uint8_t *ps; uint32_t ps_len;   /* SPS/PPS, length-prefixed, sent before the first sample */
	uint8_t *pic;                   /* NV12 from the engine */
	uint8_t *in; uint32_t in_cap;
} avc_t;

static int engine(avc_t *d, const uint8_t *in, uint32_t len, uint8_t *out, uint32_t *slices)
{
	uint64_t a[3] = { d->w, d->h, d->ls }, r[2] = { 0, 0 };
	uint32_t nr = 2;
	uint32_t W = (d->w + 15u) & ~15u, H = (d->h + 15u) & ~15u;
	unsigned long osz = out ? W * H * 3u / 2u : 0;
	int kr = io_call(g_conn, N31_AVC_SEL_DECODE, a, 3, in, len, r, &nr, out, out ? &osz : 0);
	*slices = nr >= 1 ? (uint32_t)r[0] : 0;
	if (kr == 0 && nr >= 2 && r[0] && r[1] != N31_AVC_ST_DONE) return -1;
	return kr;
}

static void avc_finalize(void *obj)
{
	avc_t *d = cm_storage(obj);
	free(d->ps); free(d->pic); free(d->in);
	d->ps = d->pic = d->in = 0;
}

static int avc_start(void *obj, void *session, void *fd)
{
	avc_t *d = cm_storage(obj);
	dims_t dm = cm_dims(fd);
	if (dm.width <= 0 || dm.height <= 0 || (uint32_t)dm.width > N31_AVC_MAX_W || (uint32_t)dm.height > N31_AVC_MAX_H)
		return VT_BAD_DATA;
	d->session = session; d->w = (uint32_t)dm.width; d->h = (uint32_t)dm.height;
	/* parameter sets, length-prefixed like the samples (nal_length_size bytes) */
	unsigned long count = 0, sz = 0; const uint8_t *p = 0; int hl = 4;
	if (cm_h264_ps(fd, 0, &p, &sz, &count, &hl) != 0 || !count) return VT_BAD_DATA;
	d->ls = (hl == 1 || hl == 2 || hl == 4) ? (uint32_t)hl : 4u;
	uint32_t total = 0;
	for (unsigned long i = 0; i < count; i++) if (cm_h264_ps(fd, i, &p, &sz, 0, 0) == 0) total += d->ls + (uint32_t)sz;
	d->ps = malloc(total);
	if (!d->ps) return VT_MALFUNCTION;
	d->ps_len = 0;
	for (unsigned long i = 0; i < count; i++) {
		if (cm_h264_ps(fd, i, &p, &sz, 0, 0) != 0) continue;
		if (d->ls < 4 && sz >= (1ul << (8 * d->ls))) { free(d->ps); d->ps = 0; return VT_BAD_DATA; }
		uint8_t *q = d->ps + d->ps_len;
		for (uint32_t k = 0; k < d->ls; k++) q[k] = (uint8_t)(sz >> (8 * (d->ls - 1u - k)));
		memcpy(q + d->ls, p, sz); d->ps_len += d->ls + (uint32_t)sz;
	}
	uint32_t W = (d->w + 15u) & ~15u, H = (d->h + 15u) & ~15u;
	d->pic = malloc(W * H * 3u / 2u);
	if (!d->pic) return VT_MALFUNCTION;
	void *attrs = cf_dict_create_mutable(0, 0, cf_key_cb, cf_val_cb);
	int32_t fmt = (int32_t)FMT_420V, w = (int32_t)d->w, h = (int32_t)d->h;
	void *nf = cf_number_create(0, 3 /* kCFNumberSInt32Type */, &fmt);
	void *nw = cf_number_create(0, 3, &w), *nh = cf_number_create(0, 3, &h);
	cf_dict_set(attrs, *k_pixfmt, nf); cf_dict_set(attrs, *k_width, nw); cf_dict_set(attrs, *k_height, nh);
	int r = vt_set_pb_attrs(session, attrs);
	cf_release(nf); cf_release(nw); cf_release(nh); cf_release(attrs);
	if (g_log) g_log("[NGAVC] session started, width", (long)d->w);
	return r;
}

/* copy the engine's NV12 (rows of W bytes) into the pixel buffer's planes */
static void put_planes(avc_t *d, void *pb)
{
	uint32_t W = (d->w + 15u) & ~15u, H = (d->h + 15u) & ~15u;
	cv_lock(pb, 0);
	for (unsigned long pl = 0; pl < 2; pl++) {
		uint8_t *dst = cv_plane_base(pb, pl);
		unsigned long bpr = cv_plane_bpr(pb, pl), rows = cv_plane_h(pb, pl);
		const uint8_t *src = d->pic + (pl ? W * H : 0);
		unsigned long n = bpr < W ? bpr : W, maxr = pl ? H / 2u : H;
		if (rows > maxr) rows = maxr;
		for (unsigned long y = 0; dst && y < rows; y++) memcpy(dst + y * bpr, src + y * W, n);
	}
	cv_unlock(pb, 0);
}

static int avc_decode(void *obj, void *frame, void *sbuf, uint32_t flags, uint32_t *info)
{
	avc_t *d = cm_storage(obj);
	if (info) *info = 0;
	void *bb = cm_sbuf_data(sbuf);
	unsigned long len = bb ? cm_bb_len(bb) : 0;
	uint32_t slices = 0;
	int st = VT_BAD_DATA;
	if (len && len + d->ps_len <= N31_AVC_MAX_IN) {
		if (len + d->ps_len > d->in_cap) {
			free(d->in); d->in_cap = (uint32_t)(len + d->ps_len + 4096u); d->in = malloc(d->in_cap);
			if (!d->in) d->in_cap = 0;
		}
		if (d->in) {
			uint32_t pre = 0;
			if (d->ps_len) { memcpy(d->in, d->ps, d->ps_len); pre = d->ps_len; }
			if (cm_bb_copy(bb, 0, len, d->in + pre) == 0) {
				st = engine(d, d->in, (uint32_t)(len + pre), d->pic, &slices) == 0 && slices ? 0 : VT_BAD_DATA;
				if (st == 0) d->ps_len = 0;     /* the engine keeps them from now on */
			}
		}
	}
	void *pb = 0;
	if (st == 0) {
		/* the session's pool: its buffers are IOSurface-backed, which is what lets a frame decoded
		 * in mediaserverd reach the player layer in the app.  A plain buffer is only a last resort
		 * (it decodes but cannot cross processes) */
		void *pool = vt_get_pool(d->session);
		int cr = pool ? cv_pool_create(0, pool, &pb) : -1;
		if (cr != 0 || !pb) {
			pb = 0;
			int cr2 = cv_create(0, d->w, d->h, FMT_420V, 0, &pb);
			if (g_log && g_pbfail++ < 4) { g_log("[NGAVC] pool buffer failed (pool present / status)", pool ? (long)cr : -1L); g_log("[NGAVC] CVPixelBufferCreate 420v ->", (long)cr2); }
			if (cr2 != 0) pb = 0;
		}
		if (!pb) st = VT_MALFUNCTION;
		else put_planes(d, pb);
	}
	g_frames++;
	if (st) g_bad++;
	if (g_log && (g_frames == 1 || st || (g_frames & 255u) == 0)) {
		g_log(st ? "[NGAVC] frame FAILED, status" : "[NGAVC] frames decoded", st ? (long)st : (long)g_frames);
	}
	vt_emit(d->session, frame, st, 0, pb);
	if (pb) cf_release(pb);
	return 0;
}

static int avc_supported(void *obj, void **out)
{
	*out = cf_dict_create_mutable(0, 0, cf_key_cb, cf_val_cb);
	return *out ? 0 : VT_MALFUNCTION;
}

static const struct {
	uint32_t version, storage;
	void *equal, *invalidate, *finalize, *copy_debug, *copy_prop, *set_prop, *barrier;
} k_base = { 1, sizeof(avc_t), 0, 0, (void *)avc_finalize, 0, 0, 0, 0 };
static const struct {
	uint32_t version;
	void *start, *decode, *supported, *set_props, *copy_serial, *can_accept, *finish;
} k_dec = { 1, (void *)avc_start, (void *)avc_decode, (void *)avc_supported, 0, 0, 0, 0 };
/* CMBaseVTable: a reserved word that must be NULL (CMDerivedObjectCreate returns -12780 otherwise),
 * then the base and derived classes; H264H6's own table at 0x3006933c is laid out the same way */
static const struct { const void *reserved, *base, *dec; } k_vtable = { 0, &k_base, &k_dec };

static int avc_create(uint32_t codec, void *alloc, void **out)
{
	void *obj = 0;
	int r = cm_derived_create(alloc, &k_vtable, vt_class_id(), &obj);
	*out = r == 0 ? obj : 0;
	return r;
}

#define SYM(var, name) do { *(void **)&(var) = dlsym(RTLD_DEFAULT, name); if (!(var)) { miss = name; goto missing; } } while (0)

extern void *dlopen(const char *, int);

int ng_avc_register(void (*log)(const char *, long))
{
	const char *miss = 0;
	g_log = log;
	dlopen("/System/Library/Frameworks/VideoToolbox.framework/VideoToolbox", 1);
	unsigned (*matching)(const char *); unsigned (*getsvc)(unsigned, unsigned);
	int (*svcopen)(unsigned, unsigned, unsigned, unsigned *); unsigned *self_port;
	SYM(matching, "IOServiceMatching"); SYM(getsvc, "IOServiceGetMatchingService");
	SYM(svcopen, "IOServiceOpen"); SYM(self_port, "mach_task_self_"); SYM(io_call, "IOConnectCallMethod");
	unsigned dict = matching("N31Avc");
	unsigned svc = dict ? getsvc(0, dict) : 0;
	if (!svc) { if (log) log("[NGAVC] N31Avc service not published (boot-arg n31_avc), decoder not registered", 0); return 0; }
	if (svcopen(svc, *self_port, 0, &g_conn) != 0 || !g_conn) { if (log) log("[NGAVC] IOServiceOpen failed", 0); return 0; }
	SYM(cf_release, "CFRelease"); SYM(cf_dict_create_mutable, "CFDictionaryCreateMutable");
	SYM(cf_dict_set, "CFDictionarySetValue"); SYM(cf_number_create, "CFNumberCreate");
	SYM(cf_key_cb, "kCFTypeDictionaryKeyCallBacks"); SYM(cf_val_cb, "kCFTypeDictionaryValueCallBacks");
	SYM(k_pixfmt, "kCVPixelBufferPixelFormatTypeKey"); SYM(k_width, "kCVPixelBufferWidthKey"); SYM(k_height, "kCVPixelBufferHeightKey");
	SYM(vt_register, "VTRegisterVideoDecoder"); SYM(vt_class_id, "VTVideoDecoderGetClassID");
	SYM(cm_derived_create, "CMDerivedObjectCreate"); SYM(cm_storage, "CMBaseObjectGetDerivedStorage");
	SYM(cm_dims, "CMVideoFormatDescriptionGetDimensions");
	SYM(cm_h264_ps, "CMVideoFormatDescriptionGetH264ParameterSetAtIndex");
	SYM(vt_set_pb_attrs, "VTDecoderSessionSetPixelBufferAttributes"); SYM(vt_get_pool, "VTDecoderSessionGetPixelBufferPool");
	SYM(vt_emit, "VTDecoderSessionEmitDecodedFrame"); SYM(cv_pool_create, "CVPixelBufferPoolCreatePixelBuffer"); SYM(cv_create, "CVPixelBufferCreate");
	SYM(cv_lock, "CVPixelBufferLockBaseAddress"); SYM(cv_unlock, "CVPixelBufferUnlockBaseAddress");
	SYM(cv_plane_base, "CVPixelBufferGetBaseAddressOfPlane"); SYM(cv_plane_bpr, "CVPixelBufferGetBytesPerRowOfPlane");
	SYM(cv_plane_h, "CVPixelBufferGetHeightOfPlane"); SYM(cm_sbuf_data, "CMSampleBufferGetDataBuffer");
	SYM(cm_bb_len, "CMBlockBufferGetDataLength"); SYM(cm_bb_copy, "CMBlockBufferCopyDataBytes");
	{
		int r = vt_register(0x61766331u /* 'avc1' */, avc_create);
		if (log) log("[NGAVC] avc1 decoder registered on N31Avc, VTRegisterVideoDecoder ->", (long)r);
		return r == 0;
	}
missing:
	if (log) { log("[NGAVC] symbol missing, decoder not registered:", 0); log(miss, 0); }
	return 0;
}
