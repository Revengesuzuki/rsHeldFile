# rsHeldFile plan

Written 25 December 2026, after a first experiment. Updated the same day after the field test and before versions 0.3.0 to 0.5.0. Final release is due 7 January 2027, moved forward from 23 January.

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

Later the same day error 5 was added, with a condition. A rename onto a held file gives it, and so do many other things. The tool now also watches the plain runs and knows which files get renamed there. Error 5 counts only if at least as many such renames were blocked in the held run as there are tests that show it. `tests/windows_tests.cpp` has a Rust project with one case of each kind: a rename onto a held file, and error 5 from opening a folder.

## The five projects with unexplained tests

Each unexplained test of the field test was followed into the source.

| What happened | Projects | What the tool does now |
|---|---|---|
| The program answers "could not save" and drops the error of the rename | 1 | A finding: the rename is missing and lies in the test's temp folder |
| A log is not rotated because the rename failed, and nothing is reported | 1 | A place to look. Logs are not renamed every time, so it is no proof |
| An expired file is not deleted, and the error is dropped | 1 (the first one) | A place to look, because the output names the file |
| The tests' own cleanup fails, and later tests trip over what is left | 1 | A place to look |
| A temp file that deletes itself keeps its name while it is held | 1 | A place to look if the output names it. New row in the README's table |
| A file is moved into another folder, the error is dropped, and the next step finds no file | 1 | Nothing. Windows reports such a move as delete and create, which proves nothing. Written down as a limit |

The first three were run again under Wine with the new version, the others on the saved output of the field test. No Windows run was spent on this.

## Decisions for 0.2.0

- `--skip` and `--watch` exist now. The field test had one real case after all: a helper file of the standard library's tests stopped a whole run. Skipping its name should avoid that; it was not tried on that project.
- Holding one file twice and longer holds for slow retries are not planned. `--hold` covers the second.
- `matrix.cpp` from the first experiment lives in `tests` and checks the README's table on every Windows run. The `spike` branch stays, as the owner asked.
- A blocked rename counts only if every file of that kind was renamed in every plain run, the held file overlaps with it in time, and no later rename of the same kind worked in that folder.

## False alarms in the two new rules, 25 December 2026

45 projects that rename files (23 Go, 15 Rust, 4 Node, 3 Python) ran under Wine with version 0.2.0 or a build close to it. Their test programs were built on Linux. Changed rules were tried on the saved output of the same runs. No Windows minutes were spent on this.

| Rule | Version 0.2.0 | Version 0.3.0 |
|---|---|---|
| Hidden rename | 38 findings, 31 of them with a rename of another test | 50 findings, each with a file of its own test |
| Rust's error 32 without a file name | 48 findings, 3 caused by a helper in the test file | 45 findings, no false alarm |
| Rust's error 5 without a file name | 17 findings in one project, all right | the same 17 |

Most of the 31 tests had a blocked rename of their own, so the verdict was right and the file was wrong. Every finding of the two Rust rules was compared with the source line it names.

What was wrong, and the rule now:

1. The output named a file such as `000003.dat`, and a test in another folder had one too. A path in the output now has to fit the file. A bare name counts only if there are at least as many blocked renames of such a file as tests that name one.
2. A folder called `testlog` was taken for the temp folder of `TestLog`. A test's folder now needs the number that Go and pytest add, and no second test may have the same folder name. pytest cuts names after 30 characters, so parametrised tests often share one.
3. A generated folder belongs to a test if its output names the folder and no other output does. This found 17 more tests in one project.
4. If the output shows error 5 or 32 without a file and the blocked rename is surely the test's own, the rename no longer has to happen every time in the plain runs.
5. Files were judged by name alone. Now the folder counts too, and files and folders are kept apart: a folder `001` is not a temp file `1082232272`.
6. Lost file notices can look like a rename that did not happen. If Windows dropped any, hidden renames are only a place to look.
7. A Go, Rust or Python test that renames files in its own code is not counted under this rule.
8. A Rust test file with a helper that renames or deletes files and returns the error proves nothing with an error that names no file.

Wine differs from Windows here: a folder can be renamed while a file in it is held. The sample tests cover that case on Windows.

## Decisions for 0.3.0

- The report says how many different files each `--skip` left out per held run, or that it matched none. A mistyped name shows up that way.
- When a line fits several held files, the one with the most similar path is shown.
- `--keep` writes the time of each hold next to the path, so that saved runs can be compared again later.

## Rust's error 5 on more projects, 25 December 2026

6807 crates came from crates.io lists about files, configuration, caches and storage. 938 of them have tests and seem to replace files. Crates that call `MoveFileEx` or `ReplaceFile` themselves were taken first, then the ones with the fewest dependencies. Each had 150 seconds to build and 20 seconds per test run under Wine. 36 crates gave a result. With the 15 from the day before that makes 51.

- 48 findings with error 5 and no file name, in 10 crates. All 48 lines were compared with the source: each calls the project, and the project replaces a file there. No false alarm.
- The 31 new ones also ran alone, one test at a time, so that no other test could cause the blocked rename. 22 showed error 5 again. The other 9 are all with the `strict` holder and showed error 32 at the same line, because the temp file itself was held.
- 84 more failures show error 5 and stay under "Changed, cause not shown", in 8 crates. Most come from one crate where many tests fail at once and fewer blocked renames were seen than failures. That is the price of the rule.

What it showed, and what changed:

1. A test opened its own file over several lines and unwrapped the error at the end. The tool looked at two lines only and counted the test. It now reads the whole Rust statement. This was a false alarm of the rule for error 32.
2. If some files of a kind keep their name in the plain runs too, blocked renames of that kind used to prove nothing. Now that number is taken off, and only the rest counts.
3. A killed run left its temp folder behind, and a later run with the same process number stopped. It takes another name now.

Windows needed no run of its own for this. The Rust project in `tests/windows_tests.cpp` covers error 5 there.

## Test folders in TAP and JUnit XML

- Node has no temp folder per test, and its TAP output prints what tests write as comments before or between results. Nothing says which test wrote them. Such comments are not used any more.
- Mocha prints what a test writes just before its result. The tool used to give those lines to the test before. A test that prints its folder can be tied to it now.
- JUnit XML from Go or pytest has the test's name, and both use it for the folder. This works now.
- JUnit 5 names its folders `junit-<number>`. Nothing ties them to a test.
- Times were considered: a rename belongs to the test that was running. Output arrives late and tests run in parallel, so this would tie renames to the wrong test. Not done.

Where a rename stays without a test, the report says that the format does not name the folder, and that a path in the error message helps.

## Why fewer blocked renames were seen, 25 December 2026

The crates with most of the 84 uncounted failures ran again, together with new ones: 31 crates under Wine, 95 such failures in 10 of them. All were followed to the file notices. The rule counts nothing when one blocked rename is missing, so a single unrecognised file could hide 20 tests.

| Cause | Where it mattered | What the tool does now |
|---|---|---|
| Temp names with a time or process number in hexadecimal digits (`tmp-7e0-2e5d88`) looked like different kinds of file | Most of the 84 | Any word of digits, and a hexadecimal one of three or more characters, is one kind |
| Six random letters between a prefix and a suffix, as Rust's `tempfile` makes them | One crate | One kind as well |
| A held temp file gets its final name and stays held, but the tool knew it only by the first name | All 20 on Windows in one project | The hold follows the rename |
| A line above the reported one makes a file call and unwraps its own error | Two crates | Such a line is left out |
| `#[cfg(test)]` before a single statement made the rest of the file look like test code | One crate | It only counts before a module, an `impl` or a function |

16 of the 95 are left. Ten failed in only some of the held runs. Three are renames in the tests' own code. In two, files of the same kind keep their name in the plain runs too. In the last one, several threads write one file and another thread's rename worked.

False alarm of 0.4.0: a test printed the name of its data file, and the tool blamed a blocked rename onto a file of that name in another test's folder. The test had failed because a held lock file could not be deleted. A bare name proves nothing now if the run has another file of that name that no blocked rename touched.

Two readers were wrong as well:

- Cargo: tests with the same name in two test programs shared one output, and a result was lost when a child process printed between the name and the result.
- pytest: a failure message with brackets, such as `assert not [1, 2]`, was read as part of the test's name. The test ended up in "Did not finish".

86 of the new findings were also run alone, one test at a time. All of them failed with error 5 or 32 again, one of them only in one of four tries.

## The last version on Windows, 25 December 2026

One run of 11 minutes: 7 Rust crates from the list above, 3 Go and 2 Python projects known for renaming files. Two gave no answer, one because it has no tests and one because its pytest options need a plugin.

- 287 findings in 10 projects. Every one was compared with the source. No false alarm.
- Rust's own rename passes with the `shared` holder. Since version 1.85 it asks again with POSIX semantics when the first try gives error 5, and NTFS then replaces a file that is open with shared delete. Wine does not support that. So most error 5 results of Rust crates under Wine do not happen on Windows. The ones that do come from crates that call `MoveFileEx` themselves, or through another crate. `matrix.cpp` measures this, and the README's table has a row for it.
- The hold that follows a rename was found here. In one project 20 failures were not counted because the tool saw 19 blocked renames in one run.
- The project names went in and the results came out encrypted. The branch with the script was deleted afterwards.

## Sixteen new projects, written down before the measurement, 26 December 2026

Version 0.5.0 under Wine, on projects that none of the earlier tests used. A name that appears anywhere in the saved notes of those tests is left out.

| Pool | Kept if, outside its tests, it calls | Projects | Run with |
|---|---|---|---|
| All GitHub projects in the awesome-go list | `os.Rename` | 4 | `go test -v` for two, `go test -json` for two |
| The 15000 most downloaded PyPI packages | `os.rename`, `os.replace` or `shutil.move` | 5 | `pytest -rA`, `pytest -v`, JUnit XML for two, `unittest` for one |
| npm packages with a keyword about files, caches, configuration, databases or logs, and tests in the package | `rename` or `renameSync` of `fs` | 4 | `node --test` for two, `mocha --reporter tap` for two |
| The 938 crates of 25 December | `fs::rename`, `persist` or `MoveFileEx` | 3 | `cargo test` |

Each pool is shuffled with the seed 20261226 and read from the top. A project counts if it installs without a compiler or a service, one plain run takes less than 60 seconds, at least one test passes in both plain runs, and at least one file is held. The first ones that qualify are taken, whatever they show. If a pool runs dry, the next pool fills the place and the table says so.

What is counted, by reading the source of every changed test:

- False alarm: a finding whose test did not fail because of a call of the project, or of a library it uses, on a held file. A wrong file or a wrong operation counts as well.
- Missed: a test that failed in every held run for that reason and is not a finding.
- Reader error: the number of tests that passed and failed differs from what the runner itself prints.

### Results, 26 December 2026

The numbers are from 0.5.0, under Wine.

| Pool | Findings | Projects with findings | False alarms |
|---|---|---|---|
| Go | 342 | 3 of 4 | 128, all in one project |
| Python | 71 | 4 of 5 | 20, all in one project |
| Node | 139 | 1 of 4 | none |
| Rust | 0 | 0 of 3 | none |
| Together | 552 | 8 of 16 | 148 in two projects |

Exceptions to the rules above:

- One Go project took 62 seconds for a plain run and was kept. One Python project got 75 seconds, one run per holder and a longer limit.
- One Mocha project ran into the limit of 90 seconds in the held runs, and another did not finish with the `strict` holder. Neither gave a full answer.
- The shuffled PyPI list was lost between two sessions and rebuilt for the last two projects. The projects known from the first session came out in the same places. The names left out then are not all known, so some places may hold a neighbour from the alphabet.
- `unittest` was tried with the discovery options that find tests, in a fixed order. From place 1472 of the list on, only packages whose tests use `TestCase` and never import pytest were downloaded.

What it showed. Each point has a test that failed before the change:

1. False alarm: Go reports the line that called a test helper. The helper deleted the held file itself, and the tool took it for the project. It now reads the helpers in the test files of that folder and compares their message.
2. False alarm: `unittest` removes a temp folder after the test, and pytest then shows frames from the standard library only. The tool counted that as the project's failure. All 10 steady tests of one project failed this way, with both holders.
3. Wrong reader: `python -m unittest -v` prints `... ok` like Cargo. Nine tests whose description starts with "test" were read as Cargo tests, the other 8500 were ignored, and the report said that nothing was wrong. There is a reader for `unittest` now, and Cargo's needs the line `running N tests`. From the same saved output the new reader finds 44 failures. All 44 come from calls in the project.
4. Wrong operation: a Go library words its rename as `replace a b`. The report called it an open or a delete. The message at the top of a JUnit XML entry had a similar problem: it does not say what was called.
5. Missed in 3 projects: the program could not delete its temp file and said nothing, and the test found the file. This counts now if the output names the file, with the `strict` holder only.
6. Missed in 2 Rust projects: the test returned its error, so no line was printed. The tool now reads the test function.
7. Missed in Node and pytest: an assertion that quotes an error was taken for the place of the call. In pytest it looks like `where 1 = <Result PermissionError(13, ...)>.exit_code`. 13 tests of one project were in "own setup or cleanup" for that reason and are findings now.
8. The report showed `duration_ms` as the output of Node tests, and nothing at all for a test that printed nothing.
9. When the last plain run stopped early, every changed test without a result in it was listed under "Still fails without a holder". Such tests keep their place now, and the report says how many were not checked again.

Points 1, 4, 5, 6 and 7 for Node were also computed from the saved output of earlier runs: 7 projects from Windows and 31 crates under Wine. They gave 7 new findings, no finding was lost, and each new one is right by its source. That output was not at hand for the points about Python.

Numbers of tests: `unittest` runs a test class again in every module that imports it, under the same name. 8530 tests were run and 8357 names are listed. In the other Python projects and in Node the numbers matched the runner's own total where they were checked. Go and Cargo were not compared.

478 tests of one project fail with the `shared` holder and give no reason. They use SQLite, which deletes its journal after every change. Wine keeps the name of a deleted file until it is closed, SQLite then finds the journal again and undoes the change. A small test of our own with Python's `sqlite3` fails the same way under Wine and passes on Windows Server 2025, with the `DELETE` journal and with `WAL`. So this is Wine alone, and such failures under Wine say nothing.

Still open: in Node, a program that answers "500" for a failed rename stays unexplained, as the README says.

## Failures that come and go

"Failed in some held runs only" said nothing but "Not counted". It now says how many runs failed, shows the output, and explains that a held file and timing are behind it where an error is shown. The last lines of the report count these tests.

A longer `--hold` hardly makes them steadier. Three Go projects under Wine, three runs per holder, failures of tests that pass in the plain runs, both holders added up:

