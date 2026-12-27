// SPDX-License-Identifier: MPL-2.0
// Internal: a NumberField that stands for several numbers which differ. Used by plum/dev (the
// fields of several selected entities).
#pragma once

namespace plum::detail {

/// On a NumberField: it shows "–" instead of `NumberField::value`, from which steps and drags
/// still start. Whatever the user gives it emits ValueChanged, also when that is `value`, and
/// takes this away. Escape after a drag puts it back, with a ValueChanged of NaN: every number
/// is to be what it was.
struct MixedNumber {};

}  // namespace plum::detail
