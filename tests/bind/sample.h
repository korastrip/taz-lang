/* A header exercising what taz bind understands and what it skips. */
#ifndef SAMPLE_H
#define SAMPLE_H
#include <stddef.h>
#include <stdint.h>

#define SAMPLE_VERSION 3
#define SAMPLE_MASK 0xFFu
#define SAMPLE_RATIO 0.25
#define SAMPLE_NAME "sample"
#define SAMPLE_MAX(a, b) ((a) > (b) ? (a) : (b))

#ifdef __cplusplus
extern "C" {
#endif

typedef struct sample_db sample_db;
typedef struct sample_point { int x; int y; } sample_point;
typedef unsigned int sample_flags;
typedef enum { SAMPLE_RED, SAMPLE_GREEN = 4, SAMPLE_BLUE } sample_color;
typedef int (*sample_cb)(void *ctx, int n);

API_AVAILABLE(macos(10.7)) int sample_open(const char *path, sample_db **out);
void sample_close(sample_db *db);
const char *sample_errmsg(sample_db *db);
int64_t sample_count(sample_db *db, sample_flags flags);
double sample_mean(const double *values, size_t n);
size_t sample_copy(char *dst, const char *src, size_t cap);
sample_color sample_pick(int type);
void sample_each(sample_db *db, sample_cb cb, void *ctx);
int sample_printf(const char *fmt, ...);
static inline int sample_twice(int x) { return 2 * x; }
extern int sample_debug;

#ifdef __cplusplus
}
#endif
#endif
