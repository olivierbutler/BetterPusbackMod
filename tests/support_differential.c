#include <assert.h>
#include <inttypes.h>
#include <locale.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <XPLMUtilities.h>
#if IBM
#include <direct.h>
#endif

#ifdef BP_SUPPORT_ORACLE
#include <acfutils/acf_file.h>
#include <acfutils/avl.h>
#include <acfutils/conf.h>
#include <acfutils/crc64.h>
#include <acfutils/geom.h>
#include <acfutils/helpers.h>
#include <acfutils/icao2cc.h>
#include <acfutils/intl.h>
#include <acfutils/list.h>
#include <acfutils/math.h>
#include <acfutils/stat.h>
#else
#include "../src/support/aircraft_file.h"
#include "../src/support/avl.h"
#include "../src/support/config.h"
#include "../src/support/rng.h"
#include "../src/support/geom.h"
#include "../src/support/string_support.h"
#include "../src/support/fs.h"
#include "../src/support/icao_locale.h"
#include "../src/support/translate.h"
#include "../src/support/list.h"
#include "../src/support/math_support.h"
#endif

static void discard_log(const char *line) { (void)line; }
static void v2(vect2_t v) { printf("%a %a\n", v.x, v.y); }
static void v3(vect3_t v) { printf("%a %a %a\n", v.x, v.y, v.z); }
static void s(const char *v) { printf("%s\n", v != NULL ? v : "<null>"); }

static void geometry(void)
{
	const double angles[] = { -0.0, 0, 1e-14, -1e-14, 90, 180, 270,
	    359.99999999999994, 360, 720, -721, NAN, INFINITY };
	for (size_t i = 0; i < ARRAY_NUM_ELEM(angles); i++) {
		double a = angles[i];
		printf("%a\n", normalize_hdg(a));
		v2(hdg2dir(a));
		printf("%a\n", dir2hdg(hdg2dir(a)));
		for (size_t j = 0; j < ARRAY_NUM_ELEM(angles); j++) {
			double b = angles[j];
			if (is_valid_hdg(a) && is_valid_hdg(b))
				printf("%a %u\n", rel_hdg(a, b),
				    is_on_arc(a, b, 0, B_TRUE));
		}
	}
	assert(rel_hdg(360, 180) == -180);
	assert(!signbit(normalize_hdg(-0.0)));
	assert(isnan(dir2hdg(ZERO_VECT2)));
	assert(dir2hdg(VECT2(-1e-16, 1)) == normalize_hdg(360));
	for (int i = -90; i <= 90; i += 3) {
		for (int j = -180; j <= 180; j += 13) {
			geo_pos2_t p = GEO_POS2(i + (i == 90 ? 0 : .001), j);
			geo_pos3_t g = GEO2_TO_GEO3(p, 100.123);
			v3(geo2ecef_ft(g, &wgs84));
			v3(geo2ecef_mtr(g, &wgs84));
			geo_pos3_t sp = geo2sph(g, &wgs84);
			printf("%a %a %a\n", sp.lat, sp.lon, sp.elev);
			fpp_t proj = stereo_fpp_init(p, j, &wgs84, B_TRUE);
			v2(geo2fpp(GEO_POS2(-i, -j), &proj));
			proj = ortho_fpp_init(p, j, NULL, B_FALSE);
			v2(geo2fpp(GEO_POS2(i, -j), &proj));
			vect2_t a = VECT2(i, j), b = VECT2(j, -i);
			printf("%a %a %a\n", vect2_abs(a),
			    vect2_dist(a, b), vect2_dotprod(a, b));
			v2(vect2_rot(a, j));
			v2(vect2_mean(a, b));
			v2(vect2_add(a, b)); v2(vect2_sub(a, b));
			v2(vect2_neg(a)); v2(vect2_norm(a, B_TRUE));
			if (i != 0 || j != 0) v2(vect2_set_abs(a, 2));
			v2(vect2_scmul(a, .125));
			v2(vect2vect_isect(a, b, VECT2(0, 0),
			    VECT2(1, .00000000001), B_TRUE));
			vect3_t x = VECT3(i, j, .42), y = VECT3(j, i, 3.2);
			printf("%a %a\n", vect3_abs(x), vect3_dist(x, y));
			v3(vect3_add(x, y)); v3(vect3_sub(x, y));
			v3(vect3_set_abs(x, 2.5));
			for (unsigned axis = 0; axis < 3; axis++)
				v3(vect3_rot(x, j, axis));
			double roots[2] = { NAN, NAN };
			unsigned k = quadratic_solve(i, j, .1, roots);
			printf("%u %a %a %a %a %a\n", k, roots[0], roots[1],
			    fx_lin(j, 0, -1, 120, 3), clamp(i, 3, -2),
			    wavg(i, j, .125));
		}
	}
}

