# Changelog

Dates are the release dates. The versions before 2.0.0 run on 64-bit Windows only.

## 3.1.0 (1 January 2027)

### Fixed

- `limit`: if the test process ended early while files were held, or a test skipped itself, the report counted that test as one that never failed. It now says that the limit is not known, and the exit code is 2.
- `run`: a test that passes without a holder and skips itself in every run with one was not mentioned. The report now names it. The exit code stays as it was.
- `open`: Rust programs of more than 64 MB could be taken for C programs, and then deletes that work on Windows were reported.
- `open`: if the helper process was killed, the message blamed the kernel.
- Folders on a network drive could not be watched at all, because the tool asked Windows for more than it gives there. It then used a whole processor while it saw nothing.
- An error of gRPC such as `{ code: 5, details: ... }` was read as error 5 of Windows, and an error name such as `EBUSY` was missed if the line had `errno.EBUSY` before it.

## 3.0.0 (1 January 2027)

### Added

- `rsheldfile limit -- <test command>` finds for each test how long a file may be held before the test fails. It gives both ends, the longest time that always worked and the time from which it always failed, because between them chance decides.

## 2.0.0 (1 January 2027)

### Added

- `rsheldfile open -- <test command>` runs on Linux. It lists files and folders that the tests delete, rename or replace while a program still has them open, runs them or has them as its current folder, because Windows would refuse that. It needs no Windows machine and no rights. If the project's own code for Windows has `FILE_SHARE_DELETE`, deletes and renames of open files are only a hint, because such files may be open to others there.

## 1.0.0 (1 January 2027)

### Added

- `rsheldfile use --watch <folder> -- <program>` starts a program, holds its new files while somebody uses it, and lists the calls that a held file stopped: which file, when, and whether the program got it done later. It needs no tests and no run to compare with, because Windows tells the holder of a file about such calls.

### Fixed

- A program whose path has a blank in it, such as `"C:\Program Files\x\y.exe"`, could not be started if nothing followed it. Windows was asked for `C:\Program`.
- The tool waited without a limit at the end of a run if another program kept making files in a watched folder. Now it waits for two seconds at most.
- If the project was in a folder with a name like `test` or `test-utils`, or had such a name itself, failures of its code in `unittest`, Jest, Vitest and Mocha were listed as the test's own. Now the names of folders in front of the project do not count, nor does that of the repository.
- JUnit XML from Go programs such as `gotestsum` has tabs and quotes written as numbers (`&#x9;`, `&#34;`). They were not read, so the place of an error could be lost.
- `unittest` and JUnit XML: if a test deleted a folder itself and that failed, the report could say that the program's delete did. Such a test is now listed as "cause not shown", also in Go and pytest.
- JUnit XML: a test whose class name or title has text such as ` name=x` in it got a wrong name in the report, and could not run again alone.
- The tool ended with a crash if the tests made a file such as `.tmp-12` in a folder below one whose name has 21 letters. It took them for files of Vitest and read past the end of the name. The tests were stopped as well, and the tool's temp folder stayed.
- pytest: a fixture with `autouse=True` on a line of its own was not seen as one that every test gets. If it deleted files, the delete could be taken for the program's.
- Python projects with their code in a folder `lib`: the tool took such files for Python's own library, so failures of the project were listed as the test's own.
- pytest: if a parameter of a test had `::` in it, as in `test_save[::1]`, the text of its failure was not read from the output, its temp folder was not recognised, and a rename that the test made itself could be listed as a failure of the project. The last also happened with a blank in a parameter if the results came from JUnit XML.
- Go: after a panic in a program built with `-trimpath`, the report named a file of Go itself, and a call of the test was listed as a failure of the project.
- Go projects with a folder `src\runtime` or `src\testing`: after a panic the report could name a place further up, or call it the test's own.
- A folder with a blank in its name, in front of the project, of Go or of Python: the report took only the part behind the blank for the path of a source file. With Go or Python in `C:\Program Files` a failure of the test itself could be listed as one of the project, and with a project in `C:\my test\store` one of the project as the test's own. The same goes for a folder on a network drive, such as `\\server\my tools\Go`.
- Go: the temp folder of a subtest was not recognised if its name has a sign that Go leaves out there, such as `:` or a quote, or more than 64 letters. With `::` in the name, as in `TestDial/::1`, the tool also took a part of it for the test's function, so a rename that the test made itself could be listed as a failure of the project.
- Go and pytest: if one test has the name of another and a number, such as `test_load` and `test_load2`, or `TestDial/1` next to `TestDial/a`, the report could give one of them the file of the other. Where the name of the folder fits both, the test is now listed without a file.
- Go with JUnit XML, as `gotestsum` writes it: a delete of a file with an ordinary name that the program could not do and did not report was never tied to a test. With the output of `go test` it was.
- If one test makes a file with a random name and deletes it, and another gives a file such a name with a rename and keeps it, the kept file could be shown as one that the program failed to delete.
- If Windows dropped file notices, a hidden delete could still be counted as one that did not happen, although the notice about it may have been among them. The same goes for a rename whose new name stands in the output, and for the list of files that a run left in the project. Now such a test is listed as "cause not shown", as with other hidden renames.
- `exit code: 5` or `exited with code: 32` in the output was taken for Windows' error 5 or 32. A program chooses that number itself.
- pytest 9 and the plugin `pytest-subtests`: a subtest that failed was not seen, neither one of the `subtests` fixture nor one of `self.subTest` in `unittest`. pytest lists the test around it as passed in some of these cases, so the tool did too and could report that nothing failed. Now the test counts as failed, with the text of its subtests. JUnit XML was read correctly before.
- The action: `--` in `options` is refused, because the rest of the options would have been run as the test command. The folder that the tool is built in is deleted at the end, and the build leaves no MSBuild behind. A `~~~~~~` in the report no longer ends the block in the job summary.
- `return code: 5` and `status code: 5` were taken for Windows' error 5 too, as `exit code: 5` above.
- A word that `cmd` handles itself, such as `echo` or `call`, started a program of that name if the current folder or `PATH` had one.
- pytest: the temp folder of a test was not recognised if its function has letters outside of ASCII in its name. If the name ends in such a letter and a parameter with `::` follows, the text of the failure was not read either.

