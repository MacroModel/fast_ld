#pragma once

/**
 * @file
 * @brief Aggregates the bounded transform-engine protocol.
 *
 * Transcoders are stream-adapter engines. No printable or scannable value
 * carrier is included here.
 */

#include "types.h"
#include "concepts.h"
#include "binding.h"
#include "ops.h"
#include "adapter.h"
#include "eol.h"
#include "composition.h"
#include "eol_composition.h"
#include "eol_endpoint.h"
#include "plan.h"

namespace fast_io
{

namespace transcoders
{
}

namespace trsc = transcoders;

} // namespace fast_io
