#include "airport_cache_service.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef int bool_t;
typedef int dr_t;
typedef void *XPLMCommandRef;
typedef enum { xplm_CommandBegin, xplm_CommandContinue, xplm_CommandEnd }
    XPLMCommandPhase;
typedef int (*XPLMCommandCallback_f)(XPLMCommandRef, XPLMCommandPhase, void *);
#define B_FALSE 0
#define B_TRUE 1
#define ASSERT(x) assert(x)
#define UNUSED(x) ((void)(x))
#define _(s) (s)
#define logMsg(...) ((void)0)
#define BP_NW_INITIALIZATION_FAILED 1

struct bp_airport_cache_service { bp_airport_cache_state_t state; };
struct bp_airport_catalog { int unused; };
static struct bp_airport_cache_service service;
static struct bp_airport_catalog catalog;
static bool_t cache_shell_enabled, pending_slave_valid, pending_slave_value;
static int cache_ready_value, cache_attempts;
static uint64_t cache_retry_after, now;
static bp_airport_cache_service_t *cache_service;
static bp_airport_cache_service_t *cache_retiring;
static bool_t reload_rqst, retirement_complete;
static bp_airport_catalog_t *airportdb;
static unsigned dispatches, starts, destroys, adoptions, catalog_destroys;
static unsigned native_restores, invalidations, menus;
static XPLMCommandRef registered_cmd;
static XPLMCommandCallback_f registered_handler;
static void *registered_refcon;
static int registered_before;
static bool_t activation_ok = B_TRUE;
static uint64_t nanoclock(void) { return now; }
static void cache_report(const char *msg) { assert(msg != NULL); }
static bool_t cache_menu_show(void) { ++menus; return B_TRUE; }
static void set_xp11_tug_hidden(bool_t hidden) { assert(!hidden); ++native_restores; }
static void bp_nosewheel_status_invalidate(int reason) { assert(reason == 1); ++invalidations; }

static bool_t cache_spawn(void)
{
    assert(!cache_service);
    ++starts;
    ++cache_attempts;
    cache_retry_after = 0;
    service.state = BP_CACHE_PENDING;
    cache_service = &service;
    return B_TRUE;
}

bp_airport_cache_state_t bp_airport_cache_poll(bp_airport_cache_service_t *s,
    bp_airport_catalog_t **result)
{
    assert(s == &service && !cache_ready_value && !airportdb);
    *result = s->state == BP_CACHE_READY ? &catalog : NULL;
    return s->state;
}
const char *bp_airport_cache_message(const bp_airport_cache_service_t *s)
{ assert(s == &service); return "test progress"; }
void bp_airport_cache_destroy(bp_airport_cache_service_t *s)
{ assert(s == &service); ++destroys; }
void bp_airport_cache_cancel(bp_airport_cache_service_t *s)
{ assert(s == &service); }
int bp_airport_cache_retired(bp_airport_cache_service_t *s)
{ assert(s == &service); return retirement_complete; }
void bp_airport_catalog_destroy(bp_airport_catalog_t *db)
{ if (db) { assert(db == &catalog); ++catalog_destroys; } }

static bool_t bp_priv_activate(void)
{
    assert(!cache_ready_value && !cache_service && airportdb == &catalog);
    ++adoptions;
    if (!activation_ok) {
        bp_airport_catalog_destroy(airportdb);
        airportdb = NULL;
    }
    return activation_ok;
}

static int handler(XPLMCommandRef cmd, XPLMCommandPhase phase, void *refcon)
{ UNUSED(cmd); UNUSED(phase); UNUSED(refcon); ++dispatches; return 0; }
static void XPLMRegisterCommandHandler(XPLMCommandRef cmd,
    XPLMCommandCallback_f cb, int before, void *refcon)
{
    assert(!registered_cmd);
    registered_cmd = cmd; registered_handler = cb;
    registered_before = before; registered_refcon = refcon;
}
static void XPLMUnregisterCommandHandler(XPLMCommandRef cmd,
    XPLMCommandCallback_f cb, int before, void *refcon)
{
    assert(registered_cmd == cmd && registered_handler == cb &&
        registered_before == before && registered_refcon == refcon);
    registered_cmd = NULL;
}

#include "airport_cache_shell.inc"

static void reset(void)
{
    cache_ready_value = cache_attempts = 0;
    cache_shell_enabled = B_TRUE;
    pending_slave_valid = pending_slave_value = B_FALSE;
    cache_service = NULL;
    cache_retiring = NULL;
    retirement_complete = B_TRUE;
    reload_rqst = B_FALSE;
    airportdb = NULL;
    cache_retry_after = now = 0;
    dispatches = starts = destroys = adoptions = catalog_destroys = 0;
    native_restores = invalidations = menus = 0;
    activation_ok = B_TRUE;
    assert(cache_spawn());
}