| Project | `--hold` | Failed in all three runs | Failed in one or two |
|---|---|---|---|
| A | 50 | 221 | 177 |
| A | 200 | 336 | 80 |
| A | 1000 | 306 | 94 |
| B | 200 | 1 | 1 |
| B | 1000 | 1 | 1 |
| C, `shared` only | 200 | 3 | 7 |
| C, `shared` only | 1000 | 6 | 5 |

With the `strict` holder the last project did not finish within 25 minutes at 1000 ms.

With 50 ms failures are lost, and with 1000 ms about as many come and go as with 200 ms. The hold time is probably not the cause: the numbers of files that were held, missed and let through differ from run to run as well. The report therefore does not suggest a longer `--hold`.

## What is left on the spike branch

Nothing that main needs. `matrix.cpp` lives in `tests` in a newer form. `holder.cpp`, `writer.cpp`, `trial.py` and `spike.yml` are the first experiment, and its numbers are in this file. The branch stays because the owner asked for it.

## The action and the package of 0.6.0, 26 December 2026

A workflow without a checkout of this repository wrote a small Python project with `unittest`, called the action as `@v0.6.0`, then downloaded the zip from the release page and ran it on the same project. Both found the one rename that fails, with the right line, and ended with exit code 1. The action needed 64 seconds, of which the tests took nine. The branch with this workflow is deleted.

## Thirteen more projects, written down before the measurement, 26 December 2026

Version 0.6.0 under Wine. The rules are those of the sixteen projects above, with these differences:

| Pool | Kept if, outside its tests, it calls | Projects | Run with |
|---|---|---|---|
| The 15000 most downloaded PyPI packages, tests with `TestCase` and without `import pytest` | `os.rename`, `os.replace` or `shutil.move` | 4 | `unittest -v` |
| The same list, tests with functions called `test_` | the same | 2 | `pytest -rA` for one, JUnit XML for one |
| All GitHub projects in the awesome-go list | `os.Rename` | 3 | `go test -v` for two, `go test -json` for one |
| npm packages with the keywords used before, with Mocha or `node --test` | `rename` or `renameSync` of `fs` | 2 | TAP |
| 4250 crates from the file, cache, configuration, database and log lists of crates.io | `fs::rename`, `persist` or `MoveFileEx` | 2 | `cargo test` |

- The seed is 20261227. Every name in the notes of the earlier tests is left out.
- A project with fewer than two tests, or whose tests need a network, does not count.
- `unittest` gets the discovery options `-s tests -t .`, `-s test -t .`, `-s tests`, `-s test`, `-s src`, `-p *_test.py` and `-p *test*.py`, in this order after the plain command. The first that finds more than one test is used.
- The three counts stay: false alarm, missed, reader error. A line that names the wrong place in the source is a false alarm too.

The number of Go and Cargo tests is checked separately, on Linux, because Wine changes nothing about the output format. The first 10 Go projects and the first 10 crates of the pools whose tests run are taken. Go is run twice, with `-v` and with `-json`. The final `pass`, `fail` and `skip` events of the JSON run are counted by a script that does not use the tool's code. For Cargo the script adds up the lines that start with `test result:`.

### Results, 26 December 2026

Fourteen projects were measured, because one `unittest` project shipped without its test data: 240 of its 242 tests fail anyway. It stays in the list, and a fifth one was added. Findings of 0.6.0, under Wine:

| Pool | Findings | Projects with findings | False alarms |
|---|---|---|---|
| Python, `unittest` | 112 | 4 of 5 | 2 in one project |
| Python, pytest | 39 | 1 of 2 | 5 in one project |
| Go | 23 | 2 of 3 | none |
| Node | 8 | 2 of 2 | none |
| Rust | 4 | 1 of 2 | 4 in one project |
| Together | 186 | 10 of 14 | 11 in 3 projects |

In 7 of the 11 the test did fail because of the project, but the report named the wrong file or operation. The four Rust ones are plainly wrong. The two crates ran with a build that had the Python changes below. 0.6.0 gives the same result on their saved output.

What it showed. Each point has a test that failed before the change:

1. Missed, 14 tests: the test puts a function of its own in the place of `os.replace` and calls the real one from there. The deepest frame is then in the test. The call now belongs to the project if the project's line makes a file call and the line in the test names none.
2. Missed, 3 tests: pytest quotes the traceback of a child process inside its own message, with an `E` before each line.
3. Missed, 2 tests: a program could not delete its temp folder because a file in it was held, and said nothing. The rule for temp files covers such folders now, with the `strict` holder only. The name needs a random part, and the test's own temp folder does not count.
4. Missed, 2 tests: the test's cleanup trips over a temp file that is only there because the program's rename failed. That rename is reported now.
5. False alarm: the source lines of a Python traceback were read as messages. `raise PermissionError(errno.EACCES, ...` looked like an error.
6. An error that a function in the test raises itself, to see what the project does, no longer counts. Neither does the one that the project makes of it.
7. False alarm: a bare file name was tied to a rename in the folder of another test.
8. `assertRaises` of `unittest` cuts off the traceback of the exception it catches. Such findings said "file access" and named no operation. The traceback before it in the chain is used now.
9. False alarm, two Rust tests: the test opens a file with `share_mode(0)` to see whether anybody still has it open. An error 32 without a file name in such a test file proves nothing.

With these changes the saved output of the same runs gives 202 findings in 9 projects. The pytest project was run again, because its XML was not saved. Six findings are still wrong. All six are in that project, the project did fail there, and the report names a rename that the test only imitates. Wine reported no files at all in folders that were a few milliseconds old, so the tool did not know that this rename never happens in the plain runs. Windows has not been tried for this.

Still missed:

- 15 tests of a `unittest` project where the command line of the program answers with exit code 1. The cleanup shows the file, but files of that kind are not renamed in every plain run.
- 6 Node tests: the program ignores that it could not delete its temp file. The test says "Missing expected rejection" and names no file, and TAP names no folder.
- 3 pytest tests where `pytest.raises` compares the message, and one Rust test whose error type hides the code.

54 tests failed with the `shared` holder only because Wine keeps the name of a deleted file. 30 of them use SQLite. In the other 24 the output says that something deleted is still there.

### Numbers of tests

| Runner | Projects | Tests in the runner's own count | Read by the tool |
|---|---|---|---|
| `go test -json` | 10 | 2312 | the same in all 10 |
| `go test -v` | 10 | 2312 | the same in 8 |
| `cargo test` | 10 crates | 1867 | the same in all 10 |

In the two others a test ran into the limit of 120 seconds in the `-v` run only, so the runs were different. There the tool has as many results as the output has result lines, 81 and 433. A test that was running when the process died is listed without a result, in both formats. All five `unittest` projects match the line `Ran N tests`, except where a whole class failed in its setup, which counts as one there.

## Fifteen more projects, written down before the measurement, 26 December 2026

Version 0.6.1 under Wine. All projects so far were picked because they rename files. Four of these never do. They only delete, which is the other call that a held file breaks.

| Pool | Kept if, outside its tests, it calls | Projects | Run with |
|---|---|---|---|
| The 15000 most downloaded PyPI packages, tests with functions called `test_` | `os.rename`, `os.replace` or `shutil.move` | 3 | `pytest -rA`, `pytest -v` and JUnit XML |
| The same list | `os.remove`, `os.unlink`, `.unlink()` or `shutil.rmtree`, and none of the three above | 2 | `pytest -rA` and JUnit XML |
| The same list, tests with `TestCase` and without `import pytest` | `os.rename`, `os.replace` or `shutil.move` | 2 | `unittest -v` |
| All GitHub projects in the awesome-go list | `os.Rename` | 2 | `go test -v` and `go test -json` |
| The same list | `os.Remove` or `os.RemoveAll`, and no `os.Rename` | 1 | `go test -v` |
| npm packages with the keywords used before, with Mocha or `node --test` | `rename` or `renameSync` of `fs` | 2 | TAP |
| The same list | `unlink`, `rm`, `rmdir` or their `Sync` forms, and no `rename` | 1 | TAP |
| 4259 crates from the lists used before | `fs::rename`, `persist` or `MoveFileEx` | 2 | `cargo test` |

- The seed is 20261228. Every name in the notes of the earlier tests is left out.
- The other rules and the three counts are those of the thirteen projects above.
- Added after the first four Python projects, which held 0 to 6 files per run and showed nothing: a project needs at least 20 held files in one run, and its tests must mention temp folders or temp files at least 10 times. The four stay in the count. pytest also gets `--continue-on-collection-errors`, because most projects that did not start only lacked one test dependency.
- Few npm packages ship tests, so the rule about temp files in the tests was dropped for them again.

### Results, 26 December 2026

Sixteen projects ran, one of them with two runners: 9 Python, 3 Go, 2 Node, 2 Rust. Five of them only delete. A second Node project was dropped, because its tests take longer than the limit. Findings of 0.6.1, under Wine:

| Pool | Findings | Projects with findings | False alarms |
|---|---|---|---|
| Python, pytest | 36 | 4 of 8 | 17 in 2 projects |
| Python, `unittest` | 7 | 2 of 2, one of them also in the row above | 2 in one project |
| Go | 1 | 1 of 3 | none |
| Node | 19 | 2 of 2 | 10 in one project |
| Rust | 21 | 2 of 2 | 1 in one project |
| Together | 84 | 10 of 16 | 30 in 4 projects |

In 4 of the 30 the project had failed, but the report named the wrong file or operation. The other 26 were cleanups of the tests. The four projects that held fewer than ten files gave no findings.

What it showed. Each point has a test that failed before the change:

1. False alarm, 16 tests: pytest prints the arguments of the functions in a traceback, such as `exc = PermissionError(13, ...)`. When `tempfile.TemporaryDirectory` could not remove the test's own folder, that line was taken for an error of unknown origin. It counts now only if no other line shows an error for the same file.
2. False alarm, 10 tests: `node --test` prints `code: 'EBUSY'` under the error. That line does not say what was called, so a failed `afterEach` counted. It is ignored now next to a line that does say it, and a failure of the type `hookFailed` without a place belongs to the test.
3. Wrong file, 3 tests: `12345.ext` looked like a temp file, but the project uses that name in every run. A name without its folder counts now only if the plain runs have no file of that name.
4. Wrong operation, 1 test: the output named `x.md` and a held temp file. The report showed a rename onto another `x.md`. A held file with a random name now decides which folder the test is in.
5. Missed, 2 tests: an error from the promises of `node:fs` has no stack. A failed delete counts now if no test file of the project deletes anything.
6. Missed, 11 tests of a project from the thirteen above, which was run again for this: the command line of the program answers with exit code 1 and the cleanup shows the temp file. This counts now if the test also failed by itself and the run has more such files than the plain runs.
7. Seven tests got a new name in every run, because their parameters come from a set. They were listed as "Did not finish", which alone gives exit code 2. A name that the last plain run does not know either is left out now, and the report says how many there were.

New in the report: held temp files that the program did not delete, when no test shows them. In the Node project of the thirteen whose 6 tests say only "Missing expected rejection", the list has exactly the 6 files of those tests. Go and pytest name the folder after the test, so the list is not made for them.

With these changes the same runs give 58 findings in the same 10 projects, and each one fits the source. The two projects with JUnit XML were run again, because their XML was not saved.

Still missed:

- One `unittest` test and one Rust test in which the program hides that it could not delete a file. In the first the cleanup shows the file, but the test's own cleanup would have failed on it as well. In the second the output names no file.
- The 6 Node tests above are not counted, only listed.

Files in new folders: the Windows tests make 50 folders with a folder in each, and write and rename a file there at once. The plain run saw all 50 files and all 50 renames, on Windows Server 2025 and under Wine. So young folders alone do not explain the six findings above that name a wrong file. Their cause is open again.

A failure can also spread. When a rename or a cleanup fails, tests that share the folder find files they do not expect. 17 such tests in three projects are under "Changed, cause not shown".

## The six wrong names, 26 December 2026

They are explained. Wine loses the notices, but only after one particular thing: a folder is renamed and then deleted, and the next new folder gets the inode number of the deleted one. From then on Wine reports nothing about files in new folders. A sample that does this and goes on with 20 folders gets 0 of 20 files reported. With the temp folder on `tmpfs`, which never uses a number twice, it is 20 of 20. The project swaps folders this way, so its plain runs had no notices for 44 of 97 test folders, and the tool did not see that the named file always keeps its name there.

With all notices the six are gone. The same run showed two weaknesses that do not depend on Wine:

1. Tests that differ only in a parameter have folders that differ only in a number, and the tool treats such folders as one. If one of these tests renames `src.txt`, the report could show that rename for a sister test that never does it. A file that keeps its name under the same path in every plain run is left out now.
2. A test stopped at a temp file that was still there. The report showed the rename that comes later in the test. If the output gives the whole path of a held temp file, renames of other files in the test's folder do not count now.

The project now gives 55 findings and each fits the source. The Windows tests got the swapped folder: Windows Server 2025 reports all 20 files and all 20 renames there, so this is a fault of Wine only. From here on the measurements under Wine have the temp folder and the projects on `tmpfs`. Earlier Wine results may lack notices in projects that swap folders.

## Sixteen more projects, written down before the measurement, 26 December 2026

The build with the two changes above, under Wine. 0.6.2 is run over the saved output of the same runs, so both versions can be compared.

| Pool | Kept if, outside its tests, it calls | Projects | Run with |
|---|---|---|---|
| The 15000 most downloaded PyPI packages, tests with functions called `test_` | `os.rename`, `os.replace` or `shutil.move` | 4 | `pytest -rA`, `pytest -v`, JUnit XML twice |
| The same list | `os.remove`, `os.unlink`, `.unlink()` or `shutil.rmtree`, and none of the three above | 2 | `pytest -rA` and JUnit XML |
| The same list, tests with `TestCase` and without `import pytest` | `os.rename`, `os.replace` or `shutil.move` | 2 | `unittest -v` |
| All GitHub projects in the awesome-go list | `os.Rename` | 2 | `go test -v` and `go test -json` |
| The same list | `os.Remove` or `os.RemoveAll`, and no `os.Rename` | 1 | `go test -v` |
| npm packages with the keywords used before, with Mocha or `node --test` | `rename` or `renameSync` of `fs` | 2 | TAP |
| The same list | `unlink`, `rm`, `rmdir` or their `Sync` forms, and no `rename` | 1 | TAP |
| The crates from the lists used before | `fs::rename`, `persist` or `MoveFileEx` | 2 | `cargo test` |

- The seed is 20261229. Every name in the notes of the earlier tests is left out.
- A project needs at least 20 held files in one run and two steady tests. Except for npm, its tests must mention temp folders or temp files at least 10 times. Projects that do not reach this are skipped and not counted.
- The limits for time and the three counts stay: false alarm, missed, reader error. A line that names the wrong file, operation or place is a false alarm.
- To find what is missed, every test under "Changed, cause not shown" and "Failed in some held runs only" is compared with the source as well.

