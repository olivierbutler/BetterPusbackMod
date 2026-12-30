#include "trace.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <climits>
#include <thread>
#if defined(__MINGW32__) && !defined(_GLIBCXX_HAS_GTHREADS)
#define MINGW_STDTHREAD_NO_STDLIB_REDEFINITION
#include <mingw.thread.h>
#undef MINGW_STDTHREAD_NO_STDLIB_REDEFINITION
#endif
#include <sys/stat.h>
#include <fcntl.h>
#if defined(_WIN32)
#include <io.h>
#else
#include <unistd.h>
#endif
#include <cerrno>
#include <ctime>

#ifndef BP_TRACE_BUILD_ID
#define BP_TRACE_BUILD_ID "unversioned-test"
#endif

namespace {
#ifndef BP_TRACE_QUEUE_SIZE
constexpr unsigned capacity = 256;
#else
constexpr unsigned capacity = BP_TRACE_QUEUE_SIZE;
#endif
#ifndef BP_TRACE_FILE_BYTES
constexpr long file_limit = 64L * 1024 * 1024;
#else
constexpr long file_limit = BP_TRACE_FILE_BYTES;
#endif
#ifndef BP_TRACE_ARM_BYTES
constexpr uint64_t arm_limit = 256ULL * 1024 * 1024;
#else
constexpr uint64_t arm_limit = BP_TRACE_ARM_BYTES;
#endif
static_assert(capacity >= 2 && (capacity & (capacity - 1)) == 0,
    "The SPSC queue size must be a power of two");
static_assert(file_limit >= 16384, "Reserve space for headers and a bounded row");

struct Snapshot {
    uint64_t frame, stream, arm;
    bp_telemetry_sample_t sample;
    bp_trace_observation_t observation;
    char directory[1024], version[64], tug[128];
    char step[64], segment[32], fault[192];
};

Snapshot queue[capacity];
std::atomic<unsigned> head(0), tail(0);
std::atomic<bool> stopping(false);
std::atomic<uint64_t> closed_stream(0), published_status(0);
#if defined(__MINGW32__) && !defined(_GLIBCXX_HAS_GTHREADS)
mingw_stdthread::thread writer;
#else
std::thread writer;
#endif
bool enabled = false;
bool frame_open = false;
uint64_t frame = 0, stream = 1, arm = 0;
unsigned dropped = 0;
int route_owner = 0;
bp_trace_observation_t observation;

template<size_t N> bool copy(char (&out)[N], const char *in)
{
    int n = std::snprintf(out, N, "%s", in != nullptr ? in : "");
    return n >= 0 && static_cast<size_t>(n) < N;
}

void status(uint64_t generation, int value)
{
    published_status.store((generation << 8) | value, std::memory_order_release);
}

bool directory(const char *path)
{
    struct stat s;
    if (stat(path, &s) == 0)
        return (s.st_mode & S_IFMT) == S_IFDIR;
#if defined(_WIN32)
    return mkdir(path) == 0;
#else
    return mkdir(path, 0755) == 0;
#endif
}

FILE *open_exclusive(const char *path)
{
    /* msvcrt.dll does not support fopen's C11 "x" mode. */
#if defined(_WIN32)
    int fd = _open(path, _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY,
        _S_IREAD | _S_IWRITE);
    if (fd < 0) return nullptr;
    FILE *fp = _fdopen(fd, "wb");
#else
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0666);
    if (fd < 0) return nullptr;
    FILE *fp = fdopen(fd, "w");
#endif
    if (fp == nullptr) {
        int error = errno;
#if defined(_WIN32)
        _close(fd);
#else
        close(fd);
#endif
        errno = error;
    }
    return fp;
}

void text(FILE *fp, const char *s)
{
    std::fputc('"', fp);
    for (; *s; ++s) {
        if (*s == '"') std::fputc('"', fp);
        std::fputc(*s, fp);
    }
    std::fputc('"', fp);
}

