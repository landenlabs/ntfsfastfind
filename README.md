NTFSFastFind <!--version-->v6.12.26 - <!--date-->Dec 26 2026
### Windows NTFS Fast File Find


### Builds
* Windows/DOS  | Provided Visual Studio solution

### Visit home website
[https://landenlabs.com/console/ntfsfastfind/ntfsfastfind.html](https://landenlabs.com/console/ntfsfastfind/ntfsfastfind.html)

### Privacy
[Privacy policy](docs/privacy.md): no telemetry, no network use, no data collected.

### Description

Windows only - Fast File Find using NTFS internal database

Search for file names using simple patterns to scan the internal NTFS file database. 
Much faster than using Explorer's find feature. 

NTFSfastFind searches NTFS Master File Table (MFT) rather then iterating across directories.
NTFSfastFind does not use or maintain an index database
By reading the MFT directly, NTFSfastFind can locate files anywhere on a disk quickly.

Note: Standard directory searching is faster if you know the directory to search.
If you don't know the directory and need to search the entire disk drive, NTFSfastFind is fast.
If you use the -z switch, it will iterate across the directories rather then using MFT.



### Help Banner:
<pre>
NTFS Fast File Find  <!--version-->v6.12.26 -<!--date-->Dec 26 2026
By: Dennis Lang
https://landenlabs.com

   NTFSfastFind [options] &lt;localNTFSdrivetoSearch>...
 Filter:
   -d &lt;count>                        ; Filter by data stream count
   -f &lt;fileFilter>                   ; Filter by filename, use * or ? patterns
   -s &lt;size>                         ; Filter by file size
   -t &lt;relativeModifyDate>           ; Filter by time modified, value is relative days
   -z                                ; Force slow style directory search
 Report:
   -A[=s|h|r|d|f|c]                  ; Include attributes, filter on attributes 
        s=system, h=hidden, r=readonly, d=directory, f=file, c=compressed
   -D                                ; Include directory
   -I                                ; Include mft index
   -S                                ; Include size
   -T                                ; Include time
   -V                                ; Include VCN array
   -X                                ; Only deleted entries 
   -#                                ; Include stream and name counts

 Query Drive status only, no file search
   -Q                                ; Query / Display MFT information only (see -v) 

 Examples:
    c: d:                  ; List entire c and d drive, display filenames. 
    -ITSA  d:              ; List entire d drive, display mft index, time, size, attributes, directory. 

  Filter examples (precede 'f' command letter with ! to invert rule):
    -f *.txt d:            ; Files ending in .txt on d: drive 
    -f \*\foo*\*.txt d: ; Files ending in .txt on d: drive in directory starting with foo 
 -f Map1.* -f Map2.*  c:   ; Files matching two patterns on c drive 
 -T -S -f *cache -t -0.1  c: ; Files ending in cache, modified less than 0.1 days ago 
    -!f *.txt d:           ; Files NOT ending in .txt on d: drive 
    -t 2.5 -f *.log        ; Modified more than 2.5 days and ending in .log on c drive 
    -t -0.2 e:             ; Modified less than 0.2 days ago on e drive 
    -s 1000 d:             ; File size greater than 1000 bytes on d drive 
    -s -1000 d: e:         ; File size less than 1000 bytes on d and e drive 
    -f F* c: d:            ; Limit scan to files starting with F on either C or D 
    -d 1 d:                ; Files with more than 1 data stream on d: drive 

    -X -f * c:             ; All deleted entries on c: drive 
-X -T -S -f *cache  c:     ; Delete files ending in cache, show modify time and size 
-X  -f *cache -t -1 c:     ; Deleted files modifies less than 1 day ago 

    -Q c:              ; Display special NTFS files
    -z c:\windows\system32\*.dll   ; Force slow directory search.
</pre>

## Technical: running without an admin terminal

Reading the MFT means opening the raw volume (`\\.\C:`), which requires administrator rights.
Older builds used a `requireAdministrator` manifest, so Windows always elevated them. When you start
an elevated program from a normal (non-admin) terminal, Windows has to create it as a separate process,
and that process can't attach to your existing console window. You got a second console window that
closed as soon as the scan finished, taking the results with it.

The program is now built `asInvoker`. When it needs admin rights and doesn't have them, it runs as
two cooperating processes and relays the output back to the terminal you started it from.

### When it elevates

| Situation | Behavior |
|---|---|
| Already elevated (admin terminal) | Runs directly, single process |
| `-z` directory scan, usage/help, option errors | Runs directly, no elevation needed |
| Not elevated, MFT scan requested | Two-process relay (below) |
| UAC prompt declined / relay fails | Prints an explanation (admin terminal, or Windows 11 `sudo`) and exits non-zero |

### The handshake

```
 Parent (your terminal, not elevated)              Child (elevated, hidden console)
 ------------------------------------              --------------------------------
 1. create named pipes (inbound, 1 instance,
      local only):
      \\.\pipe\NTFSfastFind-<pid>-<tick>-out
      \\.\pipe\NTFSfastFind-<pid>-<tick>-err
    start overlapped ConnectNamedPipe on both
 2. create cancel event
      Local\NTFSfastFind-<pid>-<tick>-cancel
    install Ctrl+C / close handler
 3. ShellExecuteEx("runas", SW_HIDE) with
      --relay=<pipe base>
      --cwd=<current directory>
      --parent=<parent pid>
      <original arguments, verbatim>   ───UAC───▶  4. InitRelayChild():
                                                      - start watcher thread
                                                        (cancel event + parent process)
                                                      - open both pipes, _dup2 onto fd 1 / fd 2,
                                                        SetStdHandle
                                                      - SetCurrentDirectory(<cwd>)
                                                      - strip the 3 hidden args, run normally
 5. per pipe, a relay thread:
    - wait for connect (or child exit)
    - verify GetNamedPipeClientProcessId
        == child pid
    - copy bytes to own stdout / stderr  ◀──────── normal std::wcout / std::wcerr output
 6. wait for child exit, join relay threads,
    return the child's exit code
```

Notes on the design:

- **Pipes are listening before the child starts.** `ConnectNamedPipe` is issued before `ShellExecuteEx`, so
  a fast child can't connect, write and exit before the parent is ready. If the child exits without
  connecting, the relay threads stop waiting (they also wait on the child's process handle) and the
  parent prints the fallback message.
- **Only the launched child is accepted.** Each pipe allows a single instance (`FILE_FLAG_FIRST_PIPE_INSTANCE`)
  and rejects remote clients. The parent drops any client whose PID isn't the elevated child's.
- **Output is raw bytes.** The child's CRT encodes text exactly as it would for a console or a file, and
  the parent copies the bytes through unchanged. Redirecting and piping the parent (`> out.txt`,
  `| findstr`) behave as they did before.
- **stdout and stderr stay separate.** Each has its own pipe and relay thread. Reading both at the same time
  prevents a deadlock where the child is blocked writing one stream while the parent waits on the other.
- **The working directory is passed explicitly.** Elevated processes don't reliably inherit it, and
  relative paths in the arguments depend on it.
- **Arguments are forwarded verbatim.** The parent copies the tail of its own `GetCommandLineW()` (everything
  after `argv[0]`) instead of rebuilding it, so quoting is preserved exactly.
- **Option warnings aren't printed twice.** While options are parsed, stderr is captured. If the program then
  relays, the captured text is discarded because the child parses the same options and prints it.

### Ctrl+C

A non-elevated process can't terminate an elevated one, so `TerminateProcess` on the child fails with
access denied. Cancellation is therefore cooperative:

1. The parent's console control handler catches Ctrl+C, Ctrl+Break and window close. It sets the named
   cancel event and waits up to 3 seconds for the child to exit.
2. The child's watcher thread waits on **either** the cancel event **or** the parent's process handle.
   When one is signaled, it calls `TerminateProcess(GetCurrentProcess(), STATUS_CONTROL_C_EXIT)`. It doesn't
   try to flush, because the main thread may hold CRT stream locks.
3. Once the child exits, the pipes break, the relay threads finish, and the parent returns `0xC000013A`
   (`STATUS_CONTROL_C_EXIT`, the standard Ctrl+C exit code).

Watching the parent process means the child also stops if the parent is killed some other way, such as
Task Manager or closing the terminal. If Ctrl+C arrives while the UAC prompt is still open, the parent
exits normally. A child approved after that finds its parent gone and exits immediately.

If the child doesn't respond within the grace period, the parent falls back to default Ctrl+C handling
and exits.

### Window that would otherwise vanish

If the program is the only process attached to its console (`GetConsoleProcessList() == 1`), Windows created
that console just for this run and will close it on exit. This happens when you double-click the exe in Explorer,
or when a "Run this program as an administrator" compatibility setting forces elevation before the program starts.
In that case it ends with `Press Enter to close...` so you can read the output.

> **Note:** a compatibility setting (Properties → Compatibility → *Run this program as an administrator*,
> stored as `RUNASADMIN` under `HKCU\Software\Microsoft\Windows NT\CurrentVersion\AppCompatFlags\Layers`)
> overrides the manifest and bypasses the relay entirely. Leave it off. If the setting (per-user, or all users
> under `HKLM`) sends the output to a separate window, the program prints a warning there before it pauses.

Source: [`NTFSfastFind/Support/Elevate.cpp`](NTFSfastFind/Support/Elevate.cpp)

## Web resources

* https://www.writeblocked.org/resources/NTFS_CHEAT_SHEETS.pdf
* https://docs.velociraptor.app/docs/forensic/ntfs/
* https://medium.com/search?q=A+Journey+into+NTFS

[Top](#top)