- Changed during the measurement: Python 3.13 copies files with `CopyFile2`, which this Wine does not have, so every project that calls `shutil.copy2` crashed. Partway through, Python was changed: it uses its older way of copying under Wine. The seven projects that had crashed there were put back at the front of their lists. The Python projects of the earlier Wine tests were drawn without such projects.

### Results, 26 December 2026

Fourteen projects ran, one of them with two runners: 7 Python, 3 Go, 2 Node, 2 Rust. Four of them only delete. The npm list had no second project that renames files and meets the rules, so there is one less than planned. A project whose tests ran into the limit of 90 seconds was dropped.

| Pool | Findings of 0.6.2 | False alarms of 0.6.2 | Findings of 0.6.3 |
|---|---|---|---|
| Python, pytest | 61 in 3 of 6 projects | 21 in 2 projects | 82 in 4 projects |
| Python, `unittest` | 61 in 1 of 2 projects, also in the row above | none | 61 |
| Go | 14 in 2 of 3 projects | none | 14 |
| Node | 1 in 1 of 2 projects | none | 1 |
| Rust | 25 in 2 projects | none | 25 |
| Together | 162 in 8 of 14 projects | 21 in 2 projects | 183 in 9 projects |

In 19 of the 21 the project had failed, but the report named the wrong file. The other 2 were cleanups of the tests. All findings of 0.6.3 fit the source. The two about one Rust project are vague: they show the lock error 33 that came after a rename failed without a message.

What it showed. Each point has a test that failed before the change:

1. Wrong file, 19 tests: pytest shows two failures for a test whose cleanup fails as well. The tool judged every error by the first traceback, so it missed the project's own error 5 or 32 and fell back to a rename that it guessed. In two more tests nothing was found at all. Each error is judged by its own traceback now.
2. False alarm, 2 tests: in JUnit XML the message comes before the tracebacks. It belongs to the last error, and the tool took the first.
3. Missed, 21 tests of one project: the program prints the error, and the test compares what it printed. The traceback leads to the assertion in the test, so the failure was listed as the test's own. The place is unknown there, and the finding counts unless the test renames or deletes files itself. The same goes for captured output. 4 tests in the project of the six wrong names, where `pytest.raises` compares the message, are found by this too.
4. Mocha runs no more tests of a suite after one of its hooks failed. 3 tests were listed as "Did not finish" without a reason. They show the error of the hook now.
5. Python writes letters that its output cannot show as `\u6d4b`. A held file with such a name was not recognised, 1 test.
6. When a cleanup trips over a temp file that the program left, the report could show the file from one run and the output from another.

Still missed:

- 6 pytest tests with JUnit XML: the program prints the error, and by default pytest leaves printed text out of the XML. With `pytest -rA` the same project has 37 findings instead of 21, and 5 of the 6 are among them.
- 3 Node tests: the program could not delete an old file, which it hides on purpose. The cleanup in `finally` then replaced the message of the assertion.
- The 3 Mocha tests of point 4. The program's own `clear()` failed, but Node gives no place for it and another part of the tests deletes files. They are listed with the file and do not count.
- One Rust test with `assert!(x.is_ok())`.

Deleted files that show up again after a delete with the `shared` holder, and folders that are "not empty" because of them, come from Wine, which keeps the name until the last handle is closed. 11 of the 21 new findings in point 3 are from the `shared` holder and may not happen on Windows.

## Printed text in JUnit XML, 26 December 2026

Tried with the current version of each runner, on Linux, with one failing test that prints a line to each stream.

| Writer | Where the printed text is |
|---|---|
| pytest | nowhere by default. With `junit_logging` (`system-out`, `system-err`, `out-err` or `all`) in `<system-out>` and `<system-err>` of the test, after the failure |
| unittest-xml-reporting | in both elements of the test, after the failure |
| Vitest | in both elements of the test, before the failure |
| CTest | in `<system-out>` of the test. The failure itself only says "Failed" |
| go-junit-report | in the failure of a failed test, in `<system-out>` of a passed one |
| gotestsum | in the failure |
| jest-junit | nowhere by default. With `includeConsoleOutput` in one `<system-out>` for the whole file, as JSON |
| Node's own `junit` reporter | nowhere |
| cargo-nextest (source read, not run) | in both elements of a failed test |

The tool already took this text, because it took everything inside a test. Three things went wrong with it, and each has a test that failed before the change:

1. pytest starts the element on the line where the traceback ends, and its heading is `Captured Out` instead of `Captured stdout`. The tool did not see that the text was only printed. In one project of the last measurement 18 of 40 failures were listed as the test's own because of this.
2. Vitest puts the text first, so the report showed a printed line instead of the failure.
3. For unittest-xml-reporting a test that renames or deletes files itself was not treated like one in pytest.

The printed text now always follows the failure, under a heading of its own. Where the failure has no text, as with CTest, there is no heading: the output of a whole test program stands there. Text that belongs to a whole file and not to one test is not used.

## Seventeen more projects, written down before the measurement, 26 December 2026

The build with the change above, under Wine, with the temp folder and the projects on `tmpfs`. 0.6.3 is run over the saved output of the same runs.

| Pool | Kept if, outside its tests, it calls | Projects | Run with |
|---|---|---|---|
| The 15000 most downloaded PyPI packages, tests with functions called `test_` | `os.rename`, `os.replace` or `shutil.move` | 4 | JUnit XML with `junit_logging=all` twice, `pytest -rA`, JUnit XML |
| The same list | `os.remove`, `os.unlink`, `.unlink()` or `shutil.rmtree`, and none of the three above | 2 | JUnit XML with `junit_logging=all`, `pytest -rA` |
| The same list, tests with `TestCase` and without `import pytest` | `os.rename`, `os.replace` or `shutil.move` | 2 | `unittest -v`, unittest-xml-reporting |
| npm packages with the keywords used before, with Vitest or Jest | `rename` or `renameSync` of `fs` | 3 | JUnit XML from Vitest or jest-junit |
| The same list | `unlink`, `rm`, `rmdir` or their `Sync` forms, and no `rename` | 1 | the same |
| All GitHub projects in the awesome-go list | `os.Rename` | 2 | `go test -v` and `go test -json` |
| The same list | `os.Remove` or `os.RemoveAll`, and no `os.Rename` | 1 | `go test -v` |
| The crates from the lists used before | `fs::rename`, `persist` or `MoveFileEx` | 2 | `cargo test` |

- Vitest and Jest were in none of the earlier tests. The npm packages with Mocha or `node --test` that rename files are used up.
- The seed is 20261230. Every name in the notes of the earlier tests is left out.
- A project needs at least 20 held files in one run and two steady tests. Except for npm, its tests must mention temp folders or temp files at least 10 times. Projects that do not reach this are skipped and not counted.
- The limits for time and the three counts stay: false alarm, missed, reader error. A line that names the wrong file, operation or place is a false alarm.
- To find what is missed, every test under "Changed, cause not shown" and "Failed in some held runs only" is compared with the source as well.

- Changed during the measurement: the first Vitest project stopped in every `strict` run, because Vitest renames its own temp files and one of them was held. The tool leaves those files alone now, and the npm projects were run again with that build. The Windows tests run a small Vitest sample for this. The other fixes below were made while the measurement went on. All results of the new version come from the final build and the saved output.

### Results, 26 December 2026

Sixteen projects ran: 8 Python, 3 Go, 3 npm, 2 Rust. No npm package that only deletes files met the rules, so there is one less than planned. The first npm project was dropped: apart from the files of Vitest nothing was held there. One Go project ran into the limit of 90 seconds and the next one in the list took its place. The Python lists were too short and were continued further down the pool.

| Pool | Findings of 0.6.3 | False alarms of 0.6.3 | Findings of 0.6.4 |
|---|---|---|---|
| Python, pytest | 26 in 4 of 6 projects | 2 in 1 project | 25 in 4 projects |
| Python, `unittest` | 6 in 1 of 2 projects | 3 in 1 project | 3 in 1 project |
| Vitest | none in 3 projects | none | 4 in 1 project |
| Go | 11 in 3 of 3 projects | none | 13 in 3 projects |
| Rust | 39 in 2 of 2 projects | none | 39 in 2 projects |
| Together | 82 in 10 of 16 projects | 5 in 2 projects | 84 in 11 projects |

All five false alarms were cleanups of the tests. All 84 findings of 0.6.4 fit the source, except that some in one of the Rust projects name the file of another test (found later, see the next measurement). For the Vitest projects 0.6.3 is shown better than it is: it would have held Vitest's files as well.

What it showed. Each point has a test that failed before the change:

1. False alarm, 3 results: JUnit XML from `unittest` starts with the message of the error, without the name of the exception. The tool judged that line before the traceback, found no place for it and counted it.
2. False alarm, 2 results: a test with threads failed with an `ExceptionGroup`. Python draws a margin of `|` around the tracebacks in it, so the tool found no traceback above the errors.
3. Missed, 4 tests: Vitest printed the program's error before the failure. The tool took the place of the failure in the test for the place of the error.
4. Missed, 1 test: the program printed the error of its own rename, and the test itself deletes another file. The held file is one that the plain runs always rename, so the failure is the program's.
5. Missed, 1 test: the program logs a failed delete and goes on. In Go such a line has no place in the source. It counts if no test in the folder deletes files.
6. Missed, 1 test: the program hides that it could not delete its temp file, and the test finds its folder not empty. The file lies in the temp folder that has the test's name.
7. Files that pytest or Vitest cannot load give one result for the file and none for its tests. 6 tests were listed as "Did not finish" without a reason, with both holders.

Still missed:

- 1 `unittest` test: the program hides the failed rename. JUnit XML does not name the test's folder. The report lists the rename without a test.
- 3 Rust tests: the program hides the error, and the test fails with `None` or a list that is not empty. Tests of a Rust program share one process, and nothing in the output names the file.

Not pursued from the list of the last measurement:

- A hidden delete under a failed cleanup in Node's `finally`: the cleanup fails on the held file as well, so the test would fail even if the program did everything right.
- A delete without a place in Mocha: Node's promises give none, and with another deleting test in the project there is no telling them apart.
- `assert!(x.is_ok())` in Rust: the same as the Rust tests above. One blocked rename and one such test would fit together, but both Rust projects here had several blocked renames in a run.

## Eighteen more projects, written down before the measurement, 26 December 2026

0.6.4 under Wine, with the temp folder and the projects on `tmpfs`. If a rule changes on the way, both versions are run over the saved output of the same runs.

| Pool | Kept if, outside its tests, it calls | Projects | Run with |
|---|---|---|---|
| npm packages with Jest in their `test` script | `rename` or `renameSync` of `fs` | 4 | jest-junit |
| The same list | `unlink`, `rm`, `rmdir` or their `Sync` forms, and no `rename` | 2 | jest-junit |
| npm packages with Vitest in their `test` script | `rename` or `renameSync` of `fs` | 2 | JUnit XML from Vitest |
| The 15000 most downloaded PyPI packages, tests with functions called `test_` | `os.rename`, `os.replace` or `shutil.move` | 3 | `pytest -rA`, JUnit XML, `pytest -v` |
| The same list | `os.remove`, `os.unlink`, `.unlink()` or `shutil.rmtree`, and none of the three above | 1 | `pytest -rA` |
| The same list, tests with `TestCase` and without `import pytest` | `os.rename`, `os.replace` or `shutil.move` | 1 | `unittest -v` |
| All GitHub projects in the awesome-go list | `os.Rename` | 2 | `go test -v` and `go test -json` |
| The same list | `os.Remove` or `os.RemoveAll`, and no `os.Rename` | 1 | `go test -v` |
| The crates from the lists used before | `fs::rename`, `persist` or `MoveFileEx` | 2 | `cargo test` |

- The npm list is new. It has the packages found with 55 keywords, up to 750 for each, from `file` and `cache` to `cli`, `build` and `plugin`. 12000 of them, drawn at random, were asked for their `test` script. The keywords used before gave no package with Jest that could be run.
- The seed is 20261231. Every name in the notes of the earlier tests is left out.
- The other rules stay as they were: at least 20 held files in one run, two steady tests, and at least 10 mentions of temp folders or temp files in the tests except for npm. Projects that do not reach this are skipped and not counted. If a list runs out, the results say so.
- The limits for time and the three counts stay: false alarm, missed, reader error. A line that names the wrong file, operation or place is a false alarm.
- Every finding is compared with the source. So is every test under "Changed, cause not shown", "Failed in some held runs only" and "The test's own setup or cleanup".

### Results, 27 December 2026

Nineteen projects ran: 3 Go, 5 Python, 4 with Jest, 4 with Vitest, 3 Rust. The Jest lists ran out. Of the 12000 packages 1131 use Jest, and of the rest, which were then asked as well, 1688 do. Two packages from the rename list and two from the delete list met the rules, so there are two fewer than planned. A third one was left out because it is a second edition of one that had already run. Two more Vitest projects and one more Rust project ran than planned.

| Pool | Findings of 0.6.4 | False alarms of 0.6.4 | Findings of 0.6.5 |
|---|---|---|---|
| Go | 180 in 3 of 3 projects | none | 211 in 3 projects |
| Python, pytest | 15 in 2 of 4 projects | none | 15 in 2 projects |
| Python, `unittest` | 12 in 1 of 1 project | none | 12 in 1 project |
| Jest | 2 in 2 of 4 projects | none | 7 in 3 projects |
| Vitest | 51 in 3 of 4 projects | none | 57 in 3 projects |
| Rust | 15 in 2 of 3 projects | 9 in 1 project | 24 in 3 projects |
| Together | 275 in 13 of 19 projects | 9 in 1 project | 326 in 15 projects |

All findings of 0.6.5 fit the source, and the held file was compared with the path in the output for each of them. In all nine false alarms the project did fail, but the report named the file of another test. Seven of the 326 come from runs of single tests (point 1), which were made later with the final build.

What it showed. Each point has a test that failed before the change:

1. Missed, 7 results: the program hides that its rename failed, and nothing in the output shows whose file it was. Cargo, `unittest`, Jest and Vitest can run one test alone, so the tool now does that, without a holder and with one. Then every file belongs to that test. The answer counts only if no other test ran, the test passes alone without a holder, and neither the test nor a helper next to it renames files. The two gaps left from the last measurement are of this kind. New runs of those projects with 0.6.5 find the `unittest` test, and two Rust tests that fail with `None`.
2. Missed, 31 results: in Go a failed delete was not counted if any test in the folder deletes files and stops on the error. Only functions that are not tests themselves can be such helpers.
3. Missed, 5 results: in Jest the test failed because of a hidden rename, and then its cleanup failed on the same file. Node's promises give no place for the cleanup, so it was not recognised as one.
4. Missed, 3 results: Vitest printed the program's error in a comparison. The tool took the place of the comparison for that of the call.
5. False alarm, 9 results: every test had a file of the same name in a folder of its own, and the tool took the first. It now compares the whole path in the output. In one crate of the last measurement the same thing happened. It was overlooked there, because operation and error were right. On new runs of that crate 0.6.4 names the wrong file for 9 of 34 failures and 0.6.5 for none.
6. No answer: one crate rotates its log many times within one hold. The number of holds that the tool kept in mind doubled again and again, until the system stopped it at more than 5 GB.
7. After that crash its folder for the check before the first run was still there, and a later run with the same process number refused to start.

