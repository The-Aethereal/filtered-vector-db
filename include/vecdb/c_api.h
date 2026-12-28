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

// Every setting, for creating a database or opening one. Fill it with vecdb_options_init first, so
// that settings added later keep their defaults. dim = 0 opens an existing database with its stored
// settings.
typedef struct vecdb_options {
  uint32_t dim;
  uint32_t n_attrs;
  const char* const* attr_names;
  int metric, sync;
  // Index settings, used only when the database is created. m: links per vector (2 to 1024, also
  // sets m0 = 2 m). ef_construction: effort spent on each insert. More of either is slower to
  // build and finds more of the true nearest vectors.
  uint32_t m, ef_construction;
  // Checkpoint after this many writes, 0 = never (default 10000).
  uint64_t checkpoint_every;
  // Compact when this share of the index is deleted vectors, 0 = never (default 0).
  double compact_at;
} vecdb_options;
void vecdb_options_init(vecdb_options* o);
vecdb_handle* vecdb_open_with(const char* dir, const vecdb_options* o);  // NULL on error

// Opens an existing database from its directory alone: dimension, metric, attribute names and index
// settings are the ones it was created with. NULL if there is no database in dir.
vecdb_handle* vecdb_open_existing(const char* dir, int sync);

// Settings of an open database. `normalized` is 1 only for a cosine database made by the 1.0.x
// command line tool, whose distances are -cos instead of 1 - cos.
typedef struct vecdb_settings {
  uint32_t dim;
  int metric;
  uint32_t n_attrs;
  uint32_t m, m0, ef_construction;
  int normalized;
} vecdb_settings;
int vecdb_get_settings(vecdb_handle* h, vecdb_settings* out);  // 0 on success
// Name of attribute i, valid until the handle is closed; NULL if i is out of range.
const char* vecdb_attr_name(vecdb_handle* h, uint32_t i);

// Return 0 on success, nonzero on error.
int vecdb_insert(vecdb_handle* h, uint64_t id, const float* vec, uint32_t n_attrs,
                 const uint16_t* attr_ids, const uint32_t* values);
// Inserts n vectors with one fsync. vecs: n x dim floats, row after row. Attributes: item i has
// attr_counts[i] of them, taken in order from attr_ids and values; attr_counts = NULL means none.
// If an item is invalid or its id exists, nothing is inserted and the message names the item. Not
// atomic: after a crash the first items may exist without the rest (see InsertBatch in db.h).
int vecdb_insert_batch(vecdb_handle* h, uint32_t n, const uint64_t* ids, const float* vecs,
                       const uint32_t* attr_counts, const uint16_t* attr_ids,
                       const uint32_t* values);
int vecdb_remove(vecdb_handle* h, uint64_t id);

// filter: NULL or "" = no filter, else e.g. "year BETWEEN 2020 AND 2023 AND NOT category IN [1, 2]"
// (= != < <= > >=, IN [..], BETWEEN, AND, OR, NOT, parentheses; the same language as the vecdb CLI).
// Writes up to k results (nearest first) to out_ids / out_dists; returns the count, or -1.
int vecdb_search(vecdb_handle* h, const float* q, uint32_t k, const char* filter, int strategy,
                 uint64_t* out_ids, float* out_dists);

// What one search did.
typedef struct vecdb_search_stats {
  int strategy;         // the VECDB_STRATEGY_* that ran; AUTO if nothing ran (no vector passes)
  int fallback;         // 1: that strategy came up short and an exact scan produced the results
  uint64_t dist_comps;  // distances computed
  uint64_t hops;        // graph nodes expanded
  uint64_t visited;     // graph nodes looked at
  uint64_t passing;     // vectors that pass the filter, exact
  double ms;            // time inside the engine, filter included
} vecdb_search_stats;
// vecdb_search with more control. ef: candidates kept by a graph search, 0 = max(k, 100); more is
// slower and more accurate. stats may be NULL.
int vecdb_search_ex(vecdb_handle* h, const float* q, uint32_t k, const char* filter, int strategy,
                    uint32_t ef, uint64_t* out_ids, float* out_dists, vecdb_search_stats* stats);

// Copies the stored vector of id (dim floats) to out. Nonzero if the id does not exist.
int vecdb_get_vector(vecdb_handle* h, uint64_t id, float* out);

typedef struct vecdb_stats {
  uint64_t live;         // vectors that can be found
  uint64_t deleted;      // deleted vectors still in the index until a compaction
  uint64_t log_records;  // writes since the last checkpoint, replayed by the next open
  int maintenance_ok;    // 0: the last automatic checkpoint or compaction failed, e.g. a full disk
} vecdb_stats;
int vecdb_get_stats(vecdb_handle* h, vecdb_stats* out);  // 0 on success

// Searches go on during both of these; writes wait.
int vecdb_checkpoint(vecdb_handle* h);  // write a snapshot, so that the next open is fast
int vecdb_compact(vecdb_handle* h);     // rebuild the index without deleted vectors
void vecdb_close(vecdb_handle* h);      // NULL is a no-op

// Last error on the calling thread; "" if none. Never NULL.
const char* vecdb_last_error(void);

#ifdef __cplusplus
}
#endif
