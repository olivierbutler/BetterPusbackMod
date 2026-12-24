/* CDDL-1.0; standalone B1 parser tests and export harness. */
#include "../src/airport_catalog/catalog_types.hpp"
#include <cassert>
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <memory>
#include <string>
#include <algorithm>
#ifdef BPB_TEST_ADAPTER
#include "../src/airport_catalog/catalog_owner.hpp"
extern "C" uint32_t b1_gate_hash(const char *, const char *, double, double, double);
#endif

using namespace bpapt;
using File = std::unique_ptr<FILE, int (*)(FILE *)>;
static File source(const std::string &bytes) {
    File f(std::tmpfile(), std::fclose);
    assert(f && std::fwrite(bytes.data(), 1, bytes.size(), f.get()) == bytes.size());
    std::rewind(f.get());
    return f;
}
static void apt(const std::string &s, Airports &a) {
    auto f = source(s);
    std::string error;
    assert(parse_apt(f.get(), a, error));
}
static CifpFacts cifp(const std::string &s) {
    auto f = source(s);
    std::string error;
    CifpFacts facts;
    assert(parse_cifp(f.get(), facts, error));
    return facts;
}
static std::string approach(const std::string &id, const std::string &gpa) {
    std::string s = "APPCH:,,,,RW" + id;
    for (int i = 5; i <= 28; ++i) s += ',';
    return s + gpa + '\n';
}
static void unit_tests() {
    const std::string row = "100 45 1 0 0 0 0 0 9 40 -100 0 0 0 0 0 0 27T 40 -99.99 0 0\n";
    Airports a;
    apt("I\r\n1100 XP11\r\n1 100.5 0 0 abcdefgh ABC\r\n1302 datum_lat 50\n" + row +
        "1302 datum_lon 179.9999997\n1302 datum_lat -0.0000001\n1302 icao_code K123\n"
        "1302 icao_code IABC\n1300 0 -0.0000001 359.999 gate all Alpha   Beta\n"
        "1300 1 1 90 gate all Alpha Beta\n1300 0 -0.0000001 -360 misc all alpha Beta\n"
        "1300 0 0 0 gate all 123456789012345678901234567890\n"
        "1300 2 2 20 gate all 123456789012345678901234567890 suffix\n"
        "15 1 1 1 Old ramp\n1300 91 0 0 gate all InvalidFirst\n"
        "1300 1 1 90 hangar all InvalidFirst\n"
        "16 0 0 0 SEAPLANE\n" + row +
        "1 0 0 0 INVALID invalid\n" + row + "1302 datum_lat 91\n99\n", a);
    assert(a.size() == 1 && a.count("ABCDEFG"));
    auto &arpt = a.at("ABCDEFG");
    assert(arpt.icao == "K123" && arpt.lat == -0.0000001 && arpt.runways[0].ends[0].id == "09");
    assert(arpt.ramps.size() == 5);
    apt("I\n1200 test\n1 20 0 0 ABCDEFG Default\n" + row +
        "1300 0 0 0 gate all Default-only\n", a);
    assert(a.at("ABCDEFG").ramps.size() == 5);
    Facts f;
    f["ABCDEFG"] = cifp(approach("9", "-1000") + "RWY: RW09,0,0,100,0,0,0,199\n");
    QueryImage img;
    std::string err;
    assert(project_catalog(a, f, img, err) && img.airports.empty());
    f["ABCDEFG"] = cifp(approach("09", "-1000") + approach("09", "-300.125") +
        "RWY: RW09,0,0,200,0,0,0,199\nRWY:RW09,0,0,300,0,0,0,200\n");
    const auto &o = f.at("ABCDEFG").overrides.at("09");
    assert(o.gpa == double(float(3.00125)) && o.tch == 199 && o.elev_ft == 300);
    assert(project_catalog(a, f, img, err) && img.airports.size() == 1 && img.ramps.size() == 4);
    const auto &v = img.airports[0];
    assert(v.source_tile_lat == -1 && v.source_tile_lon == 179 && v.lat == 0 && std::signbit(v.lat));
    assert(v.lon == 180 && v.elev_ft == 100);
    assert(img.ramps[0].lat == 0 && std::strcmp(img.ramps[0].name, "123456789012345678901234567890") == 0);
    assert(img.ramps[1].heading == 0 && std::signbit(img.ramps[1].lon));
    assert(cifp("APPCH:\n").has_approach && !cifp(" APPCH:\n").has_approach);
    // Two exceptional but defined legacy facts that the cache codec must
    // retain: tiny negative float GPA divides to zero, and unknown TELEV
    // can be restored by a RWY record before the legacy writer runs.
    const auto tiny = cifp(approach("09", "-1e-44"));
    assert(tiny.overrides.at("09").has_gpa && tiny.overrides.at("09").gpa == 0);
    Airports unknown;
    apt("I\n1200 test\n1 100 0 0 NANFIELD Test\n"
        "100 45 1 0 0 0 0 0 09 40 -100 0 0 0 0 0 0 27 40 -99.99 0 0 "
        "GPA1:0 GPA2:0 TCH1:50 TCH2:50 TELEV1:nan TELEV2:100\n", unknown);
    assert(std::isnan(unknown.at("NANFIEL").runways[0].ends[0].elev_ft));
    Facts repair;
    repair["NANFIEL"] = cifp(approach("09", "-300") + "RWY:RW09,0,0,100,0,0,0,50\n");
    assert(project_catalog(unknown, repair, img, err) && img.airports.size() == 1);
    auto huge = source(std::string(1024 * 1024 + 1, 'a'));
    assert(!parse_apt(huge.get(), a, err) && a.size() == 1);
    auto broken = source(std::string("APPCH:\0", 7));
    CifpFacts old = f.at("ABCDEFG");
    assert(!parse_cifp(broken.get(), old, err) && old.has_approach);
    std::puts("B1 parser unit tests passed");
}