#define SAMPLE_COLUMNS(X) \
    X(sim_time_s) X(step) X(segment_backward) X(segment_end_distance_m) \
    X(segment_end_heading_deg) X(segment_radius_m) X(aircraft_x_m) \
    X(aircraft_z_m) X(aircraft_heading_deg) X(aircraft_speed_mps) \
    X(aircraft_yaw_rate_dps) X(tug_x_m) X(tug_z_m) X(tug_heading_deg) \
    X(tug_speed_mps) X(tug_steer_deg) X(nosewheel_steer_deg) \
    X(route_steer_cmd_deg) X(nosewheel_steer_request_deg) \
    X(target_speed_raw_mps) X(target_speed_limited_mps) X(applied_force_n) \
    X(force_limit_n) X(frame_dt_s) X(motion_factor) X(motion_limit_mps) \
    X(motion_requested_force_n) X(motion_distance_m) X(motion_decel_mps2) \
    X(motion_reaction_s) X(left_brake_ratio) X(right_brake_ratio) \
    X(parking_brake_set) X(route_reference_x_m) X(route_reference_z_m) \
    X(route_cross_track_m) X(route_heading_error_deg)
#define OBS_COLUMNS(X) \
    X(heading_delta) X(body_p) X(body_q) X(body_r) X(heading_write_delta) \
    X(own_axial_force) X(own_yaw_moment) X(route_mis_hdg) X(route_rhdg) \
    X(route_steer) X(route_speed) X(tug_hdg_before_run) \
    X(tug_hdg_after_run) X(tug_hdg_after_anchor) X(tug_speed_before_run) \
    X(tug_speed_after_run) X(tug_speed_after_anchor) X(tug_steer_target) \
    X(tug_steer_dt) X(segment_start_x) X(segment_start_z) X(segment_start_hdg) \
    X(segment_end_x) X(segment_end_z) X(wheelbase) X(nose_gear_z) \
    X(route_line_x) X(route_line_z) X(route_line_hdg) X(route_fixed_x) \
    X(route_fixed_z) X(nosewheel_actual_deg)

FILE *open_file(const Snapshot &s)
{
    char parent[1200], path[1400], stamp[64];
    std::snprintf(parent, sizeof(parent), "%s/Output/BetterPushback", s.directory);
    if (!directory(parent)) return nullptr;
    std::snprintf(parent, sizeof(parent), "%s/Output/BetterPushback/telemetry", s.directory);
    if (!directory(parent)) return nullptr;
    time_t now = time(nullptr);
    struct tm tm;
#if defined(_WIN32)
    localtime_s(&tm, &now);
#else
    localtime_r(&now, &tm);
#endif
    std::strftime(stamp, sizeof(stamp), "%Y%m%d_%H%M%S", &tm);
    FILE *fp = nullptr;
    /* Exclusive creation preserves earlier captures, including after reload. */
    for (unsigned n = 0; n < 10000; ++n) {
        std::snprintf(path, sizeof(path), "%s/trace_%s_%u.csv", parent, stamp, n);
        fp = open_exclusive(path);
        if (fp != nullptr || errno != EEXIST) break;
    }
    if (fp == nullptr) return nullptr;
    std::fprintf(fp, "# bpb_trace_schema,2\n# plugin_version,"); text(fp, s.version);
    std::fprintf(fp, "\n# trace_source_id,%s", BP_TRACE_BUILD_ID);
    std::fprintf(fp, "\n# tug_name,"); text(fp, s.tug);
    std::fprintf(fp, "\n# cadence,one row per processed BPB flightloop\n"
        "# unavailable,empty numeric cells\nframe,stream,arm");
#define HEADER(n) std::fprintf(fp, "," #n);
    SAMPLE_COLUMNS(HEADER)
    OBS_COLUMNS(HEADER)
    std::fprintf(fp, ",route_overcorrecting,route_owner,step_before,orientation_writes,force_writes,force_replacements");
#undef HEADER
    for (unsigned i = 0; i < 4; ++i) std::fprintf(fp, ",q_before_%u", i);
    for (unsigned i = 0; i < 4; ++i) std::fprintf(fp, ",q_written_%u", i);
    std::fprintf(fp, ",step_name,segment_type,motion_fault_reason,nose_gear_index");
    for (unsigned i = 0; i < BP_TRACE_GEAR_SLOTS; ++i)
        std::fprintf(fp, ",gear_on_ground_%u", i);
    std::fprintf(fp, ",nose_gear_leg_m,nose_gear_deflection_m,nose_gear_vertical_force_n"
        ",own_pitch_moment_nm,tug_weight_force_n");
    static const char *const names[] = {"guard", "towbar", "force"};
    static_assert(sizeof(names) / sizeof(*names) == BP_TRACE_GEAR_SOURCES,
        "Gear contact columns must match the source enum");
    for (const char *name : names)
        std::fprintf(fp, ",%s_contact_reads,%s_contact_missing,%s_contact",
            name, name, name);
    std::fputc('\n', fp);
    return fp;
}

