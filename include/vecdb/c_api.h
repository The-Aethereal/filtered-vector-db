// C API for language bindings (ctypes, cgo, ...). Additive; links as libvecdb_c.so.
// Errors: functions return NULL / -1 / nonzero status and set a per-thread message that
// vecdb_last_error() returns (valid until the next vecdb_* call on the same thread).
// A handle may be used from several threads (VecDB serializes internally) but must not be closed
// while another call is running.
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct vecdb_handle vecdb_handle;

// metric: 0 = L2, 1 = inner product, 2 = cosine.
enum { VECDB_METRIC_L2 = 0, VECDB_METRIC_IP = 1, VECDB_METRIC_COSINE = 2 };
// sync: 0 = every record, 1 = every N records, 2 = none.
enum { VECDB_SYNC_EVERY_RECORD = 0, VECDB_SYNC_EVERY_N = 1, VECDB_SYNC_NONE = 2 };
// strategy: 0 = pre, 1 = post, 2 = traverse strict, 3 = traverse permissive, 4 = auto.
enum {
  VECDB_STRATEGY_PRE = 0,
  VECDB_STRATEGY_POST = 1,
  VECDB_STRATEGY_STRICT = 2,
  VECDB_STRATEGY_PERMISSIVE = 3,
  VECDB_STRATEGY_AUTO = 4
};

// Opens (and recovers) the database in dir. attr_names: n_attrs C strings (attribute id = index).
// Returns NULL on error.
vecdb_handle* vecdb_open(const char* dir, uint32_t dim, uint32_t n_attrs,
                         const char* const* attr_names, int metric, int sync);

// Return 0 on success, nonzero on error.
int vecdb_insert(vecdb_handle* h, uint64_t id, const float* vec, uint32_t n_attrs,
                 const uint16_t* attr_ids, const uint32_t* values);
int vecdb_remove(vecdb_handle* h, uint64_t id);

// filter: NULL or "" = no filter, else e.g. "year BETWEEN 2020 AND 2023 AND NOT category IN [1, 2]"
// (=, IN [..], BETWEEN, AND, OR, NOT, parentheses; the same language as the vecdb CLI).
// Writes up to k results (nearest first) to out_ids / out_dists; returns the count, or -1.
int vecdb_search(vecdb_handle* h, const float* q, uint32_t k, const char* filter, int strategy,
                 uint64_t* out_ids, float* out_dists);

int vecdb_checkpoint(vecdb_handle* h);
void vecdb_close(vecdb_handle* h);  // NULL is a no-op

// Last error on the calling thread; "" if none. Never NULL.
const char* vecdb_last_error(void);

#ifdef __cplusplus
}
#endif
