// Tiny filter-expression parser: text -> FilterExpr.
//
// Grammar (keywords are case-insensitive, attribute names are case-sensitive):
//   expr  := or
//   or    := and ( OR and )*
//   and   := unary ( AND unary )*
//   unary := NOT unary | '(' expr ')' | pred
//   pred  := name ('=' | '==') num          -> Eq
//          | name IN '[' item (',' item)* ']'  -> In (item = num) or Range (item = lo..hi, alone)
//          | name ('<' | '<=' | '>' | '>=') num  -> Range
//          | name '!=' num                   -> Not(Eq): also vectors without this attribute
//          | name BETWEEN num AND num        -> Range (inclusive)
//   An empty (or all-blank) string means no filter (True).
// Errors are Status::InvalidArgument with the 1-based column of the offending token.
#pragma once

#include <string>

#include "meta/filter.h"
#include "meta/schema.h"
#include "vecdb/status.h"

namespace vecdb {

Result<FilterExpr> ParseFilter(const std::string& text, const Schema& schema);

}  // namespace vecdb
