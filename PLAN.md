# rsHeldFile plan

Written 25 December 2026, after a first experiment. Updated the same day after the field test. Final release is due 23 January 2027.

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

- 11 to 20 January: improvements, mainly from the list under "Next".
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
- The GitHub Action builds the tool from its own source instead of downloading a program, so the version in `uses` is the version that runs. It fails on exit code 2 as well, because a test that could not run should not look green.
- The Windows download is packed by a manual run of the `ci` workflow and attached to the release by hand.
- When only "did not finish" remains, the exit code is 2.
- The three-names limit starts over after a pause of one second plus five hold times.

## Field test, 25 December 2026

Projects came from package lists: the file, cache, configuration, database and logging sections of a Go list, PyPI's 3000 most downloaded packages whose summary has one of those words, and npm and crates.io packages with those keywords. Each list was shuffled with a fixed seed and read from the top. Rules, decided by running and never by reading code: the tests run with a known runner on Linux in under 30 seconds, more pass than fail, and they create at least five files of their own. One library for atomic writes was left out because the first experiment had looked for such projects.

- 153 projects were looked at to get 20 that could be measured: 8 Go, 6 Python, 3 Rust, 3 Node.
- 124 findings in 7 projects, from 9 calls. Each was checked against the source. No false alarm.
- Two of the nine calls are in a library the project uses, not in the project.
- "Changed, cause not shown" appeared in 5 projects, "own setup or cleanup" in 4. The second list was right each time.
- In one project a held file broke the import of the test files, so the `strict` run gave no answer.
- The runs took about 62 Windows minutes in four jobs. Later changes were tried on the saved output, without new runs.

What it showed, and what changed:

1. A path relative to the project was not recognised.
2. A Go test that panics with an error from the project was taken for the test's own mistake.
3. Jest's cache and rustdoc's build folders were held. That broke the runner and made 47 documentation tests fail. Both are skipped now, and two projects that write nothing themselves correctly became "not tested".
4. testify prints errors in Go syntax (`Err:0x20`) and puts the place above the error. Both are read now.
5. pytest leaves one underscore around a long test name. The details of such tests were lost.
6. "Did not finish" now shows the last lines of the run.

## Decision: error 32 without a file name

Rust's errors never name the file. A line with `Os { code: 32` or `(os error 32)` now counts as a finding if the source line that reported it, and the two above it, make no file call of their own. Error 33 is treated the same way. Error 5 is not, because it has other causes. In other languages an error names its file, so an error 32 there about a file that was not held stays in "cause not shown".

## Next

1. A way to say which folders to skip or add. The field test did not need it, so wait for a real case.
2. Rust error 5 without a file name: a rename onto a held file gives it, so these cases are missed today.
3. Two holders on one file, or a longer hold for slow retries, only if someone asks.
4. `spike` holds the first experiment (`matrix.cpp` produced the table in the README). Delete it once that is copied or no longer wanted.
