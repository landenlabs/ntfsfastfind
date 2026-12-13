---
title: Privacy Policy
---

# NTFSfastFind Privacy Policy

**Effective date:** December 13, 2026
**Publisher:** LanDen Labs

NTFSfastFind is a free Windows command-line tool that finds files quickly by reading the NTFS
Master File Table (MFT) of your local drives. This policy explains what the program reads, what
leaves your computer, and what is stored.

## Summary

- NTFSfastFind has **no accounts, no ads, no analytics, no telemetry, no tracking and no crash
  reporting service**.
- It is **free**. There are no fees, subscriptions or purchases.
- LanDen Labs **does not collect, receive or store any of your data**. There is no NTFSfastFind
  server.
- The program **does not use the network** during normal use. Search results are printed only to
  the terminal you run it in (or to a file or pipe that **you** redirect them to).

## Information the program reads on your PC

To find files, NTFSfastFind reads, locally:

- the **NTFS Master File Table** of the drives you name on the command line (`C:` if you don't name
  one). This holds the names, folder locations, sizes, timestamps and attributes of the files on
  that drive. With the `-X` option, it also includes **entries for deleted files** that are still
  in the table,
- basic volume and disk layout information (sector size, partition start, MFT location), used to
  read the table correctly,
- with the `-z` option, ordinary folder listings, using the standard Windows file APIs.

NTFSfastFind **does not open or read the contents of your files**. It reads only the file-system
records that describe them. Results are printed to your terminal and are **not saved** by the program.

## Administrator rights

Reading the MFT requires administrator rights. When you run NTFSfastFind from a normal
(non-administrator) terminal, it asks Windows to start an elevated copy of itself. Windows shows the
standard **User Account Control (UAC)** prompt, and nothing runs elevated unless you approve it.

The elevated copy sends its output back to your terminal over local **named pipes** on your own PC.
These pipes reject connections from other computers, and the program accepts output only from the
elevated copy it started. Nothing is sent over the network. If you decline the UAC prompt, the
program prints a message and exits.

## Network activity

NTFSfastFind makes **no network connections** during normal use, and it doesn't check for updates.

The one exception is a crash. If the program crashes, its built-in crash handler prints a stack
trace to your terminal. To name the functions in that trace, it can ask **Microsoft's public symbol
server** (`msdl.microsoft.com`) for debugging symbols of Windows system files. This happens only if
the Microsoft symbol-server component (`symsrv.dll`) is installed on your PC. The request contains
only the names and versions of the Windows files involved, never your files, search terms or
results. Any symbols downloaded are cached in a `websymbols` folder at the root of your system drive
(for example `C:\websymbols`). Microsoft's privacy policy applies to that service.

## Information stored on your PC

NTFSfastFind has **no settings file, log files or history**, and it doesn't write to the registry.
It writes only what you explicitly redirect, for example `NTFSfastFind -f *.txt c: > results.txt`.

The only exception is the crash-only symbol cache described above. You can delete it at any time.

## Children

NTFSfastFind is a general-purpose utility. It is not directed at children and collects no personal
information from anyone.

## License

NTFSfastFind is open source under the MIT License (see the license header in each source file). You
can read all of its source code on [GitHub](https://github.com/landenlabs/ntfsfastfind) and confirm
what this policy describes.

## Changes to this policy

If the program's behavior changes in a way that affects privacy, this page will be updated and the
effective date above will change. The history of this page is public on
[GitHub](https://github.com/landenlabs/ntfsfastfind/commits/main/docs/privacy.md).

## Contact

For questions about this policy, open an issue at
[github.com/landenlabs/ntfsfastfind/issues](https://github.com/landenlabs/ntfsfastfind/issues).