typedef struct { int key; list_node_t list; avl_node_t avl; } item_t;
static int compare(const void *a, const void *b)
{
	int x = ((const item_t *)a)->key, y = ((const item_t *)b)->key;
	return (x > y) - (x < y);
}
static void containers(void)
{
	item_t items[63] = {0};
	list_t l, r;
	avl_tree_t a;
	list_create(&l, sizeof(item_t), offsetof(item_t, list));
	list_create(&r, sizeof(item_t), offsetof(item_t, list));
	avl_create(&a, compare, sizeof(item_t), offsetof(item_t, avl));
	for (int i = 0; i < 63; i++) {
		items[i].key = (i * 43) % 63;
		list_insert_tail(i % 2 ? &l : &r, &items[i]);
		avl_add(&a, &items[i]);
	}
	list_move_tail(&l, &r);
	assert(list_count(&l) == 63 && list_count(&r) == 0);
	for (item_t *p = list_head(&l); p; p = list_next(&l, p))
		printf("list %d\n", p->key);
	while (list_count(&l)) {
		item_t *p = list_remove_head(&l);
		printf("head %d\n", p->key);
		if (list_count(&l)) {
			p = list_remove_tail(&l);
			printf("tail %d\n", p->key);
		}
	}
	list_destroy(&l); list_destroy(&r);
	for (int i = 0; i < 63; i += 3) {
		item_t query = {.key = i};
		item_t *p = avl_find(&a, &query, NULL);
		assert(p != NULL);
		avl_remove(&a, p);
		avl_add(&a, p);
		avl_remove(&a, p);
	}
	int last = -1;
	for (item_t *p = avl_first(&a); p; p = AVL_NEXT(&a, p)) {
		assert(p->key > last);
		printf("avl %d\n", p->key);
		last = p->key;
	}
	void *cookie = NULL;
	item_t *p;
	while ((p = avl_destroy_nodes(&a, &cookie)) != NULL)
		printf("destroy %d\n", p->key);
	avl_destroy(&a);
}

static FILE *fixture(const char *content)
{
	FILE *fp = tmpfile();
	assert(fp != NULL);
	assert(fputs(content, fp) >= 0);
	rewind(fp);
	return fp;
}
static void configuration(void)
{
	FILE *fp = fixture(" # comment\r\nZ=first\nA = hello -- world\n"
	    "z = last\n\tTAB\t= a\tb\nunknown`AAEC/w==\n"
	    "escape %= %20x%23%25%60%20\nint=123junk\n"
	    "bool=yes\nfloat=nan\nprecise=1.234567890123456\n"
	    "x=y`aGVsbG8=\n");
	int err = -3;
	conf_t *c = conf_read(fp, &err);
	assert(c != NULL && err == -3);
	fclose(fp);
	const char *v = NULL;
	assert(conf_get_str(c, "Z", &v) && strcmp(v, "last") == 0);
	const char *keys[] = {"z", "a", "tab", "escape", "unknown", "x=y"};
	for (size_t i = 0; i < ARRAY_NUM_ELEM(keys); i++) {
		v = "unchanged";
		printf("%u ", conf_get_str(c, keys[i], &v)); s(v);
	}
	int i = 9; bool_t b = B_FALSE; double d = 0; float f = 0;
	assert(conf_get_i(c, "int", &i) && i == 123);
	assert(conf_get_b(c, "bool", &b) && b);
	assert(conf_get_d(c, "precise", &d));
	assert(conf_get_f(c, "float", &f) && isnan(f));
	assert(!conf_get_i(c, "missing", &i) && i == 123);
	printf("values %d %u %a %a\n", i, b, d, f);
	conf_set_str(c, "Z", NULL);
	conf_set_str(c, "escaped", " #\t% ` ");
	conf_set_b(c, "B", B_FALSE);
	conf_set_d(c, "D", d);
	conf_set_f(c, "F", -0.1234567f);
	conf_set_i(c, "I", -20);
	fp = tmpfile(); assert(fp != NULL && conf_write(c, fp));
	rewind(fp);
	char line[4096];
	while (fgets(line, sizeof(line), fp)) fputs(line, stdout);
	rewind(fp);
	conf_t *roundtrip = conf_read(fp, &err);
	assert(roundtrip != NULL && conf_get_str(roundtrip, "escaped", &v));
	assert(strcmp(v, " #\t% ` ") == 0);
	fclose(fp);
	conf_free(c); conf_free(roundtrip);
	fp = fixture("# first\n\n--\nkey=value\n");
	assert(conf_read(fp, &err) == NULL && err == 3);
	printf("error %d\n", err);
	fclose(fp);
}