## 0.6.11 (31 December 2026)

### Changed

- Output with more than 10 million lines, or more than a million tests in one run, ends the tool with a message. Before, it could use up the memory.
- Source files of more than 16 MB are not read.

### Fixed

- A test name or message with a line break, or with text that GitHub Actions reads as a command, is now shown as plain text.
- `--keep` wrote through a file in that folder that was a link to another file. Now the link is replaced and the other file stays as it is.
- `--keep` did not say so when it could not save a file.
- The saved output of all runs was in memory twice while the tool wrote its report.
- A folder that the tool could not read, say because its path was longer than 260 characters, hid all files behind it. The report then could lack places and findings, or JUnit XML files.
- A held file whose name changed in nothing but the case, and then once more, was lost track of.
- If a message around the error named another held file, the report could name that file and the wrong operation, as in "cannot save a: remove b: Access is denied". Now the file beside the error text counts. In Go this also decides between the two files of a rename.
- Go: the file in which the test library rapid saves a failure is left alone.
- An entry of `PATH` such as `C:.`, which means the current folder, was used to look up the test command.
- The README did not say that tests cannot run again alone if the command is one piece of text, as in the action.

## 0.6.10 (31 December 2026)

### Changed

- A test command that is given by its name alone, such as `go`, is looked up in `PATH` only. Before, Windows looked in the current folder first, so a `go.exe` in the project would have run instead. To run a program of the project, write `.\gradlew`.
- If the tests print, or report as JUnit XML, more than 256 MB, the tool says so and stops. Before, it could run out of memory.
- Only the first and last 128 KB of what a single test printed are compared. Before, a test that printed megabytes could keep the tool busy for hours.
- A new link is held itself, not the file it leads to.
- A test command with more than one line is refused if it needs `cmd`. Before, `cmd` ran the first line only, and the report did not say so.

### Fixed

