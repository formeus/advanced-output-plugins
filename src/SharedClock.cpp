#include "SharedClock.h"
#include <chrono>

double GetSharedClockSeconds()
{
	static const std::chrono::steady_clock::time_point baseline = std::chrono::steady_clock::now();
	return std::chrono::duration< double >( std::chrono::steady_clock::now() - baseline ).count();
}
