// ------------------------------------------------------------------------------------------------
// Self-elevation with output relay.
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
//
// How it works:
//   Parent (not elevated)                      Child (elevated, hidden console)
//   ---------------------                      --------------------------------
//   create pipes  \\.\pipe\<base>-out/-err
//   create event Local\<base>-cancel
//   ShellExecuteEx("runas", exe,
//      "--relay=<base> --cwd=<dir>
//       --parent=<pid> <args>")              -> InitRelayChild(): connect to pipes,
//                                                 dup2 onto fd 1/2, chdir, strip args,
//                                                 watch cancel event + parent process
//   copy pipe bytes to own stdout/stderr   <-  normal program output
//   Ctrl+C: set cancel event, wait 3s      ->  watcher thread terminates the child
//   wait for exit, return child exit code
//
// ------------------------------------------------------------------------------------------------

#include "Elevate.h"

#include <Windows.h>
#include <shellapi.h>
#include <io.h>
#include <fcntl.h>
#include <stdio.h>

#include <iostream>
#include <string>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "advapi32.lib")

namespace
{
    const wchar_t kRelayPrefix[]  = L"--relay=";
    const wchar_t kCwdPrefix[]    = L"--cwd=";
    const wchar_t kParentPrefix[] = L"--parent=";
    const size_t  kRelayPrefixLen  = _countof(kRelayPrefix) - 1;
    const size_t  kCwdPrefixLen    = _countof(kCwdPrefix) - 1;
    const size_t  kParentPrefixLen = _countof(kParentPrefix) - 1;
    const wchar_t kPipePrefix[]   = L"\\\\.\\pipe\\";

    const DWORD   kCancelGraceMs = 3000;    // how long Ctrl+C waits for the child before giving up

    bool sIsRelayChild = false;

    // Parent-side state shared with the console control handler.
    HANDLE          sCancelEvent = NULL;
    HANDLE volatile sChildProcess = NULL;
    bool volatile   sCancelled = false;

    // Named event used to ask the elevated child to stop. Derived from the pipe base name.
    std::wstring CancelEventName(const std::wstring& pipeBase)
    {
        return L"Local\\" + pipeBase.substr(_countof(kPipePrefix) - 1) + L"-cancel";
    }

    // Parent: Ctrl+C / Ctrl+Break / window close. We cannot terminate the elevated child
    // (different integrity level), so signal it to exit and wait for it.
    BOOL WINAPI ParentCtrlHandler(DWORD ctrlType)
    {
        switch (ctrlType)
        {
        case CTRL_C_EVENT:
        case CTRL_BREAK_EVENT:
        case CTRL_CLOSE_EVENT:
            break;
        default:
            return FALSE;
        }

        HANDLE hChild = sChildProcess;
        if (hChild == NULL || sCancelEvent == NULL)
            return FALSE;   // child not started (e.g. UAC prompt still open): default handling

        sCancelled = true;
        SetEvent(sCancelEvent);
        if (WaitForSingleObject(hChild, kCancelGraceMs) == WAIT_OBJECT_0)
            return TRUE;    // child gone; main thread finishes relaying and returns its exit code
        return FALSE;       // child unresponsive: let default handler end this process
    }

    // Child: exit as soon as the parent asks us to, or the parent itself goes away.
    struct ChildWatch
    {
        HANDLE hCancel;
        HANDLE hParent;
    };

    DWORD WINAPI ChildWatchProc(LPVOID param)
    {
        ChildWatch* watch = static_cast<ChildWatch*>(param);
        HANDLE waits[2];
        DWORD count = 0;
        if (watch->hCancel) waits[count++] = watch->hCancel;
        if (watch->hParent) waits[count++] = watch->hParent;
        if (count != 0 && WaitForMultipleObjects(count, waits, FALSE, INFINITE) < WAIT_OBJECT_0 + count)
        {
            // Hard stop; the main thread may hold CRT stream locks so don't try to flush.
            TerminateProcess(GetCurrentProcess(), (UINT)STATUS_CONTROL_C_EXIT);
        }
        return 0;
    }

    void StartChildWatch(const std::wstring& pipeBase, DWORD parentPid)
    {
        static ChildWatch watch = {};
        watch.hCancel = OpenEventW(SYNCHRONIZE, FALSE, CancelEventName(pipeBase).c_str());
        watch.hParent = parentPid ? OpenProcess(SYNCHRONIZE, FALSE, parentPid) : NULL;
        if (parentPid != 0 && watch.hParent == NULL && GetLastError() == ERROR_INVALID_PARAMETER)
            TerminateProcess(GetCurrentProcess(), (UINT)STATUS_CONTROL_C_EXIT);   // parent already gone
        HANDLE hThread = CreateThread(NULL, 0, ChildWatchProc, &watch, 0, NULL);
        if (hThread)
            CloseHandle(hThread);
    }

