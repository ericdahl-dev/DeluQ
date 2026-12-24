// The card image's sectors (host_card.cpp), for tests that need a card that is slow, or never answers.
#pragma once
#include <functional>

namespace host_card {
/// While one is set, the firmware's own reads and writes (not the sample clusters' reads) call this first, on the thread
/// that does them, and none takes the short way past that thread that a read of what is in memory has. Null: as ever.
void setBeforeOwnTransfer(std::function<void()> before);
} // namespace host_card
