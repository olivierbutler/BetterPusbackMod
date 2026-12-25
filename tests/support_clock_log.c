#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static int sequence;
#if IBM
#include <windows.h>
static BOOL WINAPI fixture_qpf(LARGE_INTEGER *freq)
{
	freq->QuadPart = 10000000;
	return TRUE;
}
static BOOL WINAPI fixture_qpc(LARGE_INTEGER *value)
{
	printf("clock qpc\n");
	value->QuadPart = 12345678900LL + sequence++ * 1000001;
	return TRUE;
}
#define QueryPerformanceFrequency fixture_qpf
#define QueryPerformanceCounter fixture_qpc
#else
static int fixture_clock_gettime(clockid_t clock, struct timespec *ts)
{
	printf("clock %s\n", clock == CLOCK_REALTIME ? "real" : "mono");
	ts->tv_sec = 1712345678L + sequence++;
	ts->tv_nsec = 123456789;
	return 0;
}
#define clock_gettime fixture_clock_gettime
#endif
#ifdef BP_SUPPORT_ORACLE
#include <acfutils/time.h>
#include <acfutils/log.h>
#else
#include "../src/support/clock.h"
#endif
#undef clock_gettime
#if IBM
#undef QueryPerformanceFrequency
#undef QueryPerformanceCounter
#endif

static unsigned log_count;
static void check_log(const char *line)
{
	assert(strlen(line) >= 20 && line[19] == ' ');
	assert(line[strlen(line)-1] == '\n');
	printf("%s", line + 20);
	log_count++;
}

int main(void)
{
	printf("%llu\n", (unsigned long long)microclock());
	printf("%llu\n", (unsigned long long)nanoclock());
	printf("%llu\n", (unsigned long long)microclock());
	assert(sequence == 3);
	printf("%lld %a\n", (long long)SEC2USEC(2), USEC2SEC(125000));
	log_init(check_log, "BPB");
	log_impl("fixture.c", 5, "int %d, float %.6f", 27, -0.5);
	char message[16385];
	memset(message, 'x', sizeof(message)-1);
	message[sizeof(message)-1] = 0;
	log_impl("fixture.c", 6, "%s:%s", message, "end");
	assert(log_count == 2);
	log_fini();
	return 0;
}