    void PrintNeedsAdmin(const wchar_t* reason)
    {
        std::wcerr
            << L"NTFSfastFind: " << reason << L"\n"
            << L"  Reading the NTFS Master File Table requires administrator rights.\n"
            << L"  Approve the UAC prompt, run from an elevated (Administrator) terminal,\n"
            << L"  or on Windows 11 enable inline sudo once (sudo config --enable normal)\n"
            << L"  and run:  sudo NTFSfastFind <args>\n"
            << L"  Directory scanning (-z) works without administrator rights.\n";
    }

    // Skip argv[0] in a raw command line, using the same rules as CommandLineToArgvW.
    const wchar_t* SkipArg0(const wchar_t* cmd)
    {
        if (*cmd == L'"')
        {
            cmd++;
            while (*cmd != L'\0' && *cmd != L'"')
                cmd++;
            if (*cmd == L'"')
                cmd++;
        }
        else
        {
            while (*cmd != L'\0' && *cmd != L' ' && *cmd != L'\t')
                cmd++;
        }
        while (*cmd == L' ' || *cmd == L'\t')
            cmd++;
        return cmd;
    }

    // Quote an argument so the CRT / CommandLineToArgvW parse it back verbatim.
    std::wstring QuoteArg(const std::wstring& arg)
    {
        std::wstring out = L"\"";
        size_t backslashes = 0;
        for (wchar_t c : arg)
        {
            if (c == L'\\')
            {
                backslashes++;
                continue;
            }
            if (c == L'"')
                out.append(backslashes * 2 + 1, L'\\');
            else
                out.append(backslashes, L'\\');
            out += c;
            backslashes = 0;
        }
        out.append(backslashes * 2, L'\\');
        out += L'"';
        return out;
    }

    // Child: attach a pipe handle to a CRT file descriptor (1 or 2) and the Win32 std handle.
    bool RedirectFd(const std::wstring& pipeName, int fd, FILE* fp, DWORD stdId)
    {
        HANDLE hPipe = CreateFileW(pipeName.c_str(), GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        if (hPipe == INVALID_HANDLE_VALUE && GetLastError() == ERROR_PIPE_BUSY)
        {
            if (WaitNamedPipeW(pipeName.c_str(), 5000))
                hPipe = CreateFileW(pipeName.c_str(), GENERIC_WRITE, 0, NULL, OPEN_EXISTING, 0, NULL);
        }
        if (hPipe == INVALID_HANDLE_VALUE)
            return false;

        int newFd = _open_osfhandle((intptr_t)hPipe, _O_WRONLY | _O_TEXT);
        if (newFd < 0)
        {
            CloseHandle(hPipe);
            return false;
        }

        fflush(fp);
        bool ok = (_dup2(newFd, fd) == 0);
        _close(newFd);      // fd now owns its own duplicate of the pipe handle
        if (ok)
            SetStdHandle(stdId, (HANDLE)_get_osfhandle(fd));
        return ok;
    }

    // Parent: one relay per pipe; connects, verifies the client, and copies bytes to hOut.
    struct Relay
    {
        HANDLE      hPipe   = INVALID_HANDLE_VALUE;
        HANDLE      hEvent  = NULL;
        HANDLE      hOut    = INVALID_HANDLE_VALUE;
        HANDLE      hProcess = NULL;
        DWORD       childPid = 0;
        OVERLAPPED  ov = {};
        bool        connectPending = false;
        bool        connected = false;
        HANDLE      hThread = NULL;

        ~Relay()
        {
            if (hThread)  CloseHandle(hThread);
            if (hPipe != INVALID_HANDLE_VALUE) CloseHandle(hPipe);
            if (hEvent)   CloseHandle(hEvent);
        }

        bool Create(const std::wstring& name, HANDLE out)
        {
            hOut = out;
            hEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
            hPipe = CreateNamedPipeW(name.c_str(),
                PIPE_ACCESS_INBOUND | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
                1, 0, 64 * 1024, 0, NULL);
            if (hEvent == NULL || hPipe == INVALID_HANDLE_VALUE)
                return false;

            // Start listening before the child is launched so no connection can be missed.
            ov.hEvent = hEvent;
            if (ConnectNamedPipe(hPipe, &ov))
                connected = true;
            else if (GetLastError() == ERROR_IO_PENDING)
                connectPending = true;
            else if (GetLastError() == ERROR_PIPE_CONNECTED)
                connected = true;
            else
                return false;
            return true;
        }

        void Run()
        {
            if (connectPending)
            {
                HANDLE waits[2] = { hEvent, hProcess };
                DWORD which = WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                DWORD unused;
                if (which == WAIT_OBJECT_0 && GetOverlappedResult(hPipe, &ov, &unused, FALSE))
                {
                    connected = true;
                }
                else
                {
                    // Child exited (or failed) without connecting.
                    CancelIo(hPipe);
                    if (GetOverlappedResult(hPipe, &ov, &unused, TRUE))
                        connected = true;   // connect raced with process exit
                }
            }
            if (!connected)
                return;

            // Only accept output from the elevated process we launched.
            ULONG clientPid = 0;
            if (!GetNamedPipeClientProcessId(hPipe, &clientPid) || clientPid != childPid)
            {
                connected = false;
                DisconnectNamedPipe(hPipe);
                return;
            }

            char buf[16 * 1024];
            for (;;)
            {
                DWORD got = 0;
                ResetEvent(hEvent);
                if (!ReadFile(hPipe, buf, sizeof(buf), &got, &ov))
                {
                    if (GetLastError() != ERROR_IO_PENDING)
                        break;
                    if (!GetOverlappedResult(hPipe, &ov, &got, TRUE))
                        break;      // ERROR_BROKEN_PIPE: child closed its end
                }
                if (got == 0)
                    continue;

                DWORD off = 0;
                while (off < got)
                {
                    DWORD wrote = 0;
                    if (!WriteFile(hOut, buf + off, got - off, &wrote, NULL) || wrote == 0)
                        break;      // our stdout is gone; keep draining so the child isn't blocked
                    off += wrote;
                }
            }
        }

        static DWORD WINAPI ThreadProc(LPVOID param)
        {
            static_cast<Relay*>(param)->Run();
            return 0;
        }
    };
}

// ------------------------------------------------------------------------------------------------
bool Elevate::IsElevated()
{
    HANDLE hToken = NULL;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &hToken))
        return false;
    TOKEN_ELEVATION elevation = {};
    DWORD size = 0;
    bool elevated = GetTokenInformation(hToken, TokenElevation, &elevation, sizeof(elevation), &size)
        && elevation.TokenIsElevated != 0;
    CloseHandle(hToken);
    return elevated;
}