Still missed:

- 2 tests, one in Jest and one in Vitest: the program hides that it could not delete a file. The notices of the folder show that the file stayed, but not whether the program or the cleanup of the test should have deleted it. Counting that would blame projects for cleanups, so hidden deletes are left out of point 1.

Not counted as missed: 13 results in three projects with the `shared` holder. They look like deleted files that are still in their folder until the holder lets go. Wine does that. Windows Server 2025 does not, see the table in the README.

## Another eighteen projects, half of them from their repositories, 27 December 2026

Written down before the measurement. 0.6.5 under Wine, with the temp folder and the projects on `tmpfs`. If a rule changes on the way, both versions are run over the saved output of the same runs.

| Pool | Kept if, outside its tests, it calls | Projects | Run with |
|---|---|---|---|
| npm packages with Jest in their `test` script, source and tests from their GitHub repository | `rename` or `renameSync` of `fs` | 5 | jest-junit |
| The same list | `unlink`, `rm`, `rmdir` or their `Sync` forms, and no `rename` | 2 | jest-junit |
| npm packages with Vitest, from their repository in the same way | `rename` or `renameSync` of `fs` | 2 | JUnit XML from Vitest |
| The 15000 most downloaded PyPI packages, tests with functions called `test_` | `os.rename`, `os.replace` or `shutil.move` | 2 | `pytest -rA`, `pytest -v` |
| The same list | `os.remove`, `os.unlink`, `.unlink()` or `shutil.rmtree`, and none of the three above | 1 | `pytest -rA` |
| The same list, tests with `TestCase` and without `import pytest` | `os.rename`, `os.replace` or `shutil.move` | 1 | `unittest -v` |
| All GitHub projects in the awesome-go list | `os.Rename` | 3 | `go test -v` and `go test -json` |
| The crates from the lists used before | `fs::rename`, `persist` or `MoveFileEx` | 2 | `cargo test` |

- Most npm packages leave their tests out of the package. So far only those that ship them could be measured. Now the published package is searched for the call, and then the source and the tests come from the default branch of the repository that the package names. Packages that share a repository with others are left out.
- For Jest and Vitest the tests must also call `os.tmpdir`, `mkdtemp` or a library for temp files at least once. Without that they seldom write files.
- The npm names come from the 55 keywords of the last measurement, up to 750 for each. The seed is 20270102. Every name in the notes of the earlier tests is left out.
- The other rules stay as they were: at least 20 held files in one run, two steady tests, and for Go and Python at least 10 mentions of temp folders or temp files in the tests. Projects that do not reach this are skipped and not counted. If a list runs out, the results say so.
- The limits for time and the three counts stay: false alarm, missed, reader error. A line that names the wrong file, operation or place is a false alarm.
- Every finding is compared with the source, and the held file it names with the path in the output. So is every test under "Changed, cause not shown", "Failed in some held runs only" and "The test's own setup or cleanup".
- Runs of single tests with Jest are looked at separately. Until now they were tried only with a small sample.

### Results, 27 December 2026

Seventeen projects ran and sixteen gave an answer: 3 Go, 2 Python, 7 with Jest, 2 with Vitest, 2 Rust. The two Python projects for `os.rename` are missing. 43 packages were tried, and none reached two steady tests and 20 held files within the limits, so that search was stopped.

| Pool | Findings of 0.6.5 | False alarms of 0.6.5 | Findings of 0.6.6 |
|---|---|---|---|
| Go | 148 in 3 of 3 projects | none | 154 in 3 projects |
| Python | none in 2 projects | none | none |
| Jest | 103 in 5 of 7 projects | none | 120 in 5 projects |
| Vitest | 1 in 1 of 2 projects | none | 15 in 1 project |
| Rust | 26 in 2 of 2 projects | 2 in 1 project | 24 in 1 project |
| Together | 278 in 11 of 16 projects | 2 in 1 project | 313 in 10 projects |

The three Jest projects in which tests ran again alone were run once more with a build of 0.6.6, because those runs cannot be computed from saved output. Everything else comes from the same runs. The findings fit the source, and the held file was compared with the path in the output.

What it showed. Each point has a test that failed before the change:

1. False alarm, 2 results: a Rust test closes its own `TempDir` and unwraps the result. The tool knew that call only by the names of the functions in `std::fs`.
2. No answer: one project keeps Jest's cache in its own folder. The tool held the cache files, Jest stopped, and all 101 tests were listed as not finished. They are left alone now wherever they are. The new run holds 26 files and finds nothing.
3. Missed, 14 results: a Vitest project deletes its temp files with Node's promises, which do not say where the call was made. The tool counted that only if no test file of the project deletes anything, and one did. Now the file of the failed test and the helpers count.
4. Missed, 12 results: the output says that a file is missing, and in the plain runs that file is made by renaming a temp file. The names of those temp files are random, and not all of them are renamed, so the tool was not sure enough.
5. Missed, 5 results in Go: the program cannot delete its lock file or a folder it made, and hides that. If nothing in the folder of the test is renamed, a held file there can only be in the way of a delete. The test must go on after that delete in the plain runs, or its output must name the file or its folder. Otherwise it may have been the cleanup.
6. Missed, 1 result in Go: a function in the tests deletes files, but the failed test does not use it.
7. Runs of single tests with Jest work in real projects: 15 findings in 3 projects, all with the right file. In one of them the word `RENAME` of an SQL test kept 4 results from being counted. A hidden delete is found in the same way now. That was tried on one test file of a project, because the time for single tests ran out before that test in the whole run.

Still missed:

- 15 tests of one Jest project hide a failed rename or delete, and the time for single tests was over.
- 3 tests in Go and 3 with Jest or Vitest: a helper of the tests deletes files too, or the name of the test's folder is cut, or the cleanup fails on the same file.

Not counted as missed: 14 results in Go and Rust with the `shared` holder. Most look like deleted files that are still in their folder until the holder lets go. Only Wine does that, see the last measurement.

169 results with Jest and Vitest are failed deletes of unknown origin, almost all of them cleanups after the test. They stay under "Changed, cause not shown".

## Twenty projects for the newest rules, 27 December 2026

Written down before the measurement. 0.6.6 under Wine, with the temp folder and the projects on `tmpfs`. If a rule changes on the way, both versions are run over the saved output of the same runs.

| Pool | Kept if, outside its tests, it calls | Projects | Run with |
|---|---|---|---|
| The 15000 most downloaded PyPI packages, source and tests from their GitHub repository | `os.rename`, `os.replace` or `shutil.move` | 5 | `pytest -rA`, `pytest -v`, JUnit XML from pytest |
| All GitHub projects in the awesome-go list | `os.Rename` | 2 | `go test -v` and `go test -json` |
| The same list | `os.Remove` or `os.RemoveAll`, and no `os.Rename` | 4 | `go test -v` and `go test -json` |
| npm packages with Jest, from their GitHub repository | `unlink`, `rm`, `rmdir` or their `Sync` forms, and no `rename` | 3 | jest-junit |
| npm packages with Vitest, in the same way | the same | 3 | JUnit XML from Vitest |
| npm packages with Jest or Vitest, in the same way | `rename` or `renameSync` of `fs` | 1 each | as above |
| The crates from the lists used before | `fs::rename`, `persist` or `MoveFileEx` | 1 | `cargo test` |

- More than half of the projects delete files and rename none. 0.6.6 counts a delete that the program hides in Go, Jest and Vitest, and a failed delete without a place if the test's own file deletes nothing. A wrong accusation by these rules is most likely there.
- Python packages now come from their repositories too. The last search took them from PyPI, where many leave out their tests, and found none for `os.rename`. Packages that need numpy, pandas, torch, scipy, tensorflow, django or boto3 are left out, because they are slow or do not run under Wine.
- The seed is 20270103. Every name in the notes of the earlier tests is left out.
- The other rules stay as they were: at least 20 held files in one run, two steady tests, and for Go and Python at least 10 mentions of temp folders or temp files in the tests. Projects that do not reach this are skipped and not counted. If a list runs out, the results say so.
- The limits for time and the three counts stay: false alarm, missed, reader error. A line that names the wrong file, operation or place is a false alarm.
- Every finding is compared with the source, and the held file it names with the path in the output. So is every test under "Changed, cause not shown", "Failed in some held runs only" and "The test's own setup or cleanup".

Before the measurement the code of these rules was read for ways to blame the program wrongly. Seven were found, and each is a unit test that failed with 0.6.6:

1. Jest and other runners for Node: a hook of the test deletes files with a package such as fs-extra. The deepest line of the stack is in `node_modules`, and that counted as the program's.
2. A helper of the tests in a folder like `test-utils` or `testing` counted as the program's.
3. Jest and Vitest: a package for temp files, such as tmp-promise, deletes the folder after the test and gives no place. The test's file deletes nothing itself, so the program was blamed.
4. Jest and Vitest, test run alone: the hook hides that it could not delete the file and then fails on the folder, which is not empty.
5. The same, when the hook's error has no stack.
6. Jest and Vitest, test run alone: the test calls a helper in another file that deletes the file and hides the error.
7. Go: the same with a package for the tests, such as `testutil`.

### Results, 27 December 2026

All twenty projects were found. Eighteen gave an answer with 0.6.6. In one Jest project a held run left a broken `package.json` behind, and Jest did not start any more. In the other the program ended the test process.

| Pool | Findings of 0.6.6 | False alarms of 0.6.6 | Findings of 0.6.7 |
|---|---|---|---|
| Python | 206 in 5 of 5 projects | 38 in 1 project | 225 in 5 projects |
| Go, rename | 2 in 1 of 2 projects | 1 in 1 project | 4 in 2 projects |
| Go, delete only | 3 in 1 of 4 projects | 1 in 1 project | 4 in 1 project |
| Jest and Vitest, delete only | 12 in 2 of 6 projects | 1 in 1 project | 11 in 1 project |
| Jest and Vitest, rename | 4 in 1 of 2 projects | none | 6 in 2 projects |
| Rust | 1 in 1 of 1 project | none | 1 in 1 project |
| Together | 228 in 11 of 20 projects | 41 in 4 projects | 251 in 12 projects |

Both columns come from the same runs. The findings of 0.6.7 fit the source. One of the four Go projects for deletes does rename files, through a variable that the search did not see.

What it showed. Each point has a test that failed before the change:

1. False alarm, 38 results: a library makes an archive and an index next to it. The rename of the index fails and the program stops, so the archive keeps its temp name too. The report named the archive. Now it names the rename that comes first in the plain runs, unless an error message gives the path of another one.
2. False alarm, 1 result in Go: a test changes into its own folder, and the error gives only the name of the file. The report named a file of another test.
3. False alarm, 1 result in Go: a helper of the tests opens the file so that nobody else can. That failed, and it counted as the program's call.
4. False alarm, 1 result with Vitest: the error of a cleanup has no stack. Below it stood a warning of the program with the stack of another error, and that was read.
5. Missed, 19 results with pytest: the program hides that it could not delete a file with an ordinary name. That was counted only in Go. pytest leaves the folder of a test alone, so a file that goes without its folder was not cleaned up.
6. Missed, 3 results in Go: `defer os.RemoveAll(dir)` in the test counted as a delete of the test. It runs when the test is over and cannot have made it fail.
7. Missed, 1 result in Go: the program prints the error, and the test shows it. That counted only if no test in the folder deletes files. Now the failed test and what it uses decide.
8. No answer: a Jest test runs a command of the program that ends the process after a failed rename. No XML is written, and 283 tests were listed as not finished. The last message before the exit says why, and it counts if it comes from the same source file.
9. No answer: after a held run that left files in the project Jest stopped before the first test. The report said only that no file was held. Now it says that the run gave no results, shows the end of its output, and lists the files that the plain runs delete and that are still there. The tool does not delete them. The new version was tried on both Jest projects under Wine.
10. No answer: a project's own settings have `-q`, which takes back the `-v` for pytest. 151 tests passed, and the report said that none did. Now it says which option is missing. The same goes for the other runners.

Still missed: 1 test in Go that renames files itself, and 1 with Vitest whose delete gives no place, because the hook of that file deletes too.

Not tested by this: the rule for a hidden delete when a Jest or Vitest test runs alone. No project had such a test. In the projects that only delete files the cleanup of the tests fails first, with the path in the output, and that stays under "Changed, cause not shown" or "The test's own setup or cleanup": 396 results, none of them blamed on the program.

In one Go project two held runs did not end within the time limit, so 931 tests gave no result. The package that took so long ran once more by itself, with 0.6.7, the `strict` holder and a limit of 200 seconds: 5 findings in 677 steady tests, not in the table, and all of them fit the source. 51 results with the `shared` holder are not explained. Most look like deleted files that are still in their folder, or SQLite databases whose journal is. Only Wine does that, see the earlier measurements.

## Twenty projects for unittest, Rust and hidden deletes, 27 December 2026

Written down before the measurement. 0.6.7 under Wine, with the temp folder and the projects on `tmpfs`. If a rule changes on the way, both versions are run over the saved output of the same runs.

| Pool | Kept if, outside its tests, it | Projects | Run with |
|---|---|---|---|
| The 15000 most downloaded PyPI packages, source and tests from their GitHub repository, tests with `TestCase` and without `import pytest` | calls `os.rename`, `os.replace` or `shutil.move` | 4 | `unittest -v` |
| The same list, other tests | deletes a file, hides or logs the error, and renames nothing | 3 | `pytest -rA`, `pytest -v`, JUnit XML from pytest |
| All GitHub projects in the awesome-go list | prints the error of `os.Remove`, and has no `os.Rename` | 3 | `go test -v` and `go test -json` |
| npm packages with Jest, from their GitHub repository | hides the error of `unlink` or `rm`, and renames nothing. A test asks whether a file is gone, or that nothing is thrown | 2 | jest-junit |
| npm packages with Vitest, in the same way | the same | 2 | JUnit XML from Vitest |
| npm packages with Jest, in the same way | calls `process.exit()` in a file that also deletes or renames | 1 | jest-junit |
| The crates from the lists used before | calls `fs::rename`, `persist` or `MoveFileEx` | 5 | `cargo test` |

