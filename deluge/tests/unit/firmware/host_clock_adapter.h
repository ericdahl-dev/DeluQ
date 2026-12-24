// What host_time.cpp offers the stepped host clock's adapter (host_time.h).
#pragma once

namespace host_time::adapter {
// Every timer and interrupt as before start-up set any up. Stepped only (host_time::reset()).
void resetTimers();
} // namespace host_time::adapter
