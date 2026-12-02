// ============================================================================
//  IRCx - a complete IRC client for the terminal: scripts, MCP and AI. C++11.
//  SPDX-License-Identifier: MIT
// ----------------------------------------------------------------------------
//  File:   tests/Check.h
//  Layer:  Tests
//
//  What this file does
//  -------------------
//  The tests' tiny harness: CHECK(condition, what) counts and reports;
//  summary() prints "N checks, M failed" (make test shows that line) and
//  returns the exit status.  waitFor() runs a main loop until a condition
//  holds or a deadline passes.
// ============================================================================
#ifndef IRCX_TESTS_CHECK_H
#define IRCX_TESTS_CHECK_H

#include <cstdio>
#include <functional>
#include <string>

#include "util/Strings.h"

namespace testing {

inline int& checks() {
    static int n = 0;
    return n;
}
inline int& failures() {
    static int n = 0;
    return n;
}

inline void check(bool ok, const std::string& what, const char* file, int line) {
    ++checks();
    if (!ok) {
        ++failures();
        std::printf("FAIL %s:%d: %s\n", file, line, what.c_str());
        std::fflush(stdout);
    }
}

inline int summary() {
    std::printf("%d checks, %d failed\n", checks(), failures());
    return failures() ? 1 : 0;
}

// Calls step() until done() or `seconds` pass; returns done().
inline bool waitFor(std::function<bool()> done, std::function<void()> step, double seconds = 5) {
    const double end = ircx::monotonicClock() + seconds;
    while (!done()) {
        if (ircx::monotonicClock() > end) return false;
        step();
    }
    return true;
}

}  // namespace testing

#define CHECK(cond, what) testing::check((cond), (what), __FILE__, __LINE__)

#endif