- The last measurement had no project with `unittest` and one in Rust. The other pools are for the newest rules of 0.6.7: a file with an ordinary name that the program could not delete under pytest, deletes that run when the test is over, a delete error that a Go program prints, and `process.exit()` under Jest. The rule for a hidden delete when a Jest or Vitest test runs alone has not met a real project yet.
- The seed is 20270104. Every name in the notes of the earlier tests is left out.
- For Python, projects with more than 260 tests are left out, and for npm those with more than 700, because of the time.
- The other rules stay as they were: at least 20 held files in one run, two steady tests, and for Go and Python at least 10 mentions of temp folders or temp files in the tests. Projects that do not reach this are skipped and not counted. If a list runs out, the results say so.
- The limits for time and the three counts stay: false alarm, missed, reader error. A line that names the wrong file, operation or place is a false alarm.
- Every finding is compared with the source, and the held file it names with the path in the output. So is every test under "Changed, cause not shown", "Failed in some held runs only" and "The test's own setup or cleanup".

Before the measurement the code of the newest rules was read for ways to blame the program wrongly. Six were found, and each is a unit test that failed with 0.6.7:

1. Go: `defer os.RemoveAll(dir)` in a function that the test calls on the spot runs before the test is over. It counted as the end of the test.
2. Python: the same with `finally:` in a loop, or with more of the test below it.
3. pytest: `@pytest.mark.usefixtures("clean")` and `pytestmark` name a fixture that deletes files. The test seemed to leave them alone.
4. pytest: a fixture that has another name than its function, as in `@pytest.fixture(name="clean")`.
5. pytest: the test calls a function from another test file, and that one deletes.
6. Go: tests run at the same time, and the program's log line about the file of one stands in the output of the other.

### Results, 31 December 2026

Twenty projects were found, but not all in the way of the table above:

- The 15000 packages had seven projects with `unittest` that fit, and none of them could be measured under Wine. The four come from 40000 other packages of PyPI, drawn with the same seed, under the same rules but with up to 700 tests.
- No project with Jest in the list hides the error of a delete and tests for it. The two Jest projects only delete files.
- The search left out its own rule for Go, Jest and Vitest at first. One Go, one Vitest and one Jest project had been run before this was noticed. The first two do not fit and are not in the table, and neither version blames anything there. The Jest project is one of the two above.

| Pool | Findings of 0.6.7 | False alarms of 0.6.7 | Findings of 0.6.8 |
|---|---|---|---|
| unittest | 59 in 3 of 4 projects | 1 in 1 project | 61 in 3 projects |
| pytest, hidden deletes | 3 in 2 of 3 projects | none | 3 in 2 projects |
| Go, printed delete errors | 6 in 2 of 3 projects | none | 7 in 2 projects |
| Jest, delete only | 0 of 2 projects | none | none |
| Vitest, hidden deletes | 5 in 1 of 2 projects | none | 5 in 1 project |
| Jest, `process.exit()` | 0 of 1 project | none | 1 in 1 project |
| Rust | 100 in 4 of 5 projects | 1 in 1 project | 101 in 4 projects |
| Together | 173 in 12 of 20 projects | 2 in 2 projects | 178 in 13 projects |

There are 22521 steady tests in these projects. Both columns come from the same runs. All findings of 0.6.8 fit the source. Most of what 0.6.8 adds does not show there, because it needs new runs. Those are listed below.

What it showed. Each point has a test that failed before the change:

1. False alarm, 1 result in Rust: a test fails with error 5, and the report named the file of another test. Only one rename was sure to be missing, but others were missing too. Now the report names a file only if a single rename did not happen.
2. Missed, 3 results in Rust: the function that renames stands below `#[cfg(any(windows, test))]`. The tool took it for a helper of the tests.
3. Missed, in Rust: a program hides that it could not delete a file, and the output does not name it. Cargo tests now run alone for that too. In one project a new run found 10 such tests, all with the right file.
4. Missed, with `unittest`: the program hides a failed delete, and then the cleanup of the test fails on another file. The tool listed the test under the cleanup, although its own assertion had failed as well. Such tests now run alone. A new run found 12 tests in one project where 0.6.7 found 4.
5. Wrong in the first version of point 4: Python makes a file in the temp folder to see if it can, and deletes it. The report named that file. The names of Python's temp folders also have eight random characters, not six, so that most tests were not found. Both came to light in the new runs.
6. Wrong in the first version of point 3: a lock file stayed next to the record that the program could not delete, and the report named the lock file. If more than one file stays, none is named now.
7. No answer, with pytest: the project uses coverage.py, and the tool held its data file. pytest stopped with an internal error, and 43 tests had no details. The tool leaves these files alone now. In a new run the project has 7 findings, up from 2.
8. No answer, with Jest: the program prints a failed delete and a summary, and calls `process.exit()`. 0.6.7 looks back 40 lines for the error, and it was one line further up. 421 tests were listed as not finished.
9. Missed, 1 result in Go: the test has a single file, and its output gives the name without the folder.
10. False alarm, 1 result with `unittest`, found only after the next measurement: a test leaves two temp files, and it makes the rename of the second one fail itself. The report named that one. Python's random names can have no digit or a `_`, and the tool did not see that the first name was of the same kind. This also hid 2 more tests.

The rule for a hidden delete when a Vitest test runs alone has met its first real project. Ten tests there check that the program deleted its temp files, and the program hides that it could not. Five ran alone, and all five findings name the right file. The time was not enough for the other five. 0.6.8 says so in the report. For Jest the rule is still not tried on a real project.

Two more Vitest projects were run with 0.6.8 because their tests clean up quietly. They have 3 findings, all right, and none of them needed this rule.

In these projects 0.6.8 has run under Wine only. There three checks of `tests/windows_tests.cpp` fail, and the same three fail with 0.6.7. On Windows Server 2025 all tests passed on the same day, in one run of the `ci` workflow. The ten and twenty projects were not run there.

Still missed: 1 test in Go where two of five files should go, 3 in Rust that make the temp file themselves, 5 in Rust with two files each, 1 in Rust where a folder should go, and 1 in Rust where a record and a lock file stay.

## Ten projects for the newest rules of 0.6.8, 31 December 2026

Written down before the measurement. 0.6.8 as in the pull request, under Wine, with the temp folder and the projects on `tmpfs`. If a rule changes on the way, both builds are run over the saved output of the same runs.

| Pool | Kept if, outside its tests, it | Projects | Run with |
|---|---|---|---|
| Crates from the lists used before, in random order | hides the error of `fs::remove_file` or `fs::remove_dir_all`. A test asks whether a file is gone | 3 | `cargo test` |
| PyPI packages beyond the most downloaded ones, tests with `TestCase` and without `import pytest` | renames a file, or deletes one and hides or logs the error | 3 | `unittest -v` |
| npm packages from the lists used before, from their GitHub repository, with Mocha | renames a file, or hides the error of `unlink` or `rm` | 2 | TAP |
| The same with `node --test` | the same | 2 | TAP |

- The rules for Cargo and `unittest` are new in 0.6.8, and they were written with the projects of the last measurement in view. Node's own runner and Mocha were not in the last five measurements.
- The seed is 20270105 for the crates, and the PyPI list goes on where the last search stopped. Every name in the notes of the earlier tests is left out.
- The other rules stay as they were: at least 20 held files in one run and two steady tests. Projects that do not reach this are skipped and not counted. If a list runs out, the results say so.
- The three counts stay: false alarm, missed, reader error. A line that names the wrong file, operation or place is a false alarm. Every finding is compared with the source.

### Results, 31 December 2026

All ten projects were found, and they have 1310 steady tests.

| Pool | Findings | False alarms | Findings after the changes |
|---|---|---|---|
| Rust, hidden deletes | 26 in 3 of 3 projects | 2 in 1 project | 27 in 3 projects |
| unittest | 6 in 1 of 3 projects | none | 13 in 1 project |
| Mocha | 1 in 1 of 2 projects | none | 1 in 1 project |
| `node --test` | 28 in 2 of 2 projects | none | 28 in 2 projects |
| Together | 61 in 7 of 10 projects | 2 in 1 project | 69 in 7 projects |

One Rust project and one with `unittest` ran again after the changes, because their tests run alone. So for these two the last column is not from the same runs. The other eight ran once. All findings in the last column fit the source.

What it showed. Each point has a test that failed before the change:

1. False alarm, 1 result in Rust: a lock file is opened with `share_mode(0)`, which fails while somebody else has it open. The output shows error 32. The report said that a delete did not happen. If the output shows an error, that rule no longer applies, and the test stays under "Changed, cause not shown".
2. False alarm, 1 result in Rust: the program removes an old folder and then renames the new one to that name. The delete fails, so nothing is renamed, and the report named the rename. The held file was right. Now the report names the delete.
3. Missed, 7 results with `unittest`: Python's random names again, see point 10 above. All seven are the same function of the project.

In one project with `unittest` the program builds an SQLite database and renames it. With the `shared` holder SQLite finds its old journal, and the program ends the test process, so 380 results are listed as not finished. Only Wine does that. In one project with `node --test` the runs with the `strict` holder did not end within 90 seconds, and 118 tests gave no result.

## Fifteen projects with unittest and Jest, written down before the measurement, 31 December 2026

0.6.8 as released, under Wine, with the temp folder and the projects on `tmpfs`. If a rule changes on the way, both versions are run over the saved output of the same runs.

| Pool | Kept if, outside its tests, it | Projects | Run with |
|---|---|---|---|
| PyPI packages beyond the 15000 most downloaded, tests with `TestCase` and without `import pytest` | renames a file, or deletes one and hides or logs the error | 8 | `unittest -v` |
| npm packages with Jest, from their GitHub repository | hides the error of `unlink` or `rm`. A test asks whether a file is gone, or that nothing is thrown | 4 | jest-junit |
| The same | renames a file | 3 | jest-junit |

- For npm the search now uses twice as many keywords as before, because no Jest project has met the rule for a hidden delete when a test runs alone.
- The seed is 20270106. Every name in the notes of the earlier tests is left out.
- For Python, projects with fewer than 5 or more than 700 tests are left out, and so are those with more than eight dependencies or one that does not run under Wine.
- The other rules stay as they were: at least 20 held files in one run and two steady tests, and for Python at least 10 mentions of temp folders or temp files in the tests. Projects that do not reach this are skipped and not counted. If a list runs out, the results say so.
- The three counts stay: false alarm, missed, reader error. A line that names the wrong file, operation or place is a false alarm. Every finding is compared with the source.

### Results, 31 December 2026

All fifteen projects were found, and they have 3748 steady tests. Python's `CopyFile2`, which Wine does not have, was switched off, so that `shutil.copy2` works. The Jest projects ran in the order in which the search found them.

| Pool | Findings of 0.6.8 | False alarms of 0.6.8 | Findings after the changes |
|---|---|---|---|
| unittest | 102 in 6 of 8 projects | 5 in 2 projects | 102 in 6 projects |
| Jest, hidden deletes | 312 in 3 of 4 projects | none | 314 in 4 projects |
| Jest, renames | 34 in 2 of 3 projects | 13 in 1 project | 21 in 2 projects |
| Together | 448 in 11 of 15 projects | 18 in 3 projects | 437 in 12 projects |

The last column comes from the same runs, except for one project with `unittest`. It ran again, because one of its tests runs alone. All findings in that column fit the source.

Correction, made later the same day: the table counts too few false alarms. In a failed rename both files can be held. Error 32 is then about the file that should move, and error 5 about the one in its place, but the report named whichever was held first. That was the wrong one in 5 more findings of 0.6.8 (4 in one project, 1 in another) and in 6 findings after the changes, in 3 projects. So 0.6.8 has 23 false alarms in 4 projects. 0.6.10 names the right file in all of them, from the same runs.

What it showed. Each point has a test that failed before the change:

1. False alarm, 4 results with `unittest`: the program could not save its token file and hid that. The test's cleanup then failed on a cookie file from `setUp`. In another test the program renames a cookie file, so the report named that one. Now a file that the program always renames goes first, if it is in the test's own folder. If more tests could have such a missing rename than there are, none of them counts.
2. False alarm, 1 result with `unittest`: `NamedTemporaryFile` made `.single.svg.0w2u1he_.svg`. The tool knew such names only with the ending `.tmp`, so it missed the first rename and named a later one of the same test.
3. False alarm, 13 results with Jest: the tests make and remove their folders with two functions of the program. A failed cleanup in `afterEach` looked like a failure of the program.
4. No answer, with Jest: a rename failed, no code caught the error, and Node ended the process. 90 tests were listed twice as not finished. The report showed the end of the output, but did not count the error. It counts now, once for each holder.

The rule for a hidden delete when a Jest test runs alone has met its first real projects. It found 4 tests in 2 projects, and all four name the right file.

Still missed: 2 tests with Jest, where the program removes its temp folder with a promise. The error has no stack, so nobody can tell from the output if the program or the test made the call. They are listed under "Changed, cause not shown".

The tests of 0.6.9 passed on Windows Server 2025 on the same day. The fifteen projects ran under Wine only.

## Twelve projects with Go, Rust, Vitest and pytest, written down before the measurement, 31 December 2026

0.6.9 as on `main`, under Wine, with the temp folder and the projects on `tmpfs`. If a rule changes on the way, both builds are run over the saved output of the same runs.

| Pool | Kept if, outside its tests, it | Projects | Run with |
|---|---|---|---|
| GitHub projects in the awesome-go list | calls `os.Rename`, or `os.Remove` and never `os.Rename` | 3 | `go test -v` |
| Crates found on crates.io by keyword | calls `fs::rename` or `persist`, or hides the error of `fs::remove_file` | 3 | `cargo test`, the test programs built on Linux |
| npm packages with Vitest, from their GitHub repository | renames a file, or hides the error of `unlink` or `rm` | 3 | JUnit XML from Vitest |
| PyPI packages beyond the 15000 most downloaded, tests that import pytest | renames a file, or deletes one and hides or logs the error | 3 | `pytest -rA` |

- The seed is 20270108. Every name in the notes of the earlier tests is left out.
- The other rules stay as they were: at least 20 held files in one run and two steady tests. Projects that do not reach this are skipped and not counted. If a list runs out, the results say so.
- The three counts stay: false alarm, missed, reader error. A line that names the wrong file, operation or place is a false alarm. Every finding is compared with the source.

### First results, 31 December 2026

Not finished. Two projects with pytest have been measured, with 3 findings. One finding named the wrong file of the two in a rename, which led to the correction above. A run of another project got stuck in Wine. Go, Rust and Vitest have not been run.

### More results, 31 December 2026

The lists of the first draw were lost, so the other projects were drawn again by the same rules with the seed 20270109. A build close to 0.6.11 made the runs. Everything that decides about these findings was as in 0.6.10.