void number(FILE *fp, double n)
{
    std::fputc(',', fp);
    if (std::isfinite(n)) std::fprintf(fp, "%.12g", n);
}

void run()
{
    FILE *fp = nullptr;
    uint64_t current_stream = 0, current_arm = 0, bytes = 0;
    long length = 0;
    auto flushed = std::chrono::steady_clock::now();
    auto close_file = [&]() {
        if (fp != nullptr) {
            if (std::fclose(fp) != 0) status(current_arm, BP_TRACE_IO_ERROR);
            fp = nullptr;
        }
    };
    for (;;) {
        unsigned t = tail.load(std::memory_order_relaxed);
        if (t == head.load(std::memory_order_acquire)) {
            uint64_t closed = closed_stream.load(std::memory_order_acquire);
            bool stop = stopping.load(std::memory_order_acquire);
            /* An enqueue preceding close/stop must be drained, even if it
             * raced with the first empty observation. */
            if (t != head.load(std::memory_order_acquire)) continue;
            if (fp != nullptr && current_stream <= closed) {
                close_file();
                if ((published_status.load() & 255) == BP_TRACE_RECORDING)
                    status(current_arm, BP_TRACE_ARMED);
            }
            if (stop) break;
            if (fp != nullptr && std::chrono::steady_clock::now() - flushed >
                std::chrono::seconds(1)) {
                if (std::fflush(fp) != 0) { status(current_arm, BP_TRACE_IO_ERROR); close_file(); }
                flushed = std::chrono::steady_clock::now();
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            continue;
        }
        Snapshot s = queue[t % capacity];
        tail.store(t + 1, std::memory_order_release);
        if (s.stream != current_stream) {
            close_file();
            current_stream = s.stream;
            if (s.arm != current_arm) { current_arm = s.arm; bytes = 0; }
            length = 0;
            if (bytes + 8192 >= arm_limit) status(current_arm, BP_TRACE_LIMIT);
            else {
                fp = open_file(s);
                status(current_arm, fp != nullptr ? BP_TRACE_RECORDING : BP_TRACE_IO_ERROR);
            }
        }
        if (fp == nullptr) continue;
        /* Reserve more than the maximum bounded row/trailer before writing. */
        if (std::ftell(fp) + 8192 >= file_limit || bytes + 8192 >= arm_limit) {
            std::fprintf(fp, "# trace_stopped,size_limit\n");
            status(current_arm, BP_TRACE_LIMIT);
            close_file();
            continue;
        }
        std::fprintf(fp, "%llu,%llu,%llu", static_cast<unsigned long long>(s.frame),
            static_cast<unsigned long long>(s.stream), static_cast<unsigned long long>(s.arm));
#define SAMPLE(n) number(fp, s.sample.n);
        SAMPLE_COLUMNS(SAMPLE)
#undef SAMPLE
#define OBS(n) number(fp, s.observation.n);
        OBS_COLUMNS(OBS)
#undef OBS
        number(fp, s.observation.route_overcorrecting);
        number(fp, s.observation.route_owner);
        number(fp, s.observation.step_before);
        number(fp, s.observation.orientation_writes);
        number(fp, s.observation.force_writes);
        number(fp, s.observation.force_replacements);
        for (double n : s.observation.q_before) number(fp, n);
        for (double n : s.observation.q_written) number(fp, n);
        std::fputc(',', fp); text(fp, s.step);
        std::fputc(',', fp); text(fp, s.segment);
        std::fputc(',', fp); text(fp, s.fault);
        number(fp, s.observation.nose_gear_index);
        for (double contact : s.observation.gear_on_ground) number(fp, contact);
        number(fp, s.observation.nose_gear_leg_m);
        number(fp, s.observation.nose_gear_deflection_m);
        number(fp, s.observation.nose_gear_vertical_force_n);
        number(fp, s.observation.own_pitch_moment);
        number(fp, s.observation.tug_weight_force_n);
        for (const auto &read : s.observation.gear_read) {
            number(fp, read.reads);
            number(fp, read.missing);
            number(fp, read.contact);
        }
        std::fputc('\n', fp);
        long next = std::ftell(fp);
        if (std::ferror(fp) || next < 0) { status(current_arm, BP_TRACE_IO_ERROR); close_file(); continue; }
        bytes += static_cast<unsigned long>(next - length);
        length = next;
        if (length >= file_limit || bytes >= arm_limit) {
            std::fprintf(fp, "# trace_stopped,size_limit\n");
            status(current_arm, BP_TRACE_LIMIT);
            close_file();
        }
        if (fp != nullptr && std::chrono::steady_clock::now() - flushed >
            std::chrono::seconds(1)) {
            if (std::fflush(fp) != 0) { status(current_arm, BP_TRACE_IO_ERROR); close_file(); }
            flushed = std::chrono::steady_clock::now();
        }
    }
    close_file();
}
}

