<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/banner-light.webp"><img width="100%" src="docs/images/art/banner-dark.webp" alt="rsHeldFile. A sheet of paper crushed in a clamp."></picture>

A Windows program writes a file and renames it a moment later. On most machines that works. On some, another program has already opened the new file: an antivirus, a search indexer, a backup tool. The rename fails with "Access is denied" or "The process cannot access the file because it is being used by another process", and the bug report says "happens sometimes, cannot reproduce".

rsHeldFile reproduces it. It runs your tests as usual, then runs them again while it opens every new file itself and keeps it open for 200 ms. Tests that fail only the second time are listed with the file, the operation and the error code.

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/how-light.webp"><img width="100%" src="docs/images/art/how-dark.webp" alt="Three steps. Your tests run as usual. They run again while every new file is held open. Tests that fail only then are listed."></picture>

```
rsheldfile run -- go test -v ./...
```

```
FAILS ONLY WHILE A FILE IS HELD (1)

  example.com/store TestSave
    rename failed with error 32, strict holder
    held file  %TEMP%\TestSave2971587150\001\data.db.tmp
    output     store_test.go:12: rename %TEMP%\TestSave2971587150\001\data.db.tmp ...
    seen at    store_test.go:12
```

For a program without such tests there is `rsheldfile use`, which holds the new files [while you use it](#while-you-use-a-program).

On Linux there is `rsheldfile open`, which lists files that your tests [delete or rename while they are still in use](#on-linux). Windows would refuse that. Everything else runs on Windows only.

## Which calls break

Measured on Windows Server 2025 with NTFS. The tool holds files in two ways: `shared` lets other programs rename and delete the file while it is open, `strict` does not. Real programs do both, so the tool tries both.

| Your program does this to a held file | `shared` | `strict` |
|---|---|---|
| renames it | works | error 32 |
| renames another file onto it | error 5 | error 5 |
| the same with POSIX semantics, as Rust's `fs::rename` does since 1.85 | works | error 5 |
| renames the folder it is in | error 5 | error 5 |
| deletes it | works | error 32 |
| deletes it, then removes its folder | works | error 145 |
| closes a temp file that deletes itself, then makes it again | error 5 | not held |

The usual repair is to try again for a short time when a call fails with 5 or 32.

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/divider-light.webp"><img width="100%" src="docs/images/art/divider-dark.webp" alt=""></picture>

## Getting it

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/install-light.webp"><img align="right" width="110" src="docs/images/art/install-dark.webp" alt=""></picture>

The release page has a zip for 64-bit Windows and an archive for Linux on x86-64, each with one program in it. It needs no installation. The program is not signed, so Windows may warn you the first time.

To build it yourself you need CMake 3.20 and a C++20 compiler, nothing else.

```
cmake -S . -B build
cmake --build build --config Release
```

`rsheldfile check` tells you whether holding files works on the current drive. `rsheldfile --help` lists all options.

## In GitHub Actions

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/action-light.webp"><img align="right" width="110" src="docs/images/art/action-dark.webp" alt=""></picture>

```yaml
jobs:
  held-files:
    runs-on: windows-latest
    steps:
      - uses: actions/checkout@v5
      - uses: Revengesuzuki/rsHeldFile@v3.1.0
        with:
          command: go test -v ./...
```

The action builds the tool from the version you name, which takes about a minute, and puts the report in the job summary. The step fails if the tool's exit code is not 0 (see below), and its output `exit-code` has the number. Add `continue-on-error: true` if you only want the report. `options` passes options such as `--hold 500` or `--junit results.xml`, and `working-directory` sets the folder.

## Telling it about your tests

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/use-light.webp"><img align="right" width="110" src="docs/images/art/use-dark.webp" alt=""></picture>

Put the test command after `--`. The tool recognises the output of these runners:

| Runner | Command |
|---|---|
| Go | `go test -v` or `go test -json` |
| pytest | `pytest -rA` or `pytest -v` |
| unittest | `python -m unittest -v` |
| Node and Mocha | `node --test --test-reporter=tap`, `mocha --reporter tap` |
| Cargo | `cargo test` |
| Vitest | `vitest run --reporter=junit --outputFile=results.xml`, and `--junit results.xml` for the tool |
| Jest | `jest --reporters=jest-junit`, and `--junit junit.xml` for the tool |
| anything else that writes JUnit XML | add `--junit results.xml` |

A program given by its name alone, such as `go`, has to be in `PATH`. For one in the project folder, write `.\gradlew`.

For any other command it compares only whether the whole command succeeded, and the report says `Results read as: command`. If one of these runners ran tests and did not name them, the report says which option is missing.

New files are held in the project folder and in a new temp folder that the tests get through `TEMP`. A file that existed before and is only written again is not held. The caches and temp files of the test runners, the data files of coverage.py and `.git` are left alone.

- `--watch <folder>` adds another folder.
- `--skip <name>` leaves files or folders alone, for example `--skip "@test_*"` when a held helper file stops the whole run. The report says how many files each name left out.

## While you use a program

Most reports of this kind come from people who saved a document or changed a setting, and many programs have no test for that.

```
rsheldfile use --watch "%APPDATA%\MyEditor" -- "C:\Program Files\MyEditor\editor.exe"
```

(In PowerShell write `$env:APPDATA\MyEditor`.)

This starts the program and holds each new file in that folder, and in the temp folder of the program. Save, change a setting, close the program. Each time a held file stops a call, a line appears at once, so you can see which click it was. The report comes when the program ends, or when you press Ctrl+C.

```
STOPPED BY A HELD FILE AND NOT DONE LATER (1)

  C:\Users\me\AppData\Roaming\MyEditor\settings.json.tmp
    at         12:01:33
    a call to  rename the file (or delete it)
```

There is nothing to compare with here, and none is needed: Windows itself tells the holder of a file about each call that its handle stops. The tool then looks what became of the file.

| The report says | Meaning | Exit code |
|---|---|---|
| Not done later | The file still has its old name, was not deleted, or was not replaced. | 1 |
| Not clear | The program deleted the file, renamed another one with a similar name, or got it done more than 5 seconds later, which may be the next save. Or the folder of the file was moved or deleted, or Windows dropped notices, so nobody can tell. | 0 |
| Done a moment later | The program tried again and it worked. | 0 |

A file that was not deleted may be harmless litter, and a setting that was not saved is lost. The tool cannot tell them apart, so look at the list. The exit code is 2 if no new file was held.

The holder is `strict` unless you say `--holder shared`. `--hold`, `--skip`, `--dir` and `--all` work as with `run`.

**Try it with a copy of your data.** A program that handles a held file badly can lose what you save. Other programs that save in the same folder meet held files too, and the report does not say which program made a call. The tool therefore refuses folders that many programs share, such as your user folder or all of `%APPDATA%`. Close a copy of the program that is already running, because many programs hand over to it and end at once.

## On Linux

Linux lets a program delete or rename a file that is still open. Windows does not, so a test that forgets to close a file passes on Linux and fails on Windows. This finds such places without a Windows machine:

```
rsheldfile open -- go test ./...
```

```
WINDOWS WOULD REFUSE THIS, IT IS STILL IN USE (1)
  Close the file first, or leave the folder.

  /tmp/TestLeak1845/001/leak.txt
    deleted while it was open, error 32 on Windows
    test       TestLeak, by the name of the folder
    open in    /tmp/go-build22/b001/x.test (go)
    call by    the same process
```

It works with any command. The kernel tells the tool about each delete and rename before it happens, and the tool looks who has the file open. Every call then goes on as it is.

What Windows refuses was measured on Windows Server 2022 and 2025. It depends on the use:

| The file or folder | delete | rename | replace | rename a folder above |
|---|---|---|---|---|
| open in Python, Go, C, C++ or Ruby | 32 | 32 | 5 | 5 |
| open in Node or Rust | works | works | 5 | 5 |
| a program that runs, or a loaded library | 5 | works | 5 | works |
| the current folder of a program | 32 | 32 | | 5 |

If a file has more than one name (hard links), only the one that it was opened with is in the way.

These are listed as hints and do not count: files open in Java, PHP and other languages that were not measured, because it depends on how they were opened there. Files that the program has locked with `flock` or `fcntl`: such a program needs other code for them on Windows. Files that are closed but still mapped into memory, which only Server 2022 refuses to delete.

Limits:

- It needs Linux 5.19 or later on x86-64 or ARM64, and no rights. `sudo` does not work in the watched command, and neither does a program that watches others in the same way.
- Code that is there for Linux only, such as a test for inotify, is reported too, and so are files that a library opens in another way on Windows, where it can share them. Look what the program does there. In 22 Go modules 12 of 53 findings were wrong for that reason, all in one module that has `FILE_SHARE_DELETE` in its code for Windows. If the project's own code has that word, deletes and renames of open files are not counted any more, only shown. 17 were refused under Wine as well, and 24 could not be compared. In 19 projects in Python, Node and Rust it reported one failure, which fits the source; in 7 of them many tests did not run.
- The name of the test is only known if Go or pytest named the temp folder after it. If the name ends in a number itself, as in `TestSave2`, it may lack that number.
- A signal that arrives within a few microseconds after a delete began can stop it with `EINTR`, which local drives do not do otherwise. With 5,000 signals a second that happened to 1 to 6 in 100 deletes. A handler that restarts calls, as in Go, is not affected.
- Do not kill the second `rsheldfile` process. As long as programs of the command run, their deletes and renames need it. Without it they all fail, and the report says that it was killed.
- It does not see deletes and renames of 32-bit programs, nor those that a program hands to `io_uring`.

To build it: `cmake -S . -B build && cmake --build build`.

## How long a program endures

A program that tries again has a limit too, and most people pick that number by feel. `limit` measures it.

```
rsheldfile limit -- go test -v ./...
```

After two plain runs the tests run again and again, with files held for a longer or a shorter time. For each test that fails at some point the report gives both ends:

```
Gets through 200 ms, but not through any time (1)

  TestSave/tries500
    always worked  up to 450 ms
    failed at times from 530 ms
    always failed  from 640 ms
```

That test tries for 500 ms. Between the two ends chance decides, because Windows wakes a program up late and some programs wait for random times. Each end is told after three runs, and the steps are about a fifth apart, so the numbers are no exact measurement.

- `--hold <ms>` is the time that you want your program to get through (default: 200). A test that gives up sooner comes first in the report, and the exit code is 1.
- `--most <ms>` is the longest time that is tried (default: 3200).
- `--tries <n>` limits the runs with held files (default: 40). A project whose tests all have the same limit needs about 20, so use a part of the tests that runs in seconds.
- `--runs <n>` is how often each end is seen (default: 3), and `--holder shared` tries the holder that lets others delete and rename.

A program that does not wait at all fails with 20 ms, the shortest time that is tried. It may pass now and then with any time, if the tool opens the file too late. The report says so and gives no upper end.

A test that gives no result in some run, because it skips itself or its process ends, has no limit that could be told. The report counts such tests, and the exit code is 2 if no other test gives up too soon.

A busy machine moves the ends. In one trial a test that always failed from 1920 ms on failed from 1600 ms on while other programs used the processor.

## What counts

The tests run twice as usual, then twice with each kind of holder. A test is listed under "FAILS ONLY WHILE A FILE IS HELD" if it passes in every plain run, fails in every run of one holder, and one of these is true:

- Its output shows error 5, 32, 33 or 145 for a file that was held, and the call is not the test's own setup or cleanup. Node's promises do not say where the call was made. A failed delete counts there only if neither the file of that test nor a helper of the tests deletes anything. The same goes for an error that a Go program only logs, with the tests in that folder.
- Its output shows no file, but a rename that happens in the plain runs did not happen because a held file was in the way. The file must be this test's own: it is in the test's temp folder, or the output gives its path, the path of its folder or that of the file it should have become. The name alone is enough only if no other file of that name was left alone in the run. If several renames of a test did not happen and no error message names one, the report gives the one that comes first in the plain runs.
- Its output names a temp file that was held, and the plain runs always delete or rename files of that kind. The program could not delete it and did not say so. With Go and pytest it is enough that the file is still in the test's temp folder, unless the test deletes files itself. Deletes that run when the test is over, such as `defer os.RemoveAll(dir)`, do not matter. With Go this also works for files with an ordinary name, such as a lock file, if nothing in that folder is renamed. The test must go on after the delete in the plain runs, or its output must name the file or its folder. With pytest it works for such files if the plain runs delete the file and leave its folder, and neither the test nor its fixtures delete files. Only the `strict` holder can cause this.
- It is a Rust test that shows error 32, 33 or 5. Rust does not name the file, so the tool reads the source line that reported the error, or the whole test function if the test returned the error. If the test made the file call itself, it does not count. Error 5 has many causes, so it also needs a blocked rename for each test that shows it.

Files in folders such as `testutil`, `test-utils` or `testing` count as part of the tests. The names of folders in front of the repository do not count.

If the test process itself ends early, the report looks for the file error that ended it: a panic in Go, an exception in C++, an error in Node that nobody caught, or in Jest the last message of a program that called `process.exit()`.

Then one more plain run checks that the test still passes.

Cargo, `unittest`, Jest and Vitest do not say which files belong to which test. If one of them is named in the command (`npm test` is not enough) and its arguments are separate words, tests whose output shows no held file run again alone, once without a holder and once with. The action passes the command in one piece, so it cannot do this. The tool does it only if a rename is missing that no listed test explains, or if a test may have met a hidden delete. It takes five tests, and up to thirty as long as that needs no more time than all runs before it, or a minute. If there were more, the report says how many. If a rename happens only without the holder, the test is listed with it, unless the test itself or a helper in its file renames files. The same goes for a delete, if neither the test nor its helpers delete anything before the test is over and it is clear which file is meant.

Tests that changed for another reason, or for one the output does not show, are in lists of their own. So are tests that failed in only some of the held runs. The report shows the held file for those too, if there is one, but they do not change the exit code to 1.

| Exit code | Meaning |
|---|---|
| 0 | no failure was tied to a held file |
| 1 | at least one was |
| 2 | no full answer: nothing was held, tests did not finish, or the command did not run |

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/divider-light.webp"><img width="100%" src="docs/images/art/divider-dark.webp" alt=""></picture>

## How often it is wrong

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/measured-light.webp"><img align="right" width="110" src="docs/images/art/measured-dark.webp" alt=""></picture>

| Version | Tried on | Failures it reported | False alarms |
|---|---|---|---|
| 0.1.0 | 20 projects drawn at random from package lists, on Windows | 124 in 7 projects | none |
| 0.5.0 | 10 projects that save files by renaming, on Windows: 7 Rust, 2 Go, 1 Python | 287 in all 10 | none |
| 0.5.0 | 31 Rust crates that replace files, under Wine | 564 in 21 crates | none |
| 0.5.0 | 16 other projects that save files by renaming, under Wine: 5 Python, 4 Go, 4 Node, 3 Rust | 552 in 8 projects | 148 in 2 projects |
| 0.6.0 | 14 more projects that save files by renaming, under Wine: 7 Python, 3 Go, 2 Node, 2 Rust | 186 in 10 projects | 11 in 3 projects |
| 0.6.1 | 16 more projects under Wine, 5 of which only delete files: 9 Python, 3 Go, 2 Node, 2 Rust | 84 in 10 projects | 30 in 4 projects |
| 0.6.2 | 14 more projects under Wine, 4 of which only delete files: 7 Python, 3 Go, 2 Node, 2 Rust | 162 in 8 projects | 21 in 2 projects |
| 0.6.3 | 16 more projects under Wine, 3 of which only delete files: 8 Python, 3 Go, 3 with Vitest, 2 Rust | 82 in 10 projects | 5 in 2 projects |
| 0.6.4 | 19 more projects under Wine, 4 of which only delete files: 5 Python, 4 with Jest, 4 with Vitest, 3 Go, 3 Rust | 275 in 13 projects | 9 in 1 project |
| 0.6.5 | 16 more projects under Wine, 2 of which only delete files: 7 with Jest, 3 Go, 2 Python, 2 with Vitest, 2 Rust | 278 in 11 projects | 2 in 1 project |
| 0.6.6 | 20 more projects under Wine, 9 of which only delete files: 6 Go, 5 Python, 4 with Jest, 4 with Vitest, 1 Rust | 228 in 11 projects | 41 in 4 projects |
| 0.6.7 | 20 more projects under Wine, 10 of which only delete files: 7 Python, 5 Rust, 3 Go, 3 with Jest, 2 with Vitest | 173 in 12 projects | 2 in 2 projects |
| 0.6.8 | 15 more projects under Wine, 2 of which only delete files: 8 Python with unittest, 7 with Jest | 448 in 11 projects | 23 in 4 projects |
| 0.6.10 | 8 more projects under Wine, all of which rename files: 3 Rust, 2 Go, 2 with Vitest, 1 with pytest | 288 in 8 projects | 13 in 2 projects |

Every failure in the table was compared with the source. The 148 false alarms had two causes: helpers in Go tests that delete files, and `unittest` cleaning up after a test. 0.6.0 reports none of them any more. In one of the 16 projects 0.5.0 misread the output of `unittest` and found nothing where 0.6.0 finds 44 failures.

In 7 of the 11 false alarms of 0.6.0 the project did fail, but the report named the wrong file or operation. From the same runs 0.6.1 reports 202 failures in 9 projects. Six of them still name the wrong file, all in one project.

Of the 30 false alarms of 0.6.1, 26 were cleanups of the tests, which pytest and `node --test` print in a way that 0.6.1 misread. In the other 4 the report named the wrong file or operation. 0.6.2 reports 58 failures in the same projects, all of them right.

In 19 of the 21 false alarms of 0.6.2 the project did fail, but the report named the wrong file. The other 2 were cleanups of the tests. From the same runs 0.6.3 reports 183 failures in 9 projects, and all of them fit the source.

The five false alarms of 0.6.3 were cleanups of the tests. From the same runs 0.6.4 reports 84 failures in 11 projects. All of them are failures of the project, but in one Rust project some name the file of another test.

The nine false alarms of 0.6.4 are of that kind too. 0.6.5 reports 326 failures in 15 of the same projects, and all of them fit the source, with the right file. Seven of them were found by running single tests again.

The two false alarms of 0.6.5 were a Rust test that closes its own temp folder. 0.6.6 reports 313 failures in 10 of the same projects, and all of them fit the source. Eighteen of them were found by running single tests again, which three projects needed new runs for.

In 39 of the 41 false alarms of 0.6.6 the project did fail, but the report named the wrong file. 38 of them are in one project, whose archive could not be renamed because the rename of its index had failed before. The other 2 were a cleanup and a file call of the tests. From the same runs 0.6.7 reports 251 failures in 12 projects, and all of them fit the source.

In the two false alarms of 0.6.7 the project did fail, but the report named the wrong file. From the same runs 0.6.8 reports 178 failures in 13 projects, and all of them fit the source. New runs of three of these projects, also under Wine, found 23 more hidden or lost failures.

Of the 23 false alarms of 0.6.8, 13 are in one project whose tests remove their folders with a function of the program. In the other 10 the project did fail, but the report named the wrong file. 0.6.9 reports 437 failures in 12 of the same projects. In 6 of them both files of a rename were held, and the report names the wrong one of the two. 0.6.10 names the right one, from the same runs. One of the projects had to run again for 0.6.9.

In the 13 false alarms of 0.6.10 the project did fail, but the report named the wrong file, and in 6 of them the wrong operation too. All 13 are in the two Go projects. From the same runs 0.6.11 names the right file in 12. The other one was a file of a test library, which 0.6.11 leaves alone. That project has not been run again.

In the second and third row and in those of 0.6.2 to 0.6.4 a build close to 0.5.0, 0.6.3, 0.6.4 or 0.6.5 made the runs, and the version in the table computed the result from their saved output. The 20 projects of the first row have not been run again.

Only the first row was drawn at random from all projects. The others were picked because they rename or delete files, so their numbers say nothing about projects in general. Wine also has no POSIX rename, and Rust programs fail there more often than on Windows. [PLAN.md](PLAN.md) has the details, and the false alarms of versions 0.2.0 to 0.4.0 that were found and fixed on the way.

## Before you trust it

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/limits-light.webp"><img align="right" width="110" src="docs/images/art/limits-dark.webp" alt=""></picture>

- It does not copy any particular antivirus. No vendor documents how long a scan keeps a file open, or in which mode. The tool uses 200 ms, and `--hold` changes it. A program that retries for less than that fails here.
- Tests often rewrite a file they created a moment earlier, so they meet a held file far more often than your users do.
- After three similar file names in quick succession the tool lets the next ones pass, so that a program that retries with new names can succeed. The report counts them as "let through".
- A program can be faster than the tool. The report counts files that were gone too soon as "missed".
- Windows can drop notices about files if very many change at once. The report says so. Hidden renames and deletes are not counted then, because the notice about them may be missing.
- When a program hides the error of a delete, the tool often finds out only if the test's output names the file that stayed. Otherwise the report lists such temp files without a test, except for Go, Cargo, pytest, `unittest`, Jest and Vitest. It never finds out about a hidden move into another folder. Such tests are listed under "Changed, cause not shown".
- pytest leaves what a program prints out of its JUnit XML. A program that only prints its error is found more often with `pytest -rA`, or with `-o junit_logging=all`. jest-junit and Node's own JUnit reporter leave it out too, and `includeConsoleOutput` of jest-junit does not help, because it does not say which test printed what.
- Node, Mocha and most JUnit XML files do not say which folder a test uses. A hidden rename is tied to such a test only if its error message contains the path. With Mocha, printing the path in the test is enough. For Cargo, `unittest`, Jest and Vitest the same is true if the test cannot run alone.
- If a helper in your tests renames or deletes files, a failure can land in the wrong list.
- Go and pytest put a number behind the name of a test to name its temp folder. If the tests have numbers in their names too, as in `TestSave/1` and `TestSave/12`, a folder can fit both. A hidden rename or delete is then not tied to a test.
- Failures can come and go between runs. In three projects a longer `--hold` hardly changed that.
- A held run can leave files in the project that a test could not delete, and they may stop the runner in the next run. The report then lists them. The tool never deletes files in your project.
- Tests run up to seven times, and those that run again alone up to ten times. Whatever they do outside their temp folder happens as often.
- `use` is told about most stopped calls, not all. A rename that follows the last of many small writes at once can slip through: in one test 6 of 200 did, and none of 200 after a change. Windows also refuses to tell about some files, 28 of 4,674 in a trial. The report counts those.
- If you stop the tool before it is done, `run` ends the tests with it and leaves the project alone, but its temp folder `rsheldfile-<number>` stays in `TEMP`. You can delete it.
- `use` leaves the files in the temp folder of the program alone, as Windows would, and the report says where they are. It removes that folder only if it is empty in the end.
- If thousands of tests fail while files are held, comparing the runs can take minutes.
- In a command with several parts, such as `"cd app && go test"`, cmd looks for each program in the current folder first, as it always does. Only the first word of the command is safe from a program of that name in the project.

The tool opens files for reading only, except for those that it saves with `--keep`. There it replaces files that an earlier run saved. It creates one temp folder and removes it at the end. With `use` that folder stays if the program is still running at the end or left files in it. On every other drive that it watches, it makes a small folder for a moment, to see if holding files works there. It runs your tests, and they can do whatever they like, so run a project that you do not trust in a virtual machine.

## Related work

[FileMeddler](https://github.com/hatton/FileMeddler) locks new files from a second console window. It is the closest older tool.

## License

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/art/license-light.webp"><img align="right" width="110" src="docs/images/art/license-dark.webp" alt=""></picture>

GPL-3.0-or-later. Changed copies must keep the [NOTICE](NOTICE) and must say that they were changed.
