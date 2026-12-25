/* Exercise the actual selector and AVL ranking with a synthetic catalog. */
#include <assert.h>
#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef strlcpy
#undef strlcpy
#endif
#include "support/avl.h"
#include "support/math_support.h"
#include "driving.h"
#include "towbar_kinematics.h"
#include "towbar_selection_types.inc"

#define BP_ERROR_LOG ""
#define _(text) (text)
static const char *bp_xpdir = "test", *bp_plugindir = "plugin";
static struct { vehicle_t veh; } bp;
static bool_t coupled, emergency;
static const char *requested_model;
static const char *bp_selected_tug_model(void) { return requested_model; }
static bool_t bp_coupling_active(void) { return coupled; }
static bool_t emergency_tow_is_active(void) { return emergency; }
void log_impl(const char *file, int line, const char *fmt, ...)
{ (void)file; (void)line; (void)fmt; }
void XPLMDebugString(const char *message) { (void)message; }

static tug_info_t catalog[3];
static tug_info_t *allocated[3];
static unsigned cursor, reads, count;

static char *catalog_path(const char *first, ...) { return strdup(first); }
static DIR *catalog_open(const char *path)
{ (void)path; cursor = 0; return (DIR *)&cursor; }
static struct dirent *catalog_next(DIR *dir)
{
    static struct dirent entry;
    assert(dir == (DIR *)&cursor);
    if (cursor == count) return NULL;
    snprintf(entry.d_name, sizeof(entry.d_name), "%s", catalog[cursor++].tug);
    return &entry;
}
static tug_info_t *tug_info_read(const char *path, const char *name,
    const char *airport, const char *airline)
{
    (void)path; (void)airport; (void)airline;
    unsigned i = cursor - 1;
    assert(strcmp(name, catalog[i].tug) == 0 && !allocated[i]);
    reads++;
    allocated[i] = malloc(sizeof(*allocated[i]));
    assert(allocated[i]);
    *allocated[i] = catalog[i];
    return allocated[i];
}
static void tug_info_free(tug_info_t *ti)
{
    for (unsigned i = 0; i < count; i++) {
        if (allocated[i] == ti) {
            free(ti);
            allocated[i] = NULL;
            return;
        }
    }
    assert(!"Unexpected candidate ownership");
}
static void catalog_reason(char **out, size_t *cap, const char *fmt, ...)
{
    size_t len = *out ? strlen(*out) : 0;
    va_list ap;
    va_start(ap, fmt);
    int extra = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    assert(extra >= 0);
    *cap = len + (size_t)extra + 1;
    *out = realloc(*out, *cap);
    assert(*out);
    va_start(ap, fmt);
    vsnprintf(*out + len, *cap - len, fmt, ap);
    va_end(ap);
}

#define opendir catalog_open
#define readdir catalog_next
#define mkpathname catalog_path
#define append_format catalog_reason
#include "towbar_selection.inc"
#undef append_format
#undef mkpathname
#undef readdir
#undef opendir

static void reset(void)
{
    tug_info_t common = {.min_mtow = 7000, .max_mtow = 150000,
        .min_nlg_len = 0.8, .min_tirrad = 0.30, .max_tirrad = 0.50,
        .gear_compat = 0xf8, .max_steer = 35, .front_z = 1.7, .rear_z = -1.7,
        .bar = {-3.30, 0.586100002, 4.479930830, -0.220037629, -1, 12, 6, 60}};
    for (unsigned i = 0; i < 3; i++) {
        assert(!allocated[i]);
        catalog[i] = common;
    }
    catalog[0].tug = "AnotherTowbar.tug";
    catalog[0].lift_type = LIFT_TOWBAR;
    catalog[0].sort_rand = 1;
    catalog[1].tug = "Grab.tug";
    catalog[1].lift_type = LIFT_GRAB;
    catalog[1].sort_rand = 2;
    catalog[2].tug = "Winch.tug";
    catalog[2].lift_type = LIFT_WINCH;
    catalog[2].sort_rand = 3;
    bp.veh.wheelbase = 15;
    bp.veh.max_steer = 65;
    coupled = emergency = false;
    requested_model = NULL;
    count = 3;
    reads = 0;
}