static void strings_rng(void)
{
	const char *inputs[] = {"", "a", "a::b::::c::", "::", "::A", "A::"};
	for (size_t i = 0; i < ARRAY_NUM_ELEM(inputs); i++) {
		for (int skip = 0; skip < 2; skip++) {
			size_t n;
			char **parts = strsplit(inputs[i], "::", skip, &n);
			printf("split %zu\n", n);
			for (size_t j = 0; j < n; j++) s(parts[j]);
			free_strlist(parts, n);
		}
	}
	char q[] = "%23%25%zz%20%60"; unescape_percent(q); s(q);
	char dest[5]; lacf_strlcpy(dest, "abcdefg", sizeof(dest)); s(dest);
	char *path = mkpathname("one//two", "three\\four/", "", NULL);
	s(path); lacf_free(path);
	char *formatted = NULL; size_t len = 0;
	append_format(&formatted, &len, "%s:%d", "prefix", 123);
	append_format(&formatted, &len, " %0.3f", .125);
	s(formatted); lacf_free(formatted);
	crc64_init();
	for (uint64_t seed = 0; seed < 8; seed++) {
		crc64_srand(seed);
		for (unsigned j = 0; j < 100; j++)
			printf("%016" PRIx64 "\n", crc64_rand());
	}
	const char *codes[] = {"EDDF", "KSEA", "BGTL", "LFPG", "PHLI",
	    "YSSY", "EGLL", "RJTT", "ZZZZ", "Q123", "L1AB"};
	for (size_t i = 0; i < ARRAY_NUM_ELEM(codes); i++) {
		s(icao2cc(codes[i])); s(icao2lang(codes[i]));
	}
	for (int i = -1; i < 32; i++) s(acfutils_xplang2code(i));
}

static void aircraft(const char *file)
{
	FILE *fp = fopen(file, "wb"); assert(fp != NULL);
	fputs("I\n1200 Version\nACF\nPROPERTIES_BEGIN\nP a 1.125\n"
	    "P b text with spaces\nPROPERTIES_END\n", fp); fclose(fp);
	acf_file_t *acf = acf_file_read(file); assert(acf != NULL);
	printf("acf %d\n", acf_file_get_version(acf));
	s(acf_prop_find(acf, "a")); s(acf_prop_find(acf, "b"));
	s(acf_prop_find(acf, "absent")); acf_file_free(acf);
	fp = fopen(file, "wb"); assert(fp != NULL);
	fputs("I\n1100 Version\nACF\nPROPERTIES_BEGIN\nP a 1\nP a 2\n",
	    fp); fclose(fp);
	assert(acf_file_read(file) == NULL);
	assert(remove_file(file, B_FALSE));
	assert(!file_exists(file, NULL));
	assert(remove_file(file, B_TRUE));
}

static void filesystem(const char *fixture_path)
{
	char *folder = sprintf_alloc("%s-dir", fixture_path);
	char *nested = mkpathname(folder, "nested", NULL);
	assert(create_directory_recursive(nested));
	bool_t dir = B_FALSE;
	assert(file_exists(nested, &dir) && dir);
	assert(create_directory_recursive(nested));
	char *child = mkpathname(nested, "file.txt", NULL);
	FILE *fp = fopen(child, "wb"); assert(fp != NULL);
	assert(fputs("data", fp) >= 0);
	fclose(fp);
	assert(file_exists(child, &dir) && !dir);
	struct stat st;
	assert(stat(child, &st) == 0 && st.st_size == 4);
	DIR *listing = opendir(nested); assert(listing != NULL);
	unsigned found = 0;
	struct dirent *entry;
	while ((entry = readdir(listing)) != NULL)
		if (!strcmp(entry->d_name, "file.txt")) found++;
	closedir(listing);
	assert(found == 1 && remove_file(child, B_FALSE));
	assert(rmdir(nested) == 0 && rmdir(folder) == 0);
	free(folder); lacf_free(nested); lacf_free(child);
	printf("filesystem %u\n", found);
}

static void translations(const char *path, const char *keys)
{
	assert(acfutils_xlate_init(path));
	FILE *fp = fopen(keys, "rb"); assert(fp != NULL);
	char line[16384];
	while (fgets(line, sizeof(line), fp)) {
		size_t len = strlen(line);
		assert(len > 0 && line[len-1] == '\n');
		line[len-1] = 0;
		/* Input is hex so embedded newlines are not lost. */
		char key[8192];
		assert((len-1) % 2 == 0);
		for (size_t i = 0; i < (len-1)/2; i++) {
			unsigned value;
			assert(sscanf(line + i*2, "%2x", &value) == 1);
			key[i] = (char)value;
		}
		key[(len-1)/2] = 0;
		const unsigned char *p = (const unsigned char *)_(key);
		for (; *p; p++) printf("%02x", *p);
		putchar('\n');
	}
	fclose(fp); acfutils_xlate_fini();
}

int main(int argc, char **argv)
{
	setlocale(LC_ALL, "C");
	log_init(discard_log, "test");
	if (argc == 3) {
		translations(argv[1], argv[2]);
		return 0;
	}
	assert(argc == 2);
	printf("abi %zu %zu %zu %zu %zu %zu %zu\n",
	    sizeof(bool_t), sizeof(vect2_t), sizeof(vect3_t), sizeof(fpp_t),
	    sizeof(ellip_t), sizeof(list_t), sizeof(avl_tree_t));
	geometry(); containers(); strings_rng(); configuration(); aircraft(argv[1]);
	filesystem(argv[1]);
	return 0;
}
