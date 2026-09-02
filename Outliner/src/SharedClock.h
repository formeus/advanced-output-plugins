#pragma once

// Process-wide monotonic clock shared by every Outliner instance loaded from
// this bundle image, with zero cross-instance messaging: all instances live in
// the same host process and call the same function-local static baseline.
// Verbatim copy of SliceEdge/src/SharedClock.h -- the two bundles are separate
// images, so each needs its own baseline anyway.
double GetSharedClockSeconds();
