#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <XPLMPlugin.h>
#include <XPLMUtilities.h>

#ifdef BP_SUPPORT_ORACLE
#include <acfutils/dr.h>
#include <acfutils/dr_cmd_reg.h>
#else
#include "../src/support/dataref.h"
#include "../src/support/dataref_registry.h"
#endif

typedef struct {
	char name[128];
	XPLMDataTypeID type;
	int writable, active;
	int i, ai[17];
	float f, af[17];
	double d;
	unsigned char bytes[17];
	void *read, *write;
	XPLMGetDatai_f ri; XPLMSetDatai_f wi;
	XPLMGetDataf_f rf; XPLMSetDataf_f wf;
	XPLMGetDatad_f rd; XPLMSetDatad_f wd;
	XPLMGetDatavi_f rai; XPLMSetDatavi_f wai;
	XPLMGetDatavf_f raf; XPLMSetDatavf_f waf;
	XPLMGetDatab_f rb; XPLMSetDatab_f wb;
} mock_t;
static mock_t refs[64];
static unsigned allocated;
static unsigned active;

static mock_t *new_ref(const char *name, XPLMDataTypeID type, int writable)
{
	assert(allocated < ARRAY_NUM_ELEM(refs));
	mock_t *m = &refs[allocated++];
	strncpy(m->name, name, sizeof(m->name)-1);
	m->type = type; m->active = 1; m->writable = writable; active++;
	m->i = 7; m->f = 2.25f; m->d = 3.125000000123456;
	for (int i = 0; i < 17; i++) {
		m->ai[i] = i-5; m->af[i] = i+.375f; m->bytes[i] = i+65;
	}
	return m;
}
XPLMDataRef XPLMFindDataRef(const char *name)
{
	printf("find %s\n", name);
	for (unsigned i = 0; i < allocated; i++)
		if (refs[i].active && !strcmp(refs[i].name, name)) return &refs[i];
	return NULL;
}
XPLMDataTypeID XPLMGetDataRefTypes(XPLMDataRef ref)
{
	mock_t *m = ref; printf("type %s %d\n", m->name, m->type); return m->type;
}
int XPLMCanWriteDataRef(XPLMDataRef ref)
{
	mock_t *m = ref; printf("writable %s %d\n", m->name, m->writable);
	return m->writable;
}
int XPLMGetDatai(XPLMDataRef ref)
{
	mock_t *m = ref; printf("geti %s\n", m->name);
	return m->ri ? m->ri(m->read) : m->i;
}
float XPLMGetDataf(XPLMDataRef ref)
{
	mock_t *m = ref; printf("getf %s\n", m->name);
	return m->rf ? m->rf(m->read) : m->f;
}
double XPLMGetDatad(XPLMDataRef ref)
{
	mock_t *m = ref; printf("getd %s\n", m->name);
	return m->rd ? m->rd(m->read) : m->d;
}
void XPLMSetDatai(XPLMDataRef ref, int value)
{
	mock_t *m = ref; printf("seti %s %d\n", m->name, value);
	if (m->wi) m->wi(m->write, value); else m->i = value;
}
void XPLMSetDataf(XPLMDataRef ref, float value)
{
	mock_t *m = ref; printf("setf %s %a\n", m->name, (double)value);
	if (m->wf) m->wf(m->write, value); else m->f = value;
}
void XPLMSetDatad(XPLMDataRef ref, double value)
{
	mock_t *m = ref; printf("setd %s %a\n", m->name, value);
	if (m->wd) m->wd(m->write, value); else m->d = value;
}
static int count(int off, int n) { return off >= 17 ? 0 : MIN(n, 17-off); }
#define ARRAY_ACCESS(suffix, type, field, read_cb, write_cb, fmt, cast) \
int XPLMGetData##suffix(XPLMDataRef ref, type *out, int off, int n) \
{ \
	mock_t *m = ref; \
	printf("get" #suffix " %s %d %d %d\n", m->name, off, n, out != NULL); \
	if (m->read_cb) return m->read_cb(m->read, out, off, n); \
	if (!out) return 17; \
	n = count(off, n); memcpy(out, m->field+off, n*sizeof(type)); return n; \
} \
void XPLMSetData##suffix(XPLMDataRef ref, type *in, int off, int n) \
{ \
	mock_t *m = ref; printf("set" #suffix " %s %d %d", m->name, off, n); \
	for (int j=0; j<n; j++) printf(" " fmt, (cast)in[j]); putchar('\n'); \
	if (m->write_cb) m->write_cb(m->write, in, off, n); \
	else memcpy(m->field+off, in, count(off,n)*sizeof(type)); \
}
ARRAY_ACCESS(vi, int, ai, rai, wai, "%d", int)
ARRAY_ACCESS(vf, float, af, raf, waf, "%a", double)
int XPLMGetDatab(XPLMDataRef ref, void *out, int off, int n)
{
	mock_t *m = ref;
	printf("getb %s %d %d %d\n", m->name, off, n, out != NULL);
	if (m->rb) return m->rb(m->read, out, off, n);
	if (!out) return 17;
	n = count(off, n); memcpy(out, m->bytes+off, n); return n;
}
void XPLMSetDatab(XPLMDataRef ref, void *in, int off, int n)
{
	mock_t *m = ref;
	printf("setb %s %d %d", m->name, off, n);
	for (int j=0; j<n; j++) printf(" %u", ((unsigned char *)in)[j]);
	putchar('\n');
	if (m->wb) m->wb(m->write, in, off, n);
	else memcpy(m->bytes+off, in, count(off,n));
}
XPLMDataRef XPLMRegisterDataAccessor(const char *name, XPLMDataTypeID type,
    int writable, XPLMGetDatai_f ri, XPLMSetDatai_f wi,
    XPLMGetDataf_f rf, XPLMSetDataf_f wf, XPLMGetDatad_f rd,
    XPLMSetDatad_f wd, XPLMGetDatavi_f rai, XPLMSetDatavi_f wai,
    XPLMGetDatavf_f raf, XPLMSetDatavf_f waf, XPLMGetDatab_f rb,
    XPLMSetDatab_f wb, void *read, void *write)
{
	mock_t *m = new_ref(name, type, writable);
	printf("register %s %d %d %d%d%d%d%d%d%d%d%d%d%d%d\n", name, type,
	    writable, !!ri, !!wi, !!rf, !!wf, !!rd, !!wd, !!rai, !!wai,
	    !!raf, !!waf, !!rb, !!wb);
	m->ri=ri; m->wi=wi; m->rf=rf; m->wf=wf; m->rd=rd; m->wd=wd;
	m->rai=rai; m->wai=wai; m->raf=raf; m->waf=waf; m->rb=rb; m->wb=wb;
	m->read=read; m->write=write;
	return m;
}
void XPLMUnregisterDataAccessor(XPLMDataRef ref)
{
	mock_t *m = ref; assert(m->active); active--; m->active = 0;
	printf("unregister %s\n", m->name);
}
XPLMPluginID XPLMFindPluginBySignature(const char *signature)
{
	printf("lookup %s\n", signature);
	return !strcmp(signature, "xplanesdk.examples.DataRefEditor") ? 31 : 32;
}
void XPLMSendMessageToPlugin(XPLMPluginID id, int message, void *arg)
{
	const char *name = arg;
	printf("notify %d %x %s\n", id, message, name);
	mock_t *m = XPLMFindDataRef(name);
	dr_t *dr = m->read;
	assert(dr->dr == m && dr->type == m->type && dr->writable == m->writable);
	assert(message == 0x01000000);
}
/* Unused command-registry path on the oracle side. */
XPLMCommandRef XPLMFindCommand(const char *name)
{ (void)name; assert(0); return NULL; }
XPLMCommandRef XPLMCreateCommand(const char *name, const char *description)
{ (void)name; (void)description; assert(0); return NULL; }
void XPLMRegisterCommandHandler(XPLMCommandRef c,
    XPLMCommandCallback_f f, int before, void *ref)
{ (void)c; (void)f; (void)before; (void)ref; assert(0); }
void XPLMUnregisterCommandHandler(XPLMCommandRef c,
    XPLMCommandCallback_f f, int before, void *ref)
{ (void)c; (void)f; (void)before; (void)ref; assert(0); }

static void discard_log(const char *line) { (void)line; }
static bool_t override_read(dr_t *dr, void *value)
{
	(void)dr; printf("read scalar\n"); *(int *)value = 99; return B_TRUE;
}
static bool_t override_write(dr_t *dr, void *value)
{
	(void)dr; printf("write scalar\n"); return *(int *)value == 4;
}
static void fallback_read(dr_t *dr, void *value)
{ (void)dr; printf("read fallback %d\n", *(int *)value); }
static void fallback_write(dr_t *dr, void *value)
{ (void)dr; printf("write fallback\n"); (*(int *)value)++; }

static void foreign_refs(void)
{
	const XPLMDataTypeID types[] = {xplmType_Int, xplmType_Float,
	    xplmType_Double, xplmType_Int|xplmType_Float|xplmType_Double,
	    xplmType_IntArray, xplmType_FloatArray, xplmType_Data,
	    xplmType_IntArray|xplmType_FloatArray|xplmType_Data};
	for (size_t t = 0; t < ARRAY_NUM_ELEM(types); t++) {
		char name[40]; snprintf(name, sizeof(name), "foreign/%zu", t);
		new_ref(name, types[t], 1); dr_t dr;
		assert(dr_find(&dr, "%s", name));
		printf("value %d\n", dr_geti(&dr)); printf("value %a\n", dr_getf(&dr));
		dr_seti(&dr, 2); dr_setf(&dr, 3.125000000012345);
		int a[4] = {0}; float f[4] = {0}; double d[4] = {0};
		int off = t >= 4 ? 15 : 0;
		printf("len %d\n", dr_getvi(&dr, a, off, 4));
		printf("len %d\n", dr_getvf32(&dr, f, off, 4));
		printf("len %d\n", dr_getvf(&dr, d, off, 4));
		for (int j=0; j<4; j++) printf("%d %a %a\n", a[j], (double)f[j], d[j]);
		printf("query %d\n", dr_getvi(&dr, NULL, 0, 0));
		printf("query %d\n", dr_getvf(&dr, NULL, 0, 0));
		printf("query %d\n", dr_getvf32(&dr, NULL, 0, 0));
		dr_setvf(&dr, d, 0, 2); dr_setvf32(&dr, f, 0, 2);
		if (types[t] == xplmType_Data) {
			char str[5]; dr_gets(&dr, str, sizeof(str)); printf("str %s\n", str);
		}
	}
	dr_t missing; assert(!dr_find(&missing, "foreign/missing"));
	assert(missing.dr == NULL && missing.name[0] == 0);
}

static void owners(void)
{
	int snapshot[17]; for (int i=0; i<17; i++) snapshot[i] = i+10;
	float rate = 7.25f;
	dr_t *dr_status = NULL, *dr_rate = NULL;
	dcr_init();
	DCR_CREATE_VI(&dr_status, snapshot, 17, B_FALSE, "bp/anim/nosewheel_rotation_status");
	DCR_CREATE_F(&dr_rate, &rate, B_FALSE, "bp/anim/nosewheel_rotation_speed_rad_sec");
	assert(dr_getvi(dr_status, NULL, 0, 0) == 17);
	int actual[5] = {0}; assert(dr_getvi(dr_status, actual, 14, 5) == 3);
	assert(actual[0] == 24 && actual[2] == 26 && actual[3] == 0);
	assert(dr_getf(dr_rate) == (double)rate);
	for (int cycle=0; cycle<2; cycle++) {
		dr_t tug; float angle = 2;
		dr_create_f(&tug, &angle, B_FALSE, "bp/tug/%d", cycle);
		assert(dr_getf(&tug) == 2);
		dr_delete(&tug);
	}
	int slave = 0; dr_t manual;
	dr_cfg_t cfg = {.writable = B_TRUE, .read_cb = fallback_read,
	    .write_cb = fallback_write, .read_scalar_cb = override_read,
	    .write_scalar_cb = override_write};
	dr_create_i_cfg(&manual, &slave, cfg, "bp/slave_mode");
	dr_seti(&manual, 4); assert(slave == 0);
	dr_seti(&manual, 5); assert(slave == 6);
	assert(dr_geti(&manual) == 99);
	unsigned before = active;
	dcr_fini(); assert(active == before-2);
	assert(dr_geti(&manual) == 99);
	dr_delete(&manual); assert(active == before-3);
	dcr_fini();
}

int main(int argc, char **argv)
{
	log_init(discard_log, "test");
	if (argc == 2) {
		dr_t dr;
		if (!strcmp(argv[1], "required-missing")) {
			fdr_find(&dr, "missing");
		} else if (!strcmp(argv[1], "read-only")) {
			new_ref("read-only", xplmType_Int, 0);
			fdr_find(&dr, "read-only");
			dr_seti(&dr, 1);
		} else if (!strcmp(argv[1], "invalid-type")) {
			new_ref("invalid", 0, 0);
			fdr_find(&dr, "invalid");
		} else {
			new_ref("double", xplmType_Double, 1);
			fdr_find(&dr, "double");
			dr_setf(&dr, !strcmp(argv[1], "nan") ? NAN : INFINITY);
		}
		return 0;
	}
	printf("layout %zu %zu %zu %zu %zu\n", sizeof(dr_t), sizeof(dr_cfg_t),
	    offsetof(dr_t, value), offsetof(dr_t, count), offsetof(dr_t, cb_userinfo));
	foreign_refs(); owners();
	return 0;
}
