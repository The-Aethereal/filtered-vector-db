// The settings a database was created with, stored next to its data in `vecdb.meta` so that no
// caller has to repeat them. Format: docs/settings_format.md. Internal: the public view is
// VecDB::ReadSettings and VecDB::settings().
#pragma once

#include <string>

#include "storage/env.h"
#include "vecdb/db.h"

namespace vecdb {

constexpr char kSettingsFile[] = "vecdb.meta";

// Settings of the database in `dir`: from vecdb.meta, else (written by 1.0.1 or older) from the
// newest readable snapshot. NotFound: no database there. InvalidArgument: a database that recorded
// neither, i.e. log files only. Corruption: vecdb.meta is damaged.
Result<Settings> read_settings(Env* env, const std::string& dir);

// Atomic and durable: vecdb.meta.tmp -> Sync -> Rename -> SyncDir.
Status write_settings(Env* env, const std::string& dir, const Settings& s);

// Refuses an empty or repeated attribute name. Only for new databases: 1.0.1 accepted both, and
// what it wrote must still open.
Status validate_new_schema(const Schema& schema);

}  // namespace vecdb