| | Projects | Findings | False alarms |
|---|---|---|---|
| Go | 2 | 76 | 13 |
| Rust | 3 | 158 | 0 |
| Vitest | 2 | 44 | 0 |
| pytest | 1 | 10 | 0 |

In 6 of the false alarms Go printed "failed to replace a: remove b: ...", and the report blamed a. In 6 others both files of "rename a b: ..." were held, and the report named the second one for error 32. In the last one the test library could not save its own notes about a failure. A test showed the first two before the fix, and the saved runs give the right file in all 12 now.

The findings were compared with the source by the line that failed, in groups where many tests call the same function. Tests that the report missed were not counted this time.

One project with Go and one with Vitest are missing from the plan. Of the others that were drawn, some do not build for Windows, some hold fewer than 20 files, and several got stuck under Wine and were stopped after some minutes. The script now ends such runs by itself.

## First review from start to end, 31 December 2026

Source, action, workflow and README were read, and the parsers and the comparison got broken, empty, very large and hostile input on Linux, with the address and undefined behaviour sanitizers. What it found is listed in CHANGELOG.md under 0.6.10. Most important:

- A `go.exe` in the project folder would have run instead of the real one.
- Removing the temp folder could take the read-only attribute from a file of the user, through a hard link that a test made.
- Very large output, or thousands of nested folders, could end the tool or keep it busy for hours.

This review is not clean, so the two clean reviews in a row are still to come. Not tried: a hostile project on a real Windows machine, a drive other than NTFS on Windows, and a network drive.

## Second review from start to end, 31 December 2026

Everything in `src`, the action and the workflow was read again. The parsers got every pair of 36 typical lines, 6000 times each, and mutated output with the sanitizers. The script of the action ran in PowerShell 7.4 on Linux with a stand-in for CMake. Each fix got a test that failed before, except for the two in the action's script, which `ci.yml` checks when started by hand, and the wait at the end of a run: there a small program with the same lock showed the problem.

The worst one: the action failed without `options`, the way the README shows it. The workflow had only tried it with options. Releases up to 0.6.8 have this problem. With `options: --runs 2`, which is the default, they work.

On Windows Server 2025 the tests also run a program that leaves the job and never stops printing, a project with a folder that leads back to itself, 3000 nested folders in the temp folder, and programs in the project folder with the name of a real one. Not tried: a drive other than NTFS on Windows, a network drive, a runner without CMake on Windows, and running out of memory.

This review is not clean either, so the count of clean reviews starts again at zero.

## Third review from start to end, 31 December 2026

First the action. Up to 0.6.8 it started CMake in the folder of the project that uses it, and files there could influence the build. A test with CMake for Windows under Wine and a harmless file showed it. Now the build starts in an empty folder. 0.6.10 came out with this and with the fixes of the first two reviews, without waiting for the rest of this one. `ci.yml` checks the folder when started by hand.

Then everything in `src` was read again, line by line, this time looking for what happens when Windows refuses something. Three faults came out of it. A folder that cannot be read ended the search for source files and JUnit XML files, a rename that changes only the case lost the hold, and `C:.` in `PATH` passed for a folder. The first two were seen to fail in a test before the fix, the first one under Wine. The third was found by reading, and its test was only run after the fix. Under Wine, `TMP` with too long a path led the tool to the root of the drive. Windows Server 2025 uses another temp folder then, so this is no fault there, but the tool now stops if it gets no temp folder at all.

`compare`, `explainAlone` and the report got 30,000 sets of made-up runs with the sanitizers on: random names, paths, orders of events, output of all runners mixed line by line, and random source files. Nothing came up, and no set took longer than 0.1 seconds. The measurement above then found one more fault, a wrong file name.

Not tried, as before: a drive other than NTFS on Windows, a network drive, a runner without CMake on Windows, and running out of memory.

This review found faults, so the count of clean reviews stays at zero.

## Fourth review from start to end, 31 December 2026

All of `src`, the action, `ci.yml` and the README were read again, this time with the question what the tool could do to somebody else's machine. Five faults came out of it. Each was seen to fail in a test before the fix, except for the last.

1. A test name can hold a line break, and GitHub Actions reads some lines of output as commands. The report and the messages now show such text on one line and as plain text.
2. 10 million blank lines, or a million empty test cases, took many times their size in memory. The tool now stops with a message. It also leaves out source files of more than 16 MB.
3. `--keep` followed a link in its folder and wrote into the file behind it.
4. `--keep` was silent when it could not save a file.
5. The output of all runs was copied before the report.

30,000 random and hostile outputs went through all eight readers and the report with the sanitizers on, and 8,000 sets of made-up runs through the comparison. Nothing came up.

Then the tool ran under Wine, from a folder with a blank in its name, on a small project with a Git repository, a read-only file, links to files outside and 19 programs and libraries with the names of real ones. The names, sizes, permissions and SHA-256 sums of all files in the project, in the home folder with the temp folder in it, and behind the links were the same before and after nine calls, broken ones among them, and one with the whole project marked read-only. None of the 19 was started or loaded. The program is linked to `KERNEL32`, `USER32` and the C runtime only, none of which it needs for a network, and it has no code for one.

Not tried: the same comparison on Windows and with the action, what stays behind when the tool is stopped in the middle, and hostile values for `options`. Also as before: a drive other than NTFS on Windows, a network drive, and a runner without CMake.

This review found faults, so the count of clean reviews stays at zero.

## 1.0.0: hold files while somebody uses a program, 31 December 2026

**Is it needed?** Two web searches for the error messages turned up 15 reports about programs that people use through a window or as a tool with settings: editors, browsers and their add-ons, drawing and writing programs, file synchronisation. They show a rename or a delete of a freshly written file that failed on Windows: 12 a rename, one a delete, and in two the call is not shown. In one the developer could not reproduce it, and in one the settings were reset. Only the excerpts in the search results were read, not the whole threads, so it is not proven that another program held the file each time. One more report came from a test run, and six from libraries and command line tools. The calls in them are of the kinds in the table below. Two reports are out of reach: a rename to another drive, and Windows itself forbidding a folder to a program.

**Is there a maintained tool for it?** Not one that was found. FileMeddler holds new files from a second console, was last changed in October 2023 and does not say what a held file stopped. There are tools that lock one file by hand, and a commercial profiler that can pretend a named file is locked. None of them lists the calls that failed.

**How is the result judged without a plain run?** Not by guessing. A handle can carry what Windows calls an oplock of the kind read-handle. Before a call fails because of such a handle, Windows tells its owner and waits for an answer, and it says which access the call wanted. Tried on Windows Server 2025 before any code was written:

| Call | Told | What Windows says about it |
|---|---|---|
| rename the held file | yes | access DELETE and SYNCHRONIZE |
| delete it | yes | access DELETE |
| rename another file onto it, also with POSIX semantics | yes | no access given |
| rename its folder | yes | no access given |
| open it for writing without sharing | yes | access to write |
| write to it, overwrite it, read it | a message of another kind | |

What became of the file is in the change notices. The rules, written down before the trial:

- Not done later: the file was never renamed, deleted, replaced or written after the call. Exit code 1.
- Done a moment later: it was, within 5 seconds after the holder let go.
- Not clear: it was, but later than that. Or the program deleted the file it could not rename. Or a file with a similar name was renamed.
- A call that went through while the file was held was not stopped. This happens with the `shared` holder.

**Decisions.**

- The answer to Windows has to come every time, or the program waits forever. If it cannot be given, the handle is closed.
- After a stopped call the next request waits at least a millisecond. Windows looks at the handles once more after the answer, and an immediate request could stop the same call again and again. The first experiment hung there.
- Every write ends the request. The tool asks again at once and stays awake for 0.3 ms after each write, because the rename may follow the last one directly.
- `run` does not use this, so its results stay comparable with the measurements above.
- `--watch` is required, and folders of many programs are refused. Otherwise the files of every other program on the machine would be held.
- The temp folder of the program is a new one, as with `run`. The program is never ended by the tool.
- Tests are not repeated in this mode, so one holder is used at a time, `strict` by default. It stops all that `shared` stops, and more.

**Trial**, on a free Windows runner, 18 runs: nine programs with each holder. They were package managers and build tools that this README names, and programs of Windows itself, two of them with a window that a script opened, used with a few keys and closed. The log shows sums only, because what a single program does wrong is not published here. 4,674 files were held, 229 were missed and 422 let through.

| The report said | Calls | Checked afterwards |
|---|---|---|
| not done later, in the watched folder | 51 | all 51 files were still there |
| not done later, in the temp folder | 54 | not checked, the folder was gone by then |
| done a moment later | 153 | 3 of the renamed ones existed again, made anew under the same name or not renamed; not looked into |
| not clear | 25 | |

Nine of the runs ended with exit code 1. The first trial had shown that Windows refused to tell about 635 of 4,652 files, probably because most were being written to at that moment. The tool now asks again every 5 ms, and 28 of 4,674 were left, with error 300 as the reason. In the test with 200 renames that follow a write at once, 194 were noticed at first and all 200 after the change.

Nobody has used a program by hand with it yet, only scripts. Ctrl+C has not been tried either.

**The same machine before and after.** 19 calls of the tool, with `run`, `check`, `use`, broken arguments, a test that is stopped by `--timeout`, a folder with 3,000 levels and a link that leads outside. They ran from a folder with a blank in its name, on a project with a Git repository, a read-only and a hidden file, links to files outside and 18 programs and libraries with the names of real ones. All 87 entries in the project, in the home and temp folders and behind the links had the same content, attributes, times and permissions afterwards. No process was left, and every file could be opened alone. The audit log of Windows has two programs that the tool started, the test program and `cmd.exe` from the system folder, none from the project, and no network connection of the tool. A download in the same minute shows up there, so the log worked. The action ran with and without `options`, and none of the 264 files in the workspace changed. Its build folders stay in `RUNNER_TEMP`.

## Fifth review from start to end, 31 December 2026

`holder.cpp`, `stopped.cpp`, `main.cpp`, `process.cpp`, `windows_util.cpp`, `blocked.cpp`, `results.cpp`, the first half of `compare.cpp`, the action, the CI file and the README were read line by line. `evidence.cpp`, `report.cpp` and the rest of `compare.cpp` have not changed since the fourth review and were not read again, so this does not count as a clean round. Each fault below was first shown by a test that failed on Windows:

- The README's own example, `use ... -- "C:\Program Files\MyEditor\editor.exe"`, did not start. One argument with a blank in it was taken for a line for cmd. Now a path that leads to a file is that file. Only for paths that start with a drive, `\\`, `.\` or `..\`, because a project could have a file named like a command.
- Two saves in one tick of the clock (up to 16 ms) hid a stopped rename: the first save was taken for the second try. 43 of 50 were lost. Calls and events now have a common count beside the time.
- A write just before a stopped call hid it the same way, 17 of 50. The time of the last write is now taken when the call is stopped, and compared with the one at the end.
- `use` refuses folders of many programs, but a link to one was accepted. Links are now followed first.
- The end of a run waited until 50 ms passed without a new file, without a limit. Another program that never pauses kept the tool waiting. Now it waits for two seconds at most. Measured in 24 runs with a thread that made a file every 5 or 15 ms: 2.0 seconds each time, and no gap of more than 19 ms that would have ended it before.
- Those 50 ms could be over 2 ms after the end, because they were counted from before it. Now they count from the end on. This one was seen in a measurement, there is no test for it.

**Trial of `use` with a second witness**, on a free Windows runner, with the programs of the first trial. 18 runs, 4,659 files held, 226 missed, 433 let through, 29 not told. The change journal of the drive has every file operation. All 93 renames in the watched folder that the report calls done a moment later are in it. In 4 of them the file existed again, and each time another file had got the name. That answers the question about the 3 files of the first trial. Of the 61 calls in that folder that the report calls not done, 55 files were neither renamed nor deleted at any time in the run. The other 6 were renamed or deleted once and made again; whether that came before the stopped call was not looked at.

**The same machine before and after**, with the new code: 87 entries in the project, home and temp folders with no difference, nothing left running, no network connection. With the action, none of 266 files changed.

