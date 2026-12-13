#pragma once

/*
 * Explicit Intel oneTBB driver entry point for `fast_io::io` & `fast_io::parallel`.
 * Note: `<fast_io.h>` already auto-detects oneTBB via `#__has_include(<oneapi/tbb/parallel_for.h>)`
 * (and `<tbb/parallel_for.h>`), exposing `fast_io::parallel::tbb_parallel`.
 * Select it for an I/O call with `fast_io::mnp::parallel_enter(fast_io::parallel::tbb_parallel)`.
 */

#include "../fast_io_hosted.h"