- If both files of a failed rename were held, the report could name the wrong one of the two.
- Removing the temp folder took the read-only attribute from a file of yours if a test had left a hard link to it.
- Thousands of nested folders, or paths longer than 260 characters, in the temp folder could crash the tool at the end or stay behind.
- A folder of JUnit XML files that changed while the tool read it could end the tool and leave its temp folder.
- Control characters in test names and output no longer reach the console.
- `GOFLAGS` longer than 4095 characters were lost.
- The action without `options` ended with "unknown option" and tested nothing.
- The action: `exit-code` is 2 if the tool could not be built or does not run on this runner. Before, it was empty.
- `--dir` and a program with a relative path, such as `.\build\tests.exe`: if the folder that the tool was started in had such a program too, that one ran.
- A blank in front of the command, quotes around the program or an `&` right behind it led around the lookup in `PATH`.
- A program that a test left running outside of the job, and that never stopped printing, kept the tool waiting.
- The notices about files in the temp folder and in the project were not in the order of time, and with `--watch` for a folder around the project each of them came twice. Both could lead to a wrong or a missing entry in the report.
- In rare cases the tool could wait forever at the end of a run.
- One line in another encoding damaged the letters outside of ASCII in all other lines of the output.
- Thousands of nested folders, blocked renames, failed pytest tests or Cargo programs could crash the tool or keep it busy for minutes to hours.
- The action: if one job used two versions of it, the second use could run the program that the first had built.

## 0.6.9 (never released by itself)

### Added

- Node: if nobody catches an error and the process ends without test results, the report shows the file error that ended it.

### Fixed

- `unittest`: if the cleanup of a test failed on a file that the test had made itself, the report could name that file instead of the one that the program could not rename.
- Python: more random names of temp files are recognized, those of `NamedTemporaryFile` with the ending of the file it replaces and those that end in `.part`. Before, the report could name a later rename of the same test.
- Jest, Vitest, Mocha and `node --test`: if a hook or a `finally` of a test removes the test's folder with a function of the program, that counts as the test's cleanup.

## 0.6.8 (31 December 2026)

### Added

- `cargo test` and `unittest`: if a program hides that it could not delete a file, the test runs again alone and the report names the file. This also works if the cleanup of a `unittest` test failed after its own assertion.
- The report says how many tests could have run alone but did not, because that would take too long.

### Changed

- The data files of coverage.py are left alone. Before, pytest-cov could stop pytest, and the failed tests had no details.
- Jest: the report finds the file error that ended the program even if a longer summary follows it.
- Go: if a test has a single file, its name in the output is enough to count a hidden delete.
- Rust: code after `#[cfg(any(windows, test))]` counts as the program's.

### Fixed

- Rust: if several renames did not happen, the report could name the file of another test.
- Python: a temp file whose random name has no digit, or a `_`, was not always recognized, so a hidden rename could be missed or another file named.
- Go: `defer` in a function that the test calls on the spot counted as the end of the test. The same went for `finally:` in Python if more of the test follows, or in a loop.
- Go: a log line of a test that runs at the same time could be taken for this test's failure.
- pytest: fixtures named with `usefixtures` or `name=`, and helpers from another test file, count when the tool checks if a test deletes files itself.

## 0.6.7 (27 December 2026)

### Added

- pytest: a file with an ordinary name that the program could not delete counts without an error in the output, as in Go.
- Jest: when the program ends the test process after a file error, the report shows that error.
- If a held run gives no test results, the report shows how it ended, and which files earlier runs left in the project.
- If pytest, Go, `unittest`, Jest or Vitest ran tests and did not name them, the report says which option is missing.

### Changed

- Files in folders such as `testutil`, `test-utils` or `testing` count as part of the tests.
- Go and Python: deletes that run when the test is over, such as `defer os.RemoveAll(dir)`, no longer keep a hidden delete of the program from being counted.
- Go: a failed delete that the program prints counts if the failed test deletes nothing itself. Before, no test in its folder could delete anything.

### Fixed

- If several renames of a test did not happen, the report could name a later one instead of the one that stopped the program.
- pytest: if several tests have the same name after pytest cuts it, a file could be missed or another one named.
- Go: if the output gives only the name of a file, the report could name the file of another test.
- Go: a helper of the tests that opens a file itself was taken for the program.
- Jest, Vitest and Mocha: a delete that a hook makes with a package such as fs-extra was taken for the program's.
- Jest and Vitest: cleanups by packages for temp files such as tmp-promise, and by helpers in other files, could be taken for the program's.
- Jest and Vitest: when an error had no stack, that of another error below it could be read.

## 0.6.6 (27 December 2026)

### Added

- Go: a file with an ordinary name that the program could not delete, such as a lock file, counts without an error in the output if nothing else in the test's temp folder can explain the failure.
- Jest and Vitest: the same when the test runs alone, if only hooks and other tests in its file delete anything.
- A test counts if its output names a file that is missing, and the plain runs make that file by renaming a temp file which was held.