// ------------------------------------------------------------------------------------------------
bool Elevate::IsRunAsAdminForced()
{
    std::vector<wchar_t> exePath(32768);
    DWORD len = GetModuleFileNameW(NULL, exePath.data(), (DWORD)exePath.size());
    if (len == 0 || len >= exePath.size())
        return false;

    // Each value is named by exe path; its data is a list of layers, ex "~ RUNASADMIN WIN7RTM".
    const HKEY roots[] = { HKEY_CURRENT_USER, HKEY_LOCAL_MACHINE };
    for (HKEY root : roots)
    {
        HKEY hKey = NULL;
        // Use the 64-bit view so the Win32 build also sees the "all users" setting.
        if (RegOpenKeyExW(root, L"Software\\Microsoft\\Windows NT\\CurrentVersion\\AppCompatFlags\\Layers",
                0, KEY_QUERY_VALUE | KEY_WOW64_64KEY, &hKey) != ERROR_SUCCESS)
            continue;

        wchar_t layers[1024] = {};
        DWORD size = sizeof(layers);
        LSTATUS status = RegGetValueW(hKey, NULL, exePath.data(), RRF_RT_REG_SZ, NULL, layers, &size);
        RegCloseKey(hKey);
        if (status == ERROR_SUCCESS)
        {
            _wcsupr_s(layers);
            if (wcsstr(layers, L"RUNASADMIN") != NULL)
                return true;
        }
    }
    return false;
}

// ------------------------------------------------------------------------------------------------
bool Elevate::IsRelayChild()
{
    return sIsRelayChild;
}

// ------------------------------------------------------------------------------------------------
bool Elevate::InitRelayChild(int& argc, const wchar_t**& argv, std::vector<const wchar_t*>& argStorage)
{
    if (argc < 4
        || wcsncmp(argv[1], kRelayPrefix, kRelayPrefixLen) != 0
        || wcsncmp(argv[2], kCwdPrefix, kCwdPrefixLen) != 0
        || wcsncmp(argv[3], kParentPrefix, kParentPrefixLen) != 0)
        return true;    // normal launch

    sIsRelayChild = true;
    std::wstring base = argv[1] + kRelayPrefixLen;
    const wchar_t* cwd = argv[2] + kCwdPrefixLen;
    DWORD parentPid = wcstoul(argv[3] + kParentPrefixLen, NULL, 10);

    StartChildWatch(base, parentPid);

    if (!RedirectFd(base + L"-out", 1, stdout, STD_OUTPUT_HANDLE)
        || !RedirectFd(base + L"-err", 2, stderr, STD_ERROR_HANDLE))
        return false;

    if (*cwd != L'\0' && !SetCurrentDirectoryW(cwd))
        std::wcerr << L"Warning: unable to set working directory to " << cwd << L"\n";

    // Remove the three hidden relay arguments.
    argStorage.assign(argv, argv + argc);
    argStorage.erase(argStorage.begin() + 1, argStorage.begin() + 4);
    argStorage.push_back(nullptr);
    argc -= 3;
    argv = argStorage.data();
    return true;
}