// Textual, exact double export for comparison against the C legacy oracle.
static void dump(const bp_airport_view_t &a, const QueryImage &image) {
    std::printf("A\t%s\t%s\t%a\t%a\t%a\n", a.ident, a.icao, a.lat, a.lon, a.elev_ft);
    for (uint32_t i = 0; i < a.ramp_count; ++i) {
        const auto &r = image.ramps[a.first_ramp + i];
        std::printf("R\t%s\t%a\t%a\t%a", r.name, r.lat, r.lon, r.heading);
#ifdef BPB_TEST_ADAPTER
        std::printf("\t%08x", unsigned(b1_gate_hash(a.icao[0] ? a.icao : a.ident,
            r.name, r.lat, r.lon, r.heading)));
#endif
        std::puts("");
    }
}

#ifdef BPB_TEST_ADAPTER
static void visit(const bp_airport_view_t *a, void *db) {
    std::printf("A\t%s\t%s\t%a\t%a\t%a\n", a->ident, a->icao, a->lat, a->lon, a->elev_ft);
    for (uint32_t i = 0; i < a->ramp_count; ++i) {
        bp_ramp_view_t r;
        assert(bp_airport_catalog_get_ramp(static_cast<bp_airport_catalog_t *>(db), a->first_ramp + i, &r));
        std::printf("R\t%s\t%a\t%a\t%a\t%08x\n", r.name, r.lat, r.lon, r.heading,
            unsigned(b1_gate_hash(a->icao[0] ? a->icao : a->ident, r.name, r.lat, r.lon, r.heading)));
    }
}
#endif

int main(int argc, char **argv) {
    if (argc == 1) { unit_tests(); return 0; }
    Airports a;
    Facts f;
    std::string err;
    // Arguments: custom/default APT paths, then --facts ident path pairs.
    int i = 1;
    for (; i < argc && std::strcmp(argv[i], "--facts"); ++i) {
        File file(std::fopen(argv[i], "rb"), std::fclose);
        if (!file || !parse_apt(file.get(), a, err)) { std::cerr << err << '\n'; return 1; }
        if (!err.empty()) std::cerr << err << '\n';
        if (std::fclose(file.release())) return 1;
    }
    for (++i; i + 1 < argc; i += 2) {
        File file(std::fopen(argv[i + 1], "rb"), std::fclose);
        if (!file || !parse_cifp(file.get(), f[argv[i]], err)) { std::cerr << err << '\n'; return 1; }
        if (!err.empty()) std::cerr << err << '\n';
        if (std::fclose(file.release())) return 1;
    }
    QueryImage image;
    if (!project_catalog(a, f, image, err)) { std::cerr << err << '\n'; return 1; }
    for (const auto &v : image.airports) {
        std::printf("T\t%d\t%d\n", v.source_tile_lat, v.source_tile_lon);
        dump(v, image);
    }
#ifdef BPB_TEST_ADAPTER
    std::unique_ptr<bp_airport_catalog_t, void (*)(bp_airport_catalog_t *)>
        owner(adopt_image(std::move(image), err), bp_airport_catalog_destroy);
    if (!owner) { std::cerr << err << '\n'; return 1; }
    char mode;
    double lat, lon;
    while (std::scanf(" %c %lf %lf", &mode, &lat, &lon) == 3) {
        assert(mode == 'Q');
        std::printf("Q\t%a\t%a\n", lat, lon);
        assert(bp_airport_catalog_visit_near(owner.get(), lat, lon, visit, owner.get()));
    }
#endif
}