### Changed

- Jest and Vitest: a failed delete whose place is not known counts if the test's own file and the helpers delete nothing. Before, no test file of the project could delete anything.
- Go: only functions in the tests that the failed test calls are taken for helpers that rename or delete files.
- Runs of single tests may take as long as all runs before them. The limit was a minute.
- README has pictures.

### Fixed

- Rust: closing a `TempDir` in the test was taken for the project's failure.
- Jest: with `cacheDirectory` in the project folder its cache files were held, and the whole run failed.
- Jest: an error object that the test compares was reported as "file access", although it says what was called.
- Jest and Vitest: the word `RENAME` in any test, as in SQL, could keep runs of single tests from being counted.

## 0.6.5 (27 December 2026)

### Added

- `cargo test`, `unittest`, Jest and Vitest: tests whose output shows no held file run again alone, without a holder and with one. If a rename is missing only with the holder, the report lists it. Before, a program that hid the failed rename was found only if the test's message had the path.
- Jest and Vitest: when an error is caught and compared in the test, the report says whose call it was. Before, it was always taken for the test's own.
- Error lines in `.jsx`, `.tsx` and `.cts` files are read.

### Changed

- When the output of a Rust test names a file that was not held, the report gives the held file whose rename did not happen, if it is in the same folder.
- `--keep` marks the files of single tests with `-alone`.

### Fixed

- A log that is rotated many times within one hold made the tool use gigabytes of memory until it was stopped.
- The report could name a file of another test if both files have the same name and the output gives the folder.
- Go: a failed delete of the program was listed as "cause not shown" if another test in the folder deletes files.
- Jest and Vitest: a rename that the program hid was missed when the test's cleanup then failed on the same file.
- The check before the first run failed if a crashed run had left its folder behind.

## 0.6.4 (26 December 2026)

### Added

- Vitest and pytest: tests of a file that could not be loaded show the error of that file. Before, they were under "Did not finish" without a reason.
- Go and pytest: a temp file that the program could not delete counts without being named in the output, if it is still in the temp folder of the failed test.
- Go: a failed delete that the program only logs counts if no test in that folder deletes files.

### Changed

- JUnit XML: what a test printed now follows its failure and is treated as printed text, whichever tool wrote the file. This helps with pytest's `junit_logging`, unittest-xml-reporting and Vitest.
- Vitest's own temp and cache files are not held any more. A held one stopped the whole run.
- Names from jest-junit are shown once and not twice.

### Fixed

- pytest with `junit_logging`: errors that the program printed were listed as the test's own.
- Vitest: a printed error was judged by the place where the test failed.
- JUnit XML from `unittest`: a failed cleanup of the test was taken for the project's failure.
- Python: errors inside an `ExceptionGroup` were not tied to their traceback, so a failed cleanup counted as a finding.
- Python: when the program printed an error about its own temp file and the test deletes another file itself, the failure was listed as the test's own.
- The time from creation to opening could show many minutes, because a copied file may keep its old creation time.

## 0.6.3 (26 December 2026)

### Added

- `--keep` also saves the JUnit XML of every run.

### Changed

- pytest: an error that the program printed and the test compares, or that is in the captured output, counts unless the test renames or deletes files itself. Before, it was listed as the test's own.
- Mocha: tests that did not run because a hook of their suite failed show the error of that hook. Before, they were under "Did not finish".

### Fixed

- pytest: when a test and its cleanup both failed, the second error was judged by the traceback of the first. The report named the wrong file or missed the failure.
- pytest with JUnit XML: a failed cleanup after an error that the test expects was taken for the project's failure.
- A rename was shown for a test that never makes it, because a test with other parameters does.
- When the output gives the path of a temp file that is still there, renames of other files are no longer shown for that test.
- Python: held files with letters that the output cannot show, printed as `\u6d4b`, are recognised.
- When a cleanup tripped over a temp file, the file and the output in the report could come from different runs.

## 0.6.2 (26 December 2026)

### Added

- The report lists held temp files that the program did not delete when the output of no test shows them. Go and pytest do not need this list.

### Changed