int bp_trace_set_enabled(int value)
{
    if (!value) { bp_trace_reset(); return 0; }
    if (enabled) return 1;
    if (!writer.joinable()) {
        try {
            stopping.store(false);
#if defined(__MINGW32__) && !defined(_GLIBCXX_HAS_GTHREADS)
            writer = mingw_stdthread::thread(run);
#else
            writer = std::thread(run);
#endif
        }
        catch (...) { status(arm, BP_TRACE_WORKER_ERROR); return 0; }
    }
    ++arm;
    enabled = true;
    return 1;
}

int bp_trace_enabled(void) { return enabled; }
int bp_trace_status(void)
{
    uint64_t s = published_status.load(std::memory_order_acquire);
    if (!enabled)
        return (s >> 8 == arm && (s & 255) == BP_TRACE_WORKER_ERROR) ?
            BP_TRACE_WORKER_ERROR : BP_TRACE_OFF;
    return s >> 8 == arm ? static_cast<int>(s & 255) : BP_TRACE_ARMED;
}
int bp_trace_dropped(void) { return dropped > INT_MAX ? INT_MAX : static_cast<int>(dropped); }
void bp_trace_end(void) { frame_open = false; closed_stream.store(stream++, std::memory_order_release); }
void bp_trace_reset(void) { enabled = false; bp_trace_end(); }
void bp_trace_shutdown(void)
{
    bp_trace_reset();
    stopping.store(true, std::memory_order_release);
    if (writer.joinable()) writer.join();
}

