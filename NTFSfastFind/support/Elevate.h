// ------------------------------------------------------------------------------------------------
// Self-elevation with output relay.
//
// Reading the MFT requires administrator rights. When started from a non-elevated console the
// program relaunches itself elevated (UAC prompt) with a hidden console, and the elevated copy
// sends its stdout/stderr back over named pipes so the output appears in the original terminal.
//
//  Author:  Dennis Lang   Dec-2026
// https://landenlabs.com
//
// ----- License ----
//
// Copyright (c) 2026 Dennis Lang
//
// Permission is hereby granted, free of charge, to any person obtaining a copy
// of this software and associated documentation files (the "Software"), to deal
// in the Software without restriction, including without limitation the rights
// to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
// of the Software, and to permit persons to whom the Software is furnished to do
// so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all
// copies or substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
// IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS
// FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR
// COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER
// IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN
// CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
//
// ------------------------------------------------------------------------------------------------

#pragma once

#include <vector>

namespace Elevate
{
    // True if the current process token is elevated (or UAC is off and user is admin).
    bool IsElevated();

    // True if a "Run this program as an administrator" compatibility setting exists for this
    // exe (per-user or all users). It overrides the manifest and bypasses the output relay.
    bool IsRunAsAdminForced();

    // Call first thing in wmain. If this process is the elevated relay child, it connects
    // stdout/stderr to the parent's pipes, restores the working directory and strips the
    // hidden relay arguments from argc/argv. Returns false if relay setup failed (exit).
    bool InitRelayChild(int& argc, const wchar_t**& argv, std::vector<const wchar_t*>& argStorage);

    // True if this process was launched as the elevated relay child.
    bool IsRelayChild();

    // Relaunch this program elevated with the same arguments, relay its output to this
    // process's stdout/stderr and return its exit code. If elevation is declined or fails,
    // print an explanatory message and return a non-zero code.
    int RunElevatedWithRelay();
}