int main(void)
{
    cache_command_t cmd = { NULL, handler, B_FALSE, B_FALSE };
    cache_command_t retry = { NULL, handler, B_TRUE, B_FALSE };
    reset();
    int role = 1;
    assert(cache_slave_write(NULL, &role) && pending_slave_valid && pending_slave_value);
    role = 0;
    assert(cache_slave_write(NULL, &role) && !pending_slave_value);
    assert(cache_operation_write(NULL, &role));
    assert(cache_command_dispatch(NULL, xplm_CommandBegin, &cmd) == 1);
    assert(cache_command_dispatch(NULL, xplm_CommandContinue, &cmd) == 1);
    assert(!dispatches);
    assert(airport_cache_poll(0, 0, 0, NULL) == -1);
    assert(!adoptions && !cache_ready_value);
    assert(cache_command_dispatch(NULL, xplm_CommandBegin, &retry) == 0);
    assert(cache_command_dispatch(NULL, xplm_CommandEnd, &retry) == 0);
    assert(dispatches == 2);
    service.state = BP_CACHE_READY;
    assert(!airport_cache_poll(0, 0, 0, NULL));
    assert(cache_ready_value && destroys == 1 && adoptions == 1 && !cache_service);
    assert(cache_command_dispatch(NULL, xplm_CommandEnd, &cmd) == 1);
    assert(dispatches == 2 && !cache_operation_write(NULL, &role));
    assert(!cache_slave_write(NULL, &role));
    for (int p = xplm_CommandBegin; p <= xplm_CommandEnd; ++p)
        assert(!cache_command_dispatch(NULL, (XPLMCommandPhase)p, &cmd));
    assert(dispatches == 5);
    assert(cache_command_dispatch(NULL, xplm_CommandEnd, &cmd) == 1);
    XPLMCommandRef dynamic_cmd = &cmd;
    bp_cache_register_command(dynamic_cmd, handler, 0);
    assert(registered_cmd == dynamic_cmd && registered_before == 0);
    assert(registered_handler(dynamic_cmd, xplm_CommandEnd, registered_refcon) == 1);
    assert(registered_handler(dynamic_cmd, xplm_CommandBegin, registered_refcon) == 0);
    bp_cache_unregister_command(dynamic_cmd, handler, 0);
    bp_cache_register_command(dynamic_cmd, handler, 0);
    assert(registered_handler(dynamic_cmd, xplm_CommandEnd, registered_refcon) == 1);
    bp_cache_unregister_command(dynamic_cmd, handler, 0);
    assert(dispatches == 6);
    cache_shell_enabled = B_FALSE;
    assert(cache_command_dispatch(NULL, xplm_CommandBegin, &cmd) == 1);
    assert(dispatches == 6);

    reset();
    for (unsigned attempt = 1; attempt <= 3; ++attempt) {
        service.state = BP_CACHE_BUSY;
        int next = (int)airport_cache_poll(0, 0, 0, NULL);
        assert(!cache_ready_value && !adoptions && !cache_service);
        if (attempt < 3) {
            assert(next == -1 && cache_retry_after > now);
            assert(airport_cache_poll(0, 0, 0, NULL) == -1 && starts == attempt);
            now = cache_retry_after;
            assert(airport_cache_poll(0, 0, 0, NULL) == -1 && starts == attempt + 1);
        } else {
            assert(!next && !cache_retry_after && destroys == 3 && starts == 3);
            assert(native_restores == 1 && invalidations == 1 && menus == 1);
            role = 1;
            assert(cache_slave_write(NULL, &role) && !pending_slave_valid);
        }
    }
    reset();
    activation_ok = B_FALSE;
    service.state = BP_CACHE_READY;
    assert(!airport_cache_poll(0, 0, 0, NULL));
    assert(!cache_ready_value && !airportdb && catalog_destroys == 1 &&
        destroys == 1 && adoptions == 1 && native_restores == 1);
    reset();
    reload_rqst = B_TRUE;
    retirement_complete = B_FALSE;
    cache_retire_active();
    assert(!cache_service && cache_retiring == &service);
    service.state = BP_CACHE_READY; /* stale result must never activate */
    assert(airport_cache_poll(0, 0, 0, NULL) == -1 && !destroys);
    assert(!adoptions && !cache_ready_value);
    retirement_complete = B_TRUE;
    assert(airport_cache_poll(0, 0, 0, NULL) == -1 && destroys == 1);
    assert(!adoptions && !cache_retiring && !cache_ready_value);
    puts("Cache shell: pending dispatch, role intent, one-shot activation, busy retries and failure passed");
    return 0;
}