static void select_expect(int expected, double mass, double length,
    double radius, unsigned gear, const char *airport, bool diagnostic)
{
    char *reason = NULL;
    tug_info_t *selected = tug_info_select(mass, length, radius, gear, airport,
        "TEST", diagnostic ? &reason : NULL);
    if (requested_model != NULL && !coupled && !emergency) {
        unsigned matches = 0;
        for (unsigned i = 0; i < count; i++)
            matches += strcmp(catalog[i].tug, requested_model) == 0;
        assert(reads == matches);
        if (diagnostic) assert(strstr(reason, requested_model));
        assert(strstr(tug_unavailable_message(), "Select Automatic"));
    } else {
        assert(reads == count);
        assert(strstr(tug_unavailable_message(), "no suitable tug"));
    }
    if (expected < 0)
        assert(selected == NULL);
    else {
        assert(selected && (int)selected->lift_type == expected);
        if (requested_model != NULL && !coupled && !emergency)
            assert(strcmp(selected->tug, requested_model) == 0);
        tug_info_free(selected);
    }
    if (diagnostic) assert(reason && strstr(reason, "ACF:"));
    free(reason);
    assert(!allocated[0]); /* No leaked accepted or rejected towbar candidate. */
    for (unsigned i = 1; i < count; i++) {
        if (requested_model != NULL && !coupled && !emergency)
            assert(!allocated[i]);
        if (allocated[i]) tug_info_free(allocated[i]);
    }
}

#define SELECT(expected) select_expect(expected, 80000, 1, 0.4, 4, "TEST", true)
int main(void)
{
    reset(); SELECT(LIFT_TOWBAR);
    reset(); catalog[1].sort_rand = 0; SELECT(LIFT_GRAB);
    reset(); catalog[2].sort_rand = 0; SELECT(LIFT_WINCH);
    reset(); catalog[0].sort_rand = 2; SELECT(LIFT_TOWBAR); /* Same tie-break. */
    reset(); coupled = true; SELECT(LIFT_GRAB);
    reset(); emergency = true; SELECT(LIFT_GRAB);
    reset(); bp.veh.wheelbase = 3; SELECT(LIFT_GRAB);
    reset(); bp.veh.max_steer = 0; SELECT(LIFT_GRAB);
    reset(); catalog[0].bar.max_pitch = -1; SELECT(LIFT_GRAB);
    reset(); catalog[0].max_steer = 1; SELECT(LIFT_GRAB);
    reset(); catalog[0].bar.max_yaw = 1; SELECT(LIFT_GRAB);
    reset(); catalog[0].min_mtow = 90000; SELECT(LIFT_GRAB);
    reset(); catalog[0].max_mtow = 79000; SELECT(LIFT_GRAB);
    reset(); catalog[0].min_nlg_len = 1.1; SELECT(LIFT_GRAB);
    reset(); catalog[0].min_tirrad = 0.41; SELECT(LIFT_GRAB);
    reset(); catalog[0].max_tirrad = 0.39; SELECT(LIFT_GRAB);
    reset(); catalog[0].gear_compat = 0; SELECT(LIFT_GRAB);
    reset(); catalog[0].arpt = "OTHER"; SELECT(LIFT_GRAB);
    reset(); catalog[0].arpt = "TEST"; SELECT(LIFT_TOWBAR);
    reset(); count = 1; SELECT(LIFT_TOWBAR);
    reset(); count = 1; coupled = true; SELECT(-1);
    reset(); count = 1; emergency = true; SELECT(-1);
    reset(); count = 1; select_expect(-1, 80000, 1, 0.4, 32, "TEST", false);
    reset(); count = 1; catalog[0].gear_compat = 0;
    select_expect(-1, 80000, 1, 0.4, 4, "TEST", false);
    puts("24 automatic tug selection cases passed");
    reset(); requested_model = "AnotherTowbar.tug"; catalog[1].sort_rand = 0;
    SELECT(LIFT_TOWBAR);
    reset(); requested_model = "AnotherTowbar.tug";
    catalog[1].lift_type = LIFT_TOWBAR; catalog[1].sort_rand = 0;
    SELECT(LIFT_TOWBAR);
    reset(); requested_model = "Grab.tug"; SELECT(LIFT_GRAB);
    reset(); requested_model = "Winch.tug"; SELECT(LIFT_WINCH);
    reset(); requested_model = "Missing.tug"; SELECT(-1);
    reset(); requested_model = "../Grab.tug"; SELECT(-1);
    reset(); requested_model = "AnotherTowbar.tug"; bp.veh.wheelbase = 3;
    SELECT(-1);
    reset(); requested_model = "AnotherTowbar.tug"; catalog[0].gear_compat = 0;
    SELECT(-1);
    reset(); requested_model = "Grab.tug"; catalog[1].arpt = "OTHER";
    SELECT(-1);
    reset(); requested_model = "Winch.tug"; catalog[2].max_mtow = 79000;
    SELECT(-1);
    reset(); requested_model = "Grab.tug"; catalog[1].quick_debug = true;
    catalog[1].gear_compat = 0; SELECT(-1);
    reset(); requested_model = "AnotherTowbar.tug"; coupled = true;
    SELECT(LIFT_GRAB);
    reset(); requested_model = "Winch.tug"; emergency = true;
    SELECT(LIFT_GRAB);
    reset(); requested_model = "AnotherTowbar.tug";
    catalog[1].drive_debug = true; SELECT(LIFT_TOWBAR);
    reset(); requested_model = "Winch.tug"; count = 2; SELECT(-1);
    puts("15 explicit model selection cases passed");
    return 0;
}
