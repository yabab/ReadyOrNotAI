// How much time NeoAI itself takes, and the per-frame allowances that cap it.
// Game thread only.
#pragma once

#include <string>

namespace mod::perf {

// Times a piece of NeoAI's work; a scope inside another one is not counted twice.
class Scope {
public:
    Scope();
    ~Scope();
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;
};

// Call once per game frame: closes the frame's figures and renews the allowances.
void NextFrame();

void CountTrace();
// Whether the frame's trace allowance still covers `wanted` more. The first request of a
// frame is always granted, so a small budget slows the AI instead of stopping them.
bool HasTraces(int wanted, int budget);
// Takes one engagement decision out of the frame's allowance.
bool TakeDecision(int perFrame);
void CountDeferred();  // something was put off to a later frame

// One line about the frames since the last call, then starts over. Empty if there were none.
std::string Report();

}  // namespace mod::perf
