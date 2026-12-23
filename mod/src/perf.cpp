#include "perf.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>

namespace mod::perf {
namespace {

// This frame.
int g_depth = 0;
LONGLONG g_started = 0, g_ticks = 0;
int g_traces = 0, g_decisions = 0;

// Since the last report.
struct Totals {
    int frames = 0;
    LONGLONG ticks = 0, worstTicks = 0;
    long long traces = 0, decisions = 0, deferred = 0;
    int worstTraces = 0, worstDecisions = 0;
    int slowFrames = 0;  // over a millisecond
} g_totals;

double Milliseconds(LONGLONG ticks) {
    static const double perTick = [] {
        LARGE_INTEGER frequency;
        QueryPerformanceFrequency(&frequency);
        return 1000.0 / static_cast<double>(frequency.QuadPart);
    }();
    return static_cast<double>(ticks) * perTick;
}

LONGLONG Now() {
    LARGE_INTEGER now;
    QueryPerformanceCounter(&now);
    return now.QuadPart;
}

}  // namespace

Scope::Scope() {
    if (g_depth++ == 0) g_started = Now();
}

Scope::~Scope() {
    if (--g_depth == 0) g_ticks += Now() - g_started;
}

void NextFrame() {
    ++g_totals.frames;
    g_totals.ticks += g_ticks;
    g_totals.worstTicks = std::max(g_totals.worstTicks, g_ticks);
    if (Milliseconds(g_ticks) > 1.0) ++g_totals.slowFrames;
    g_totals.traces += g_traces;
    g_totals.worstTraces = std::max(g_totals.worstTraces, g_traces);
    g_totals.decisions += g_decisions;
    g_totals.worstDecisions = std::max(g_totals.worstDecisions, g_decisions);
    g_ticks = 0;
    g_traces = 0;
    g_decisions = 0;
}

void CountTrace() {
    ++g_traces;
}

bool HasTraces(int wanted, int budget) {
    return g_traces == 0 || g_traces + wanted <= budget;
}

bool TakeDecision(int perFrame) {
    if (g_decisions >= std::max(perFrame, 1)) return false;
    ++g_decisions;
    return true;
}

void CountDeferred() {
    ++g_totals.deferred;
}

std::string Report() {
    if (g_totals.frames == 0) return {};
    const double frames = g_totals.frames;
    char text[320];
    snprintf(text, sizeof text,
             "cost over %d frames: NeoAI %.3f ms a frame (worst %.2f, %d over 1 ms), traces %.1f a frame "
             "(worst %d), decisions %lld (most in a frame %d), put off %lld",
             g_totals.frames, Milliseconds(g_totals.ticks) / frames, Milliseconds(g_totals.worstTicks),
             g_totals.slowFrames, static_cast<double>(g_totals.traces) / frames, g_totals.worstTraces,
             g_totals.decisions, g_totals.worstDecisions, g_totals.deferred);
    g_totals = {};
    return text;
}

}  // namespace mod::perf
