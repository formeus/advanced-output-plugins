#pragma once

// Process-wide monotonic clock shared by every SliceEdge instance loaded from
// this bundle image, with zero cross-instance messaging: all instances live in
// the same host process and call the same function-local static baseline.
double GetSharedClockSeconds();