void bp_trace_begin(void)
{
    ++frame;
    frame_open = enabled;
    if (!enabled) return;
    observation = {};
#define UNAVAILABLE(n) observation.n = NAN;
    OBS_COLUMNS(UNAVAILABLE)
#undef UNAVAILABLE
    observation.orientation_writes = observation.force_writes = 0;
    observation.force_replacements = 0;
    observation.route_overcorrecting = observation.step_before = -1;
    observation.route_owner = -1;
    route_owner = 0;
    observation.heading_write_delta = observation.own_axial_force = observation.own_yaw_moment = 0;
    for (double &v : observation.q_before) v = NAN;
    for (double &v : observation.q_written) v = NAN;
    observation.nose_gear_index = observation.nose_gear_leg_m = NAN;
    observation.nose_gear_deflection_m = observation.nose_gear_vertical_force_n = NAN;
    observation.own_pitch_moment = observation.tug_weight_force_n = NAN;
    for (double &v : observation.gear_on_ground) v = NAN;
    for (auto &read : observation.gear_read) read.contact = NAN;
}

void bp_trace_gear_contact(bp_trace_gear_source_t source, int count, const int *value)
{
    if (!frame_open || static_cast<unsigned>(source) >= BP_TRACE_GEAR_SOURCES) return;
    auto &read = observation.gear_read[source];
    ++read.reads;
    if (count != 1 || value == nullptr) {
        ++read.missing;
        return;
    }
    // Keep the first loss even if a later read in this frame sees contact again.
    if (!std::isfinite(read.contact) || read.contact == 1)
        read.contact = *value;
}
bp_trace_observation_t *bp_trace_observation(void) { return &observation; }
void bp_trace_route(double mis, double rhdg, int oc, double steer, double speed,
    double line_x, double line_z, double line_hdg, double fixed_x, double fixed_z)
{
    if (!enabled) return;
    observation.route_mis_hdg = mis; observation.route_rhdg = rhdg;
    observation.route_overcorrecting = oc;
    observation.route_owner = route_owner;
    observation.route_steer = steer; observation.route_speed = speed;
    observation.route_line_x = line_x; observation.route_line_z = line_z;
    observation.route_line_hdg = line_hdg;
    observation.route_fixed_x = fixed_x; observation.route_fixed_z = fixed_z;
}
void bp_trace_route_owner(int aircraft) { route_owner = aircraft; }
void bp_trace_orientation(double delta, const double q[4])
{
    if (!enabled) return;
    observation.heading_write_delta += delta; ++observation.orientation_writes;
    std::memcpy(observation.q_written, q, sizeof(observation.q_written));
}
void bp_trace_force(double axial, double yaw)
{
    if (!enabled) return;
    observation.own_axial_force += axial; observation.own_yaw_moment += yaw;
    ++observation.force_writes;
}
void bp_trace_steering(double target, double dt)
{
    if (!enabled) return;
    observation.tug_steer_target = target; observation.tug_steer_dt = dt;
}
void bp_trace_force_clear(void)
{
    if (!enabled) return;
    observation.own_axial_force = observation.own_yaw_moment = 0;
    ++observation.force_replacements;
}
void bp_trace_submit(const char *xpdir, const char *version, const char *tug,
    const bp_telemetry_sample_t *sample)
{
    if (!enabled || !frame_open || sample == nullptr) return;
    frame_open = false;
    unsigned h = head.load(std::memory_order_relaxed);
    if (h - tail.load(std::memory_order_acquire) >= capacity) {
        if (dropped < UINT_MAX) ++dropped;
        return;
    }
    Snapshot &s = queue[h % capacity];
    s.frame = frame; s.stream = stream; s.arm = arm;
    s.sample = *sample; s.observation = observation;
    bool valid = copy(s.directory, xpdir) && copy(s.version, version) && copy(s.tug, tug);
    valid = copy(s.step, sample->step_name) && copy(s.segment, sample->segment_type) &&
        copy(s.fault, sample->motion_fault_reason) && valid;
    if (!valid) { if (dropped < UINT_MAX) ++dropped; return; }
    /* No borrowed strings or SDK-owned pointers cross the worker boundary. */
    s.sample.step_name = s.sample.segment_type = s.sample.motion_fault_reason = nullptr;
    head.store(h + 1, std::memory_order_release);
}

/* P5 include/diagnostic adaptation by wahltho (2026). */
