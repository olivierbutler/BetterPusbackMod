/* This fixture emits the pinned layout, then compiles the replacement
 * against that layout in both C and C++. */
#include <stddef.h>
#include <stdio.h>
#ifdef BP_SUPPORT_ORACLE
#include <acfutils/geom.h>
#include <acfutils/dr.h>
#include <acfutils/avl.h>
#include <acfutils/list.h>
#else
#include "../src/support/geom.h"
#include "../src/support/dataref.h"
#include "../src/support/avl.h"
#include "../src/support/list.h"
#include "../src/support/config.h"
#include "../src/support/fs.h"
#include "../src/support/math_support.h"
#include "../src/support/clock.h"
#include "../src/support/translate.h"
#include "../src/support/base64.h"
#include "../src/support/aircraft_file.h"
#include "../src/support/icao_locale.h"
#include "../src/support/rng.h"
#include "../src/support/parser.h"
#endif

#ifdef __cplusplus
#define ALIGNOF(t) alignof(t)
#else
#define ALIGNOF(t) _Alignof(t)
#endif

#if defined(BP_SUPPORT_ORACLE) || defined(BP_SUPPORT_EMIT_ABI)
#define CHECK(name, value) printf("#define " #name " %zu\n", (size_t)(value))
#else
#include "support_abi_expected.h"
#define CHECK(name, value) CTASSERT((value) == (name))
#endif
#define SIZE(t) CHECK(ABI_SIZE_##t, sizeof(t)); CHECK(ABI_ALIGN_##t, ALIGNOF(t))
#define OFF(t, f) CHECK(ABI_OFF_##t##_##f, offsetof(t, f))

int main(void)
{
	SIZE(bool_t); SIZE(geo_pos2_t); SIZE(geo_pos3_t);
	SIZE(vect2_t); SIZE(vect3_t); SIZE(ellip_t); SIZE(sph_xlate_t); SIZE(fpp_t);
	SIZE(avl_node_t); SIZE(avl_tree_t); SIZE(list_node_t); SIZE(list_t);
	SIZE(dr_t); SIZE(dr_cfg_t);
	OFF(dr_t, name); OFF(dr_t, dr); OFF(dr_t, type); OFF(dr_t, writable);
	OFF(dr_t, wide_type); OFF(dr_t, value); OFF(dr_t, count); OFF(dr_t, stride);
	OFF(dr_t, read_cb); OFF(dr_t, write_cb); OFF(dr_t, read_scalar_cb);
	OFF(dr_t, write_scalar_cb); OFF(dr_t, read_array_cb); OFF(dr_t, write_array_cb);
	OFF(dr_t, cb_userinfo);
	OFF(dr_cfg_t, writable); OFF(dr_cfg_t, count); OFF(dr_cfg_t, stride);
	OFF(dr_cfg_t, read_cb); OFF(dr_cfg_t, write_cb); OFF(dr_cfg_t, read_scalar_cb);
	OFF(dr_cfg_t, write_scalar_cb); OFF(dr_cfg_t, read_array_cb);
	OFF(dr_cfg_t, write_array_cb); OFF(dr_cfg_t, cb_userinfo);
	OFF(fpp_t, ellip); OFF(fpp_t, xlate); OFF(fpp_t, inv_xlate);
	OFF(fpp_t, allow_inv); OFF(fpp_t, dist); OFF(fpp_t, scale);
	return 0;
}