// ------------------------------------------------------------------------------------------------
int Elevate::RunElevatedWithRelay()
{
    std::wcout.flush();
    std::wcerr.flush();

    std::vector<wchar_t> exePath(32768);
    DWORD len = GetModuleFileNameW(NULL, exePath.data(), (DWORD)exePath.size());
    if (len == 0 || len >= exePath.size())
    {
        PrintNeedsAdmin(L"unable to determine program path for elevation.");
        return ERROR_ACCESS_DENIED;
    }

    std::vector<wchar_t> cwdBuf(32768);
    DWORD cwdLen = GetCurrentDirectoryW((DWORD)cwdBuf.size(), cwdBuf.data());
    std::wstring cwd = (cwdLen > 0 && cwdLen < cwdBuf.size()) ? std::wstring(cwdBuf.data(), cwdLen) : L"";

    std::wstring base = std::wstring(kPipePrefix) + L"NTFSfastFind-" + std::to_wstring(GetCurrentProcessId())
        + L"-" + std::to_wstring(GetTickCount64());

    // Ctrl+C support: manual-reset event the child watches; handler installed before UAC.
    sCancelEvent = CreateEventW(NULL, TRUE, FALSE, CancelEventName(base).c_str());
    SetConsoleCtrlHandler(ParentCtrlHandler, TRUE);

    Relay outRelay, errRelay;
    if (!outRelay.Create(base + L"-out", GetStdHandle(STD_OUTPUT_HANDLE))
        || !errRelay.Create(base + L"-err", GetStdHandle(STD_ERROR_HANDLE)))
    {
        PrintNeedsAdmin(L"unable to create output relay pipes.");
        return ERROR_ACCESS_DENIED;
    }

    // Hidden args first, then the user's original arguments verbatim.
    std::wstring params = std::wstring(kRelayPrefix) + base
        + L" " + QuoteArg(std::wstring(kCwdPrefix) + cwd)
        + L" " + kParentPrefix + std::to_wstring(GetCurrentProcessId())
        + L" " + SkipArg0(GetCommandLineW());

    SHELLEXECUTEINFOW sei = { sizeof(sei) };
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC | SEE_MASK_FLAG_NO_UI;
    sei.lpVerb = L"runas";
    sei.lpFile = exePath.data();
    sei.lpParameters = params.c_str();
    sei.lpDirectory = cwd.empty() ? NULL : cwd.c_str();
    sei.nShow = SW_HIDE;

    if (!ShellExecuteExW(&sei) || sei.hProcess == NULL)
    {
        DWORD err = GetLastError();
        PrintNeedsAdmin(err == ERROR_CANCELLED
            ? L"elevation was declined."
            : L"unable to start elevated process.");
        return ERROR_ACCESS_DENIED;
    }

    sChildProcess = sei.hProcess;
    DWORD childPid = GetProcessId(sei.hProcess);
    Relay* relays[2] = { &outRelay, &errRelay };
    for (Relay* relay : relays)
    {
        relay->hProcess = sei.hProcess;
        relay->childPid = childPid;
        relay->hThread = CreateThread(NULL, 0, Relay::ThreadProc, relay, 0, NULL);
    }

    WaitForSingleObject(sei.hProcess, INFINITE);
    for (Relay* relay : relays)
        if (relay->hThread)
            WaitForSingleObject(relay->hThread, INFINITE);

    DWORD exitCode = ERROR_ACCESS_DENIED;
    GetExitCodeProcess(sei.hProcess, &exitCode);
    SetConsoleCtrlHandler(ParentCtrlHandler, FALSE);
    // Leave sei.hProcess open: a Ctrl+C handler that is mid-flight may still be waiting on it,
    // and this process exits right after returning.

    if (sCancelled)
        return (int)STATUS_CONTROL_C_EXIT;

    if (!outRelay.connected || !errRelay.connected)
    {
        PrintNeedsAdmin(L"elevated process did not connect its output relay.");
        if (exitCode == 0)
            exitCode = ERROR_ACCESS_DENIED;
    }
    return (int)exitCode;
}
