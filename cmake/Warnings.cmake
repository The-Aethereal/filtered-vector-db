# Strict warnings on OUR targets only (third-party code is never built with -Werror).
function(vecdb_set_warnings target)
  target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Werror)
endfunction()
