// POSIX implementation of Env (open/write/fsync/rename/...).
#pragma once

#include <memory>

#include "storage/env.h"

namespace vecdb {

std::unique_ptr<Env> NewPosixEnv();

}  // namespace vecdb