- Node: a failed delete without a stack, as `node:fs/promises` gives it, counts if no test file of the project deletes anything.
- Python: when the program ends with an error and the test's cleanup then trips over its temp file, the failed rename counts even if some files of that kind stay in the plain runs too.

### Fixed

- pytest: the arguments that it prints in a traceback, such as `exc = PermissionError(13, ...)`, turned a failed cleanup of the test into a finding.
- Node: the line `code: 'EBUSY'` turned a failed `afterEach` into a finding.
- A file name with a number that is the same in every run was taken for a temp file.
- When the output names a held temp file, a rename in another folder is no longer tied to the test.
- Tests whose names change from run to run were listed as "Did not finish".

## 0.6.1 (26 December 2026)

### Fixed

- Python: a test that puts its own function in the place of `os.replace` and calls the real one was blamed for the project's call.
- Python: a traceback that pytest quotes from a child process is read.
- Python: source lines in a traceback are no longer taken for messages, and errors that a test raises itself are left out.
- Python: an error whose traceback `assertRaises` cut off now shows its operation.
- A temp folder that the program could not delete, and did not say so, counts if the test's output names it.
- When a test's cleanup trips over a temp file that the program failed to rename, the report shows that rename.
- A file name without a folder is not tied to a rename in the folder of another test.
- Rust: error 32 without a file name does not count if a test in that file opens files with `share_mode(0)`.

## 0.6.0 (26 December 2026)

### Added

- The output of `python -m unittest -v` is read. Before, the tool compared the command as a whole, or took a few lines for Cargo's output and said that nothing was wrong.
- Python's own tracebacks show whose call failed, not only those of pytest.

### Changed

- "Failed in some held runs only" says how many runs failed, what the test printed and what that means. The last lines of the report count these tests too.
- A temp file that the program could not delete, and did not say so, counts if the test's output names it.
- A Rust test that returns its error counts if the test does not rename or delete files itself.
- The report shows the message of a failed Node test instead of its duration, and says when a test printed nothing.

### Fixed

- Go: a helper of the tests that deletes files was taken for the project.
- Go: `replace a b` in an error is a rename, not an open or a delete.
- Python: a temp folder that `unittest` removes after a test was taken for the project's call.
- Renames that a failed test shows itself were listed a second time as renames without a test.
- When the last plain run stopped early, changed tests without a result were listed as "Still fails without a holder". They keep their place, and the report counts them.
- Node and pytest: an assertion that quotes a file error was taken for the place of the call.

## 0.5.0 (25 December 2026)

### Changed

- Temp files with a hexadecimal number or six random letters in their name are recognised as one kind.
- A held file that gets a new name is still known to be held. Before, one such file could hide all error 5 failures of a run.
- A file call above the reported Rust line no longer counts when it handles its own error.

### Fixed

- A test whose output only gave a file name could be blamed on a file of the same name in another test's folder.
- Cargo: two test programs with a test of the same name shared one output, and results were lost when a child process printed in between.
- pytest: a failure message that ends in a bracket put the test in "Did not finish".

## 0.4.0 (25 December 2026)

### Changed

- Rust's error 5 also counts when some files of the same kind keep their name in the plain runs. Those are taken off first.
- Hidden renames are tied to tests in JUnit XML from Go and pytest. For TAP, Cargo and JUnit XML the report says when it cannot tell which folder a test uses.

### Fixed

- A Rust test that makes its own file call over several lines was counted as the project's failure.
- What a Mocha test prints went to the test before it.
- A temp folder left behind by a killed run stopped a later one.

## 0.3.0 (25 December 2026)

### Added

- The report says how many files each `--skip` left out, or that it matched none.
- `--keep` saves the time of each hold.

### Fixed

- Hidden renames were often tied to another test that used the same file name.
- Rust's error 32 without a file name counted when a helper of the tests had caused it.
- When several held files fit an error, the report shows the one with the closest path.

## 0.2.0 (25 December 2026)

### Added

- A rename that did not happen because of a held file counts, even if the program hides the error.
- Rust's error 5, which names no file, counts when a rename onto a held file was blocked.
- `--skip <name>` leaves files or folders alone, `--watch <folder>` adds a folder.
- Tests without a shown cause name a held file to look at, when there is one.

## 0.1.0 (25 December 2026)

First version. It reads the output of Go, pytest, TAP, Cargo and JUnit XML, and compares the exit code of any other command.
