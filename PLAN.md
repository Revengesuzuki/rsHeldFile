# rsHeldFile plan

Written 25 December 2026, after a first experiment. Final release is due 23 January 2027.

## What it does

`rsheldfile run -- <test command>` runs the tests normally, then runs them again while a helper holds each new file open for a moment. It prints the tests that fail only when files are held, with the file, the operation and the Windows error code.

Windows only. On any other system it says so and exits with code 2.

## Closest existing tools

- FileMeddler (C#, last push October 2023) locks new files from a second console. It does not run tests or compare runs. It deserves a credit in the README.
- errpath (first release 22 December 2026) injects system call errors, on x86_64 Linux only.

No maintained tool was found that compares two runs of an existing test command on Windows.

## What the experiment measured

Windows Server 2025, build 26100, NTFS, GitHub runner with real-time antivirus off. Hold time 200 ms.

What a call returns while another process holds the file:

| Operation | Holder shares read, write, delete | Holder shares read, write |
|---|---|---|
| Rename the held file | works | 32 |
| Rename another file onto it | 5 | 5 |
| Delete it | works | 32 |
| Rename its folder | 5 | 5 |
| Delete it, then remove its folder | works | 145 |

- A plain folder watcher beat a tight write-then-rename loop: at least 299 of 300 files held in each of the 11 logged runs. DLL injection is not needed.
- In the project trial, half of the files were held within about 2 ms of being created.
- 12 open source projects were tried: two plain runs, then two runs with each kind of holder. Nine had renames in their own code that failed in both held runs. One control that already retries stayed clean.
- The projects were picked because their code renames without a retry, so nine of twelve says nothing about projects in general.

## Traps found, and the rule for each

1. The watcher must never wait for a file. The first version did, fell behind, and reported three projects as clean that were not. Waiting happens on another thread.
2. A program may retry with a new random name each time. After three similar names in one folder, let the next one through. Otherwise it gives up on the folder and runs its tests where nothing is held.
3. A crashed test process reports nothing. Tests that disappear are listed as "did not finish", never as passed.
4. Test setup and cleanup also delete files. A failure that comes only from a delete in test code is listed separately and does not change the exit code.

## First version (by 10 January)

- C++20 and CMake, no third-party code.
- Two holders: `shared` (allows delete) and `strict` (does not). Both run by default and are reported apart.
- Two plain runs and two runs per holder. A test counts only if it passes in both plain runs and fails in both held runs.
- A finding also needs an error line that names a file held in that run. Without it the test is listed as "changed, cause not shown".
- Reads `go test -v` and `-json`, pytest, TAP, `cargo test` and JUnit XML. For anything else it compares only the exit code of the whole command, and says so.
- Starts with a self-check on the same drive. If a held file can still be renamed there, it stops with code 2.
- Every report states files held, files missed, catch delay, hold time and file system. If nothing was held, the result is "not tested".
- Exit codes: 0 nothing found, 1 findings, 2 could not test.
- Opens files for reading only, and only inside the project folder and a temp folder it creates. It never changes system settings.

## Then

- 11 to 20 January: GitHub Action, Windows x64 download, a field test on 20 projects not chosen by reading their code. Every finding is checked by hand, and the false alarm rate goes in the README.
- From 21 January: audits and fixes only. Final release ready on 23 January.

## Limits to state in the README

- It does not imitate any particular antivirus. No vendor documents how long or in what mode it holds files.
- Many tests rewrite a file they created a moment earlier. That is harsher than normal use.
- A program that retries for less than the hold time will fail. The report always shows the hold time.

## Housekeeping

- Actions: the experiment used about 30 Windows minutes. Unit tests for the readers and the comparison run locally on Linux. Windows jobs stay under 5 minutes and run only when needed. No macOS jobs.
- Names of projects with findings stay out of the repository, commit messages and logs until their owners have been told.

## Decisions made while writing the first version

- One more plain run follows whenever something was found. It catches files that an earlier run left behind.
- Test code and project code are told apart by the stack trace (Python, Node) or by reading the source line that reported the error (Go, Rust).
- A failed rename of unknown origin counts. A failed delete of unknown origin does not, because it is usually cleanup.
- Go's `t.TempDir` uses `GOTMPDIR`, so that variable points at the watched folder too. The compiler's `go-build` folders are skipped.
- When only "did not finish" remains, the exit code is 2.
- The three-names limit starts over after a pause of one second plus five hold times.

## Next

1. Field test on 20 projects not chosen by reading their code, every finding checked by hand.
2. GitHub Action and a Windows x64 download.
3. Decide what to do with error 32 when the message names no file. It lands in "cause not shown" today.
4. A way to say which folders to skip or add, if the field test shows a need.