**The package on another machine.** Built on one runner, unpacked on a second one that had nothing of this project, and used with every command of the README: Go, pytest, `unittest`, Node, Mocha, Jest, Vitest, Cargo, `check`, `--help`, `use` from PowerShell and from cmd. All did what the README says. The program needs two libraries, both part of Windows. The action ran in another public repository, [rsHeldFile-example](https://github.com/Revengesuzuki/rsHeldFile-example), with and without `options` and with `contents: read` only. That was 0.6.11, the released version.

## Sixth review from start to end, 31 December 2026

All of `src` was read line by line this time, first what the fifth review left out: `evidence.cpp`, `report.cpp` and the second half of `compare.cpp`. Not read again: the tests, the README and `action.yml`. Four faults, each shown first by a unit test that failed:

- Whether a file belongs to the tests was decided by its whole path. Python's own tracebacks and those of Node have whole paths, so in a project in `C:\test\store`, or in a repository called `test-utils`, every failure was the test's own. Now only the path from the repository on counts. Without a repository the name of the project folder still counts, because `--dir` may name the folder with the tests.
- Go's XML encoder writes a tab as `&#x9;` and a quote as `&#34;`. The reader knew `&#9;` and `&quot;`. It now reads every character that is given by its number.
- A program that cannot delete an old folder does not rename the new one, and the report then names the delete. It has to look whether the test deletes something itself. For `unittest` and JUnit XML it looked under the name with the class in front, and so never found the test. If the test does delete something, nobody can tell whose delete failed, so that is no finding any more, for no runner.
- The decorator of a pytest fixture was searched for `autouse` in its first line only.

The first two hid findings, the last two could give false ones. None of them showed in the measurements, whose projects had other names and other reports.

## Seventh review from start to end, 31 December 2026

All of `src`, the README, `ci.yml` and `action.yml` were read line by line. The tests were read in part only. Four faults, three of them in `use`, where the report said "not done later" and the exit code was 1 although nobody could know that:

- A file that got a name which `--skip` or the list of runner files leaves alone. That rename was dropped, so the file seemed to keep its old name.
- The folder of the file was moved or deleted after the call, for instance into the recycle bin. Such files are "not clear" now.
- Windows dropped notices. The second try may have been among them, so this is "not clear" too.
- JUnit XML: the text ` name=x` in the class name of a test was taken for the attribute `name`.

The first was shown by a test on Windows, the others by unit tests, all of which failed before the change. A path longer than Windows allows was read past its end; no test shows that one. 64,000 rounds with random output, events and calls, under the address and undefined behaviour sanitizers, found nothing more.

## Eighth review from start to end, 31 December 2026

All of `src`, `ci.yml`, `action.yml`, `windows_tests.cpp` and `sample.cpp` were read line by line. `unit.cpp`, `matrix.cpp` and the README were not read as a whole. Two faults:

- The list of files that belong to test runners knows Vitest's `.tmp-<13 digits>-...` in a folder below one with a name of 21 letters. For a shorter name, such as `.tmp-12` in `abcdefghijklmnopqrstu\client`, it read past the end of the name. The exception came up in the thread that watches a folder, so the whole tool ended, and with it the tests of the user. In `run` and in `use`. Shown by a unit test and by one with the real program on Windows, which both failed before the change.
- If `use` ended early with an exception, for instance without memory, it removed the temp folder of a program that was still running. Now the folder stays in that case. No test shows this one.

Not changed then: a program that `use` starts can start another one outside of its job. The tool does not see that one, and removes the temp folder when the first program has ended. The ninth review changed it.

## Ninth review from start to end, 31 December 2026

All of `src`, `unit.cpp`, the README, `ci.yml` and `action.yml` were read line by line. Of `windows_tests.cpp` and `sample.cpp` only the parts about `use` were read, of `matrix.cpp` nothing. Three faults, so this is no clean round. Each was shown by a unit test that failed before the change:

- Every Python file below a folder `lib` was taken for Python's own library, also `src\lib\store.py` in the project. The report then said that the test's own cleanup had failed, and the finding was lost. Now a file in the project or its repository belongs to Python only if `os.py` is in that `lib` too.
- The same with Go: after a panic, places in `src\runtime` and `src\testing` were skipped, also those of the project.
- `use` deleted the temp folder of the program, although a program that had left the job could still run from there, such as an updater. Without the tool those files would stay in `TEMP`, so now they stay with it as well, and the report says where. Only an empty folder is removed. A list of the processes that leave the job was thought of too, but it cannot be complete.

The measurements above were not computed again with the first change. It can only turn a test's own failure into one of the project, for files below a folder `lib`.

## Tenth review from start to end, 31 December 2026

`matrix.cpp`, `sample.cpp`, `windows_tests.cpp`, all of `src`, the README, `ci.yml` and `action.yml` were read line by line, `unit.cpp` was not. Two faults, so this is no clean round. Each was shown by a unit test that failed before the change:

- pytest puts the parameters of a test behind its name, and they may have `::` in them, as in `test_save[::1]`. The tool looked for the last `::` to find the function. So the text of such a failure was not read, the temp folder of the test was not recognised, and a rename in the test itself could become a finding. The heading was checked with the current pytest. With JUnit XML a blank in a parameter had the last of these effects.
- `go test -trimpath` prints `runtime/panic.go` without a folder in front. The report took that for the place of the panic, so a call of the test became a finding.

The measurements above were not computed again with these changes.

## Eleventh review from start to end, 31 December 2026

All of `src`, `unit.cpp`, `matrix.cpp`, `sample.cpp`, `windows_tests.cpp`, the README, `ci.yml` and `action.yml` were read line by line. Four faults, so this is no clean round. Each was shown by a unit test that failed before the change:

- The path of a source file was cut at the last blank in front of it. Go and Python are in `C:\Program Files` unless somebody chooses another folder. After a panic the report then named `Files/Go/src/runtime/panic.go`, and a call of the test became a finding. The same happened when a test called `shutil.rmtree` itself and pytest printed the place. That came with the ninth review, which looks whether such a file is in the project, and a piece of a path seemed to be. In 0.6.11 a folder in front of the project, such as `C:\my test`, could have the opposite effect. The machines of GitHub have both programs in a folder without a blank, so no run showed it.
- The names of the temp folders were compared with names that Go and pytest do not give. Go leaves out signs such as `:`, `"` and `*`, and newer versions cut the name after 64 bytes. pytest keeps letters outside of ASCII. Both were run to see the names, Go 1.27.5 also in its source. Such a test was listed without its cause.
- The tenth review looked at `::` in the parameters of pytest and not at the subtests of Go. In `TestDial/::1` the tool took `1` for the function, so it did not see that the test renames a file itself.
- `TestDial1907` can be the folder of `TestDial` or of `TestDial/1`, and `test_load20` that of `test_load` or `test_load2`. The first fit was taken, so a test could get the file of another one. The new Windows test showed it: it passed, but its report had the wrong folder. Where two fit, no file is named now. With 20,000 subtests that have numbers as names, a tenth of them failed and 300 blocked renames, the old code tied all 2,000 to such a folder, the new one ties 2.

The Windows tests now have such names with the real Go and pytest. A Go or Python in `C:\Program Files` was not tried there, only its output in the unit tests. A path on a network drive (`\\server\my share`) is still cut at the blank. 60,000 rounds of random names and output, under the address and undefined behaviour sanitizers, found nothing more. The measurements above were not computed again.

## Twelfth review from start to end, 31 December 2026

All of `src`, `windows_tests.cpp`, the README, `ci.yml` and `action.yml` were read line by line. Of `unit.cpp` only the parts that belong to the faults were read, and `matrix.cpp` and `sample.cpp` were not. Four faults, so this is no clean round. Each was shown by a test that failed before the change:

- The eleventh review left out one half of the names with numbers. `TestSave2123456789` can be the folder of `TestSave2` or of `TestSave`. `TestSave` no longer got it, but `TestSave2` still did, though the README said that nobody does. Now neither gets it if both are possible. Go's number has 32 bits, and pytest counts from 0, so for pytest there has to be a folder with the number before it. That makes most folders clear again. In 3,000 random rounds with 12 numbered subtests of Go the old code tied 83 of 10,986 hidden renames to the wrong test and the new one none. The price is 370 right ones that are now listed without a file. With 20,000 subtests it was 3 wrong and 374 right before, none wrong and 302 right now. With pytest nothing was wrong, and nothing got lost.
- A source file in a folder with a blank on a network drive, `\\server\my tools\Go`, was cut at the blank, as `C:\Program Files` was before the eleventh review.
- For Go with JUnit XML the tool looked for a test called like the package and the test together, found none, and so never tied a hidden delete of a file with an ordinary name.
- `echo hello` ran an `echo.exe` from the current folder. The README says that a program given by its name alone has to be in `PATH`, and `cmd` would take its own `echo`.

The Windows tests ran under Wine too, where three checks fail that never worked there. A project or a watched folder on a network drive was not tried. Windows may refuse to report changes there, because the tool asks with a buffer of more than 64 KB, and then it says so and ends.

## Thirteenth review from start to end, 31 December 2026

First the places that the twelfth review changed, then the rest of `src`, all of `unit.cpp`, `matrix.cpp`, `sample.cpp`, `check.hpp`, the README, `ci.yml` and `action.yml`. `windows_tests.cpp` did not change since the twelfth review and was not read again. One fault, shown by a test that failed before the change:

- The tool says that a delete did not happen if a held temp file stays that the plain runs always delete or rename. It looked only at files that were made under their name. If one test makes `91bd07f3a2.json` and deletes it, and another writes `91bd07f3a2.json.tmp` and renames it, the second file stays in every plain run, but it was not counted. A test whose output named such a file could then be listed with a delete that nobody had tried. No project is known where that happened.

One fault, so this is no clean round. The readers, the comparison and the report were also fed 80,000 random pieces of runner output, with the address and undefined behaviour sanitizers of GCC. Nothing was reported. That was on Linux, and does not cover the parts that need Windows.

## Fourteenth review from start to end, 31 December 2026

First the place that the thirteenth review changed, then the rest of `src`, `windows_tests.cpp`, `sample.cpp`, `matrix.cpp`, the README, `ci.yml` and `action.yml`. `unit.cpp` was not read again as a whole, only the parts that the new tests needed. Two faults, each shown by tests that failed before the change:

- If Windows dropped file notices, hidden renames are only a place to look, and this file has said so since 0.2.0. The rules for hidden deletes came later and did not know that: a file whose delete was among the dropped notices counted as one that stayed. The same was true for a rename whose new name the output gives, and for the files that a run left in the project.
- `exit code: 5` and `exited with code: 32` were read as errors 5 and 32 of Windows, because the reader looked for `code:` and a number. If a held file was named nearby, the report gave that line as the reason.

No project is known where either happened. Two faults, so this is no clean round.

The runs on Windows after that failed three times in a test and not in the tool, once here and twice for 3.0.0. Another program makes a file every few milliseconds, and the tool has to come to an end all the same. The test wanted more than 100 files in that time and got 39 to 99. This file said at first that the runner had put the other program to sleep. That was a guess, and it was wrong, see the next section.

## Fifteenth review, 1 January 2027

Why the test with the noisy program failed: a probe ran the same loop on eight Windows runners, with and without this tool (branch `noisy-probe`). On seven of them making a file took 50 to 500 ms at least once. On two it happened again and again, 21 and 17 times while this tool did not run at all. The time went by inside `CreateFile`, with next to no processor time, and the virus scanner was off. So those machines are slow at making files, and the tool was right to end after 50 ms without a new one. In the failed runs themselves that time was not measured. The code of 3.0.0 has no part in it: the probe used that code, and most machines reached the limit of two seconds with it. The test now measures the silence. The tool may end before its limit only if there was one. On a machine that never lets it reach the limit the test says so.

Read: all of `src`, the test above, `action.yml`. Not read again: `unit.cpp` as a whole, the rest of `windows_tests.cpp`, `matrix.cpp`, the README and `ci.yml`. So this is no full review. Two faults, each shown by tests that failed before the change:

- pytest 9 has subtests of its own, and gives a failed one a line `SUBFAILED`, which the tool did not know. With `self.subTest` of `unittest` pytest lists the test around it as passed, and so did the tool: a program that broke on a held file could get "No failure was tied to a held file". With the `subtests` fixture the test counted as failed, but without its error text. The plugin `pytest-subtests` for older versions had both problems. The new reader was tried with the output of pytest 9.1.1, 9.0.0, and 8.4.2 with the plugin.
- `return code: 5` was read as error 5 of Windows, like `exit code: 5` before the fourteenth review.

## Gate for 1.0.0, 1 January 2027

The owner changed the rule on 1 January 2027. 1.0.0, 2.0.0 and 3.0.0 come out one after the other, each as soon as its feature is written and tried on real projects, the tests are green, the package works on a clean machine and the test for harm has passed. Clean reviews in a row are no longer a condition. Only harm to files or computers, a security hole or a wrong answer of the main feature stops a release. Other faults go into the list for 3.1 below. He also approved the changes in `action.yml` and the tests that stop the tool in the middle.

| What | State |
|---|---|
| The feature, tried on real programs | done, by scripts. Nobody used it by hand |
| Tests on Windows | the pull request of the fifteenth review |
| No harm | done with the code of the fourteenth review (`325f00c`): 19 calls, no difference in 87 entries. `use` left 6 entries in the two temp folders that it names. Nothing left running, no connection. After that only two readers of output and `action.yml` changed |
| The tool is ended by force, and Ctrl+Break with `use` | in `windows_tests.cpp`. Ctrl+C goes through the same function and was not sent |
| Hostile values for `options` of the action | in `ci.yml` |
| Package, README, CHANGELOG | with the release |

## 3.1.0, 1 January 2027

The owner wants all known faults fixed in one release, no new features, at most one more release after it (3.2.0), and then the end of the work.

Read: `linux_watch.cpp`, `opened.cpp`, `limit.cpp`, `main.cpp`, `report.cpp`, `process.cpp`, `holder.cpp`, `blocked.cpp`, `stopped.cpp`, `text.cpp`, most of `windows_util.cpp`, `tests/matrix.cpp` and the README. The rest of `src` has not changed since the fifteenth review. No issue was open. Each fault below was shown by a test that failed before the change, except for the network drive, which Wine and Linux cannot show:

- `limit` counted a test without any result as one that never fails. That was a wrong answer of a main feature.
- A test that is skipped in all held runs was not mentioned, from the list for 3.1.
- `open` looked for the mark of Rust in the first 64 MB of a program only, and blamed the kernel when its helper was killed.
- `ReadDirectoryChangesW` refuses more than 64 KB on a network drive. On Windows Server the call seems to work at first and then ends with error 87, and the tool asked again and again. It now asks for 64 KB there from the start. The first fix waited for an error of the call itself, and the new test showed that it did not help. The test uses the share that Windows makes of its own drive, not a second machine.
- Two error codes that were misread.

**Tested.** Windows Server 2025 with MSVC, the action with hostile options, Ubuntu 22.04 and 24.04 on x86-64 and 24.04 on ARM64. The comparison of the machine before and after 19 calls: 87 entries, no difference, nothing left running, no network connection. On Linux also with the address and undefined behaviour sanitizers.

**Second audit**, before the release: all changes of this version, `main.cpp` up to the runs, `windows_util.cpp`, `limit.cpp`, `action.yml`, `linux.yml` and the README against the code. No further fault was found, so there is no 3.2.0 and the work ends here. That does not mean that there are none.

## Limits that stay

- `unit.cpp` was not read again from start to end.
- On a network drive only the share of the same machine was tried, no second machine.
- The measurement lacks one project with Go and one with Vitest. It needs a machine whose log is not public, because findings in other projects are not published here.
- `limit` was not tried on a real project that uses pytest.
- Ctrl+C itself was not sent in a test, only Ctrl+Break, which goes through the same function.
- Names of tests that end in numbers can fit the folder of another test. Go and pytest give no more than the name.

## 2.0.0: find on Linux what Windows would refuse, 31 December 2026

**The feature.** `rsheldfile open -- <test command>` runs the tests on Linux and lists each file that is deleted, renamed or replaced, or whose folder is renamed, while a program still has it open. Windows refuses that. It only looks, and every call goes on. It is written on the branch `next-2`.

**Is it needed?** One web search gave reports of tests that pass on Linux and fail on Windows with "being used by another process", in Go, Python, C# and Java projects, most of them in the cleanup of a temp folder. Only the excerpts in the search results were read. No tool was found that shows this on Linux. Two searches are not proof that there is none.

**The riskiest part was tried first:** can a program without rights see these calls in any other program, also in one without a C library? Yes, with the notifications of seccomp (Linux 5.5). On a free Ubuntu runner and in a container it saw a leak in a Go test and in Python. 839 calls of `go test` took 1 ms each.

**What Windows allows** depends on how the file was opened. Measured on a Windows runner, error codes of the call on an open file:

| Opened by | delete | rename it | rename another file onto it | rename its folder |
|---|---|---|---|---|
| Python, Go, C and C++, Ruby, Java's `FileInputStream`, `FileOutputStream` and `RandomAccessFile` | 32 | 32 | 5 | 5 |
| Node, Rust, Java's `Files.newInputStream` and `newOutputStream` | works | works | 5 | 5 |

Rust's own `fs::rename` replaces a file that Rust has open. So a file that Node or Rust has open does not count when it is deleted or renamed, and for Java the report says that it depends.

**In use without being open**, measured on Windows Server 2022 and 2025 (`holds.py` on the branch `share-probe`):

| | delete | rename | replace | rename its folder |
|---|---|---|---|---|
| a program that runs, a loaded library | 5 | works | 5 | works |
| only mapped into memory, 2022 | 5 | works | works | works |
| only mapped into memory, 2025 | works | works | works | works |
| current folder of a program | 32 | 32 | not tried | 5 |

Python's `mmap` keeps the file open by itself, so it is the first table that counts there. The first and the last row are findings, the views are a hint.

**Six faults found by reading `linux_watch.cpp`**, each with a test that failed: calls that fail or do nothing (`RENAME_NOREPLACE`, two names of one file, a full target folder, another drive, a bad address) were reported. So was a deleted file in a renamed folder. The worst one: a signal ended a delete that was waiting for the answer, and the program got `EINTR`. That happened to 582 of 3,000 deletes with 5,000 signals a second, and to none without the tool. With a newer flag of the kernel (5.19) it is about 10, because a signal can still come before the helper has seen the call. The tool now refuses older kernels.

**22 modules of Go, 31 December 2026.** Not one of them was picked for its result, but all of them because they work with files. The tests ran on Linux with `open`, and again under Wine with a Go library that prints each delete and rename that is refused with 5 or 32. Wine is not Windows. 17 modules could be compared. 53 findings:

- 17 were refused under Wine too.
- 12 are wrong, all in one module, which opens its files with a call of its own on Windows that shares deletes. Nothing on Linux shows that. The README says so.
- 24 could not be compared: the test is skipped, not built or fails before that on Windows, or runs on Linux only. 4 of them deleted one of two names of a running program, which nobody has measured. Those are no longer reported.

Lock files were wrong at first, because programs have other code for them on Windows. A file with a lock is only a hint now, 16 in this measurement. Python, Node and Rust projects were not measured, nor was a real Windows machine: its log would show findings of other projects.

**The 12 wrong findings** came from a module whose own code for Windows has `FILE_SHARE_DELETE`. The tool now looks for that word in the repository, not in `vendor`, where a library only names the constant. If it is there, deletes and renames of open files are a hint and do not count. A replaced file and a renamed folder still count, because sharing does not help there. In a module of that kind 12 findings became hints. The price: in such a project a real finding is only a hint too.

**Signals again.** The 10 of 3,000 were measured with one process. With four that delete at the same time, 1,600 to 1,900 of 3,000 deletes in each ended with `EINTR`, because the helper looked at the files of one call while the others waited unseen. Now one thread does nothing but receive the calls. With four processes 94 to 111 of 12,000 deletes were interrupted, with twelve 264 to 350 of 33,000 to 36,000, with one 19 to 46 of 3,000. All that with 5,000 signals a second and a handler that does not restart calls. Zero is not possible in this way: the kernel lets a signal through until the call was received. Two other ways were tried and were worse: several threads that take turns, and a thread that stays awake for 50 to 500 microseconds.

**One caller, 31 December 2026.** With one process the second thread made it worse: on a runner with Ubuntu 24.04 106 of 3,000 deletes were interrupted, and the test allows 100. Now the thread that receives the calls looks at the files itself, as long as no two calls come at the same time. While it looks it goes on asking for others, and if one came, the second thread takes over until 1,000 calls in a row came one by one. The test runs with 5,000 signals a second. Interrupted of 3,000 deletes, on GitHub's runners:

| | One process, five runs | Four processes at the same time, each |
|---|---|---|
| Ubuntu 22.04 | 4 to 12 | 1 to 5 |
| Ubuntu 24.04 | 32 to 45 | 57 to 137 |
| Ubuntu 24.04, ARM | 35 to 63 | 140 to 220 |

A second round gave 3 to 12, 1 to 5 and 53 to 73 with one process, and 2 to 5, 22 to 35 and 122 to 165 with four.

In the container it was 27 to 36 before and 8 to 12 after with one process, and the same as before with two, four and twelve. A single thread that asks for others while it looks was tried too, and with two processes 300 to 400 were interrupted.

**If the second thread cannot be started**, for instance because the user has too many already, the helper ended, and then every delete and rename of the command failed. Now it does the work with one thread. Shown by a test that failed.

**One of two names**, measured on Windows Server 2022 and 2025 (`names.py` on the branch `share-probe`):

| | delete | rename | replace |
|---|---|---|---|
| open, the name that it was opened with | 32 | 32 | 5 |
| open, another name of the same file | works | works | works |
| a running program, either name | works, but 5 on 2022 if it is not deleted with POSIX semantics | works | works |

So another name of an open file was a false alarm, and is left out now. Shown by a test that failed. A running program with more than one name was left out before.

**Python, Node and Rust, 31 December 2026.** 19 projects, most of which work with files, not picked for their result: 9 in Python, 5 in Rust and 5 in Node. Five more in Rust did not build here. In 7 of them many tests failed or did not run here, also because something was missing, so they say little. One finding, a Rust test that deletes the folder it stands in. The source agrees. One hint, a lock file in Python. No false alarm was found, but these projects also show little that could be one. Whether something was missed is not known. Three modules of Go were run too: 12 hints in one, nothing in the others.

**The same machine before and after, on Linux.** 11 calls of the tool, with wrong arguments, a program that does not exist, a command that fails and one that leaves something behind. The files, rights, times and links in the project, home and temp folder were the same, except for the time of the temp folder, in which the test had made a file. No socket was opened, and the tool wrote no file. The thread sanitizer reported nothing. That was in a container. The runners came later, see below.

**Which test it was** is told if Go or pytest named the temp folder after the test. For others nothing shows it.

The twelfth review of `main` led to a fault here too: a test whose name ends in a number was shown under another name, `test_load2` as `test_load` and `TestSave2` as `TestSave`. Now Go's number is cut off at the ten digits it can have, and for pytest both names are given if both are possible. In Go `TestSave2` is still shown as `TestSave` if Go's number has nine digits or fewer, about one time in four. All code of this branch was read for that, so its next review has to be a clean one.

**False alarms looked for:** SQLite, `tempfile`, `multiprocessing`, Git, `sed`, `sort` and GCC delete or rename open files only in `/dev/shm` and, with SQLite, a `-shm` file. Both are left out.

**Traps found.** A process keeps the filter for its whole life, and if nobody listens, its deletes fail. So a helper process listens until the last one has ended. A delete that a program made three seconds after the command had ended still worked. What happens if somebody kills the helper itself was not tried. `sudo` does not work in the watched command.

The tests for Windows are green with the newest code of this branch, and so are those for Linux on the three runners.

**Review of the Linux part, 31 December 2026.** `linux_watch.cpp`, `opened.cpp` and the start of `main.cpp` were read line by line, with the two threads and `inFull`. One fault, shown by a test that failed before the change: the helper process kept every handle that the caller of the tool had left open. If the command left a program behind, somebody who waited for the end of such a pipe waited as long as that program ran. Now the helper closes them. The comparison of the machine before and after is a part of `linux_tests.sh` now. It found no difference on the three runners of GitHub, 12 calls each. Still not tried: the helper killed by somebody, and signals to stop the tool.

**Open:** the action on Linux, which needs a change in `action.yml`. A clean review.

**After the thirteenth review** of `main`, 31 December 2026: `linux_watch.cpp`, `opened.cpp`, the part of `main.cpp` for Linux and the README section were read once more and nothing was found. `linux_tests.sh` and `linux.yml` were not read again, and `main` had a fault in the code that both branches share, so this is no clean round.

**After the fourteenth review** of `main`, 31 December 2026: all of the Linux part was read, this time with `linux_tests.sh`, `linux.yml` and the tests in `unit.cpp`. Nothing was found there. `main` had two faults in code that both branches share, so the count of clean rounds stays at 0.

## 3.0.0: how long a program endures, chosen on 31 December 2026

**The feature.** `rsheldfile limit -- <test command>` finds for each test the longest time that a file may be held before the test fails: "TestSave gets through 100 ms, not 150". Now there is one hold time for all, and a test passes or not.

**Why this one.** Whoever repairs such a fault adds a loop that tries again, and has to pick how long. The numbers in use differ by a factor of 30: [2 seconds](https://tip.golang.org/src/cmd/internal/robustio/robustio_flaky.go) in the `go` command, whose source calls it arbitrary, and [60 seconds](https://github.com/isaacs/node-graceful-fs/pull/119) in graceful-fs. Nobody sees whether the loop does what it should, or gives up sooner. The reports were found with two web searches, and only excerpts were read.

**Left out:** names that Windows does not allow, such as `CON` or two that differ in the case only. That is useful too, but has nothing to do with held files, and other tools check names in a repository.

**The riskiest part**, to be tried before any code: is the limit the same in each run? A loop with random waits has no sharp limit, and tests that run at the same time shift it. If two searches for the same test differ by more than one step, only a range can be told, and if the range is wide, the feature is worth nothing. Then another one is chosen.

**The trial, 31 December 2026.** A small program saves a file, renames it and tries again in different ways. It ran 6 times for each hold time from 100 to 400 ms, in steps of 20, one save after the other, under Wine:

| It tries again | Always worked up to | Failed always from |
|---|---|---|
| 10 times, 20 ms apart | 200 ms | 220 ms |
| 8 times, 1 to 128 ms, doubled each time | 240 ms | 260 ms |
| with growing random waits, for 250 ms | 260 ms | not up to 400 ms, where 1 of 6 worked |

A loop with fixed waits has the same limit in each run. One with random waits has none, and the report has to give both ends: "always worked up to 260 ms, failed at times from 280 ms". That is still an answer to whether the loop is long enough, so the feature stays. Not tried: Windows itself, tests that run at the same time, and a real project. A fourth way of trying again was in the program too, but the tool let its file through as the fourth with a similar name, so it says nothing. `limit` has to deal with that. Each hold time costs a whole run, so the search should halve the range and take only tests that rename or delete.

**The same trial on Windows, 31 December 2026.** On a free runner with Windows Server 2025, `main` at `e5e37cc`, from 140 to 400 ms in steps of 20, 6 runs each, with a folder for each of the four ways, so that the tool held all of them (`retry.cpp` and `limit.py` on the branch `trial`). First one save after the other, then all four at the same time:

| It tries again | Always worked up to | Failed always from | At the same time |
|---|---|---|---|
| until 200 ms are over, every 10 ms | 180 ms | 220 ms | 180 and 220 ms |
| 10 times, 20 ms apart | 220 ms | 300 ms | 200 and 300 ms |
| 8 times, 1 to 128 ms, doubled each time | 280 ms | 360 ms | 300 and 360 ms |
| with growing random waits, for 250 ms | 260 ms | 400 ms | 260 ms, and 1 of 6 worked at 400 |

Wine had shown a sharp limit for fixed waits. Windows has none, probably because its `Sleep` may take up to 16 ms longer than asked. Only a loop that looks at the clock has one. Tests that run at the same time moved the ends by one step at most.

What follows for `limit`: it gives both ends for every test, never one number. A search that halves the range can be led astray by one lucky run between the two ends, so each end needs several runs before it is told. The feature stays, because "always worked up to 220 ms" is the answer that somebody with such a loop needs. Not tried: a real project, and a machine under load.

**The code, 31 December 2026**, on the branch `next-3`. After two plain runs the tests run with files held for 200 ms, which `--hold` changes, and for 3,200 ms. Then the search halves the steps between the longest time that worked and the shortest that failed, and the same at the upper end. All tests share one ladder of times, each a fifth longer than the one before. The first version gave every test times of its own and needed all 40 runs for six programs with different limits, the ladder needs at most 34. Each end is told after three runs. If the runs do not suffice, the report says that the numbers are not sure. That always happens if chance decides over a wide range.

`compare()` says which file it was and whether the cleanup of the test failed. The exit code is 1 if a test gives up before the time given with `--hold`.

In 300 simulated rounds no end was wrong. Under Wine three small programs with fixed waits got the limits that they have, in 23 runs. On a free Windows runner (Windows Server 2025) the Windows test has three programs that save 26 times: the one that does not try again always worked up to 40 ms and always failed from 50 ms, the one that tries for 120 ms from 120 to 200 ms, the one that tries for a second from 920 to 1110 ms.

**Real projects, 31 December 2026**, under Wine. The tests of four Go packages were built for Windows and run with `limit`, one after the other. They were picked because two of them rename with a loop that tries for 2 seconds, and two do not try again.

- The loop has random waits. Its tests always worked up to 1110 or 1330 ms and always failed from 1920 or 2300 ms. So a file that is held for 1.6 seconds can stop a program that tries for two, because the last wait may be a long one. Nobody sees that in the source at once.
- Two runs of `run` with `--hold` at the ends of one package agreed: no failure at 1110 ms, one at 2300 ms.
- In one of these packages three tests failed from 20 ms on, though others got through 1330 ms: one of its two renames has no loop. That is what the feature is for.
- In the packages without a loop 13 tests failed, 12 of them with 20 ms already, the shortest time that is tried.
- 8 to 22 runs, in 17 seconds to 3 minutes.

**At the same time.** A Go test with eight subtests that try for 100, 250, 500 and 1000 ms, two of each, got 120, 260, 450 and 920 ms as the last time that always worked, and 150, 310, 530 (once 640) and 1110 ms as the first that always failed. With `t.Parallel()` in all eight the numbers were the same.

**Under load**, with three loops on two processors, the loop of 2 seconds always failed from 1600 ms instead of 1920 ms in one test, and one test moved to "the test's own cleanup". The file that is shown came from one run only, so that could change from one call to the next. Now all runs with the same hold time are compared together, and the test counts as the project's if one of them shows that. If chance decided and the first run had passed, the report had no file at all. That is repaired too. Both shown by a test that failed.

**Rust, 31 December 2026**, under Wine. The tests of three crates that replace files by renaming were built for Windows. One held no file. In the other two 25 of 37 and 4 of 5 tests failed, and nothing in their source tries again. The first report was misleading: "failed at times from 20 ms, always failed from 640 ms" looks like a program with some patience. In truth these programs rename right after the last write, and the tool opens the file a moment too late now and then, with any hold time. The search looked for an upper end that does not exist, and used up all 40 runs. Now a test that fails with the shortest time gets no upper end, the report says why, and it counts the files that were missed. The same project needs 8 runs instead of 40. Shown by a test that failed.

**Two faults found on the way**, each now with a test: a Go test with subtests was listed beside them, and a long line of output could be cut inside a letter.

The numbers help, so the feature stays. Not tried: a real project on Windows itself, other runners than Go and Cargo, and a project whose files are let through because their names are alike. Those are counted and make a limit look longer.
