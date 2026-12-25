# rsHeldFile

A Windows program writes a file and renames it a moment later. On most machines that works. On some, another program has already opened the new file: an antivirus, a search indexer, a backup tool. The rename fails with "Access is denied" or "The process cannot access the file because it is being used by another process", and the bug report says "happens sometimes, cannot reproduce".

rsHeldFile reproduces it. It runs your tests as usual, then runs them again while it opens every new file itself and keeps it open for 200 ms. Tests that fail only the second time are listed with the file, the operation and the error code.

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

It runs on Windows only. Anywhere else it says so and exits with code 2.

## Which calls break

Measured on Windows Server 2025 (build 26100) with NTFS, using the two kinds of holder the tool has:

| Your program does this to a held file | `shared` holder | `strict` holder |
|---|---|---|
| renames it | works | error 32 |
| renames another file onto it | error 5 | error 5 |
| renames the folder it is in | error 5 | error 5 |
| deletes it | works | error 32 |
| deletes it, then removes its folder | works | error 145 |
| closes a temp file that deletes itself, then makes it again | error 5 | not held |

The `shared` holder lets other programs rename and delete the file while it is open. The `strict` holder does not. Both run by default, and the report keeps them apart.

[`tests/matrix.cpp`](tests/matrix.cpp) measures these numbers, and the tests fail if the table is wrong. The last row is about files such as Python's `NamedTemporaryFile`: the name stays taken until the holder lets go.

The usual repair is to try the rename again for a short time when it fails with 5 or 32.

## Getting it

The release page has a zip for 64-bit Windows with one program in it. It needs no installation. The program is not signed, so Windows may warn you the first time.

To build it yourself you need CMake 3.20 and a C++20 compiler. There is nothing else to download.

```
cmake -S . -B build
cmake --build build --config Release
```

`rsheldfile check` tells you whether holding files works on the current drive. `rsheldfile --help` lists all options.

## In GitHub Actions

```yaml
jobs:
  held-files:
    runs-on: windows-latest
    steps:
      - uses: actions/checkout@v5
      - uses: Revengesuzuki/rsHeldFile@v0.3.0
        with:
          command: go test -v ./...
```

The action builds the tool from the version you name, which takes about half a minute, and puts the report in the job summary. The step fails with exit code 1 or 2 (see below). Add `continue-on-error: true` if you only want the report. `options` passes options such as `--hold 500` or `--junit results.xml`, and `working-directory` sets the folder.

## Telling it about your tests

Put the test command after `--`. The tool recognises the output of these runners:

| Runner | Command |
|---|---|
| Go | `go test -v` or `go test -json` |
| pytest | `pytest -rA` or `pytest -v` |
| Node and Mocha | `node --test --test-reporter=tap`, `mocha --reporter tap` |
| Cargo | `cargo test` |
| anything that writes JUnit XML | add `--junit results.xml` |

For any other command it compares only whether the whole command succeeded, and the report says `Results read as: command`.

Files are watched in the project folder and in a new temp folder that the tests get through `TEMP`. Files written elsewhere are not held unless you add their folder with `--watch`. `.git` and the caches and build folders of Go, pytest, Jest, Node and rustdoc are skipped, because the test runner writes those. `--skip <name>` leaves out more, for example `--skip "@test_*"` when a held helper file stops the whole test run. The report says how many files each `--skip` left out, or that it matched none. Files that existed before and are only written again are not held.

## What counts

A test must pass in every plain run and fail in every held run of one holder. It must also be tied to a held file in one of these ways:

- Its output shows error 5, 32, 33 or 145 for a file that was held in that run.
- Its output does not name the file, but a rename that always happens in the plain runs did not happen because a held file was in the way. The file must belong to this test: it is in the test's own temp folder, or the output gives its path or the path of a generated folder that no other test mentions. A Go, Rust or Python test that renames files in its own code does not count.
- It is a Rust test whose output shows error 32, 33 or 5 without a file name (see "Before you trust it").

Then one more plain run checks that the test still passes.

Everything else goes into its own list and does not change the exit code to 1:

- The test's own setup or cleanup deleted a held file.
- The test failed, but the output does not show why. If the output names a held file, or a log was not renamed as in the plain runs, the report says so as a place to look.
- The test failed in some of the held runs only.
- The test gave no result, for example because the process crashed before it.

| Exit code | Meaning |
|---|---|
| 0 | no failure was tied to a held file |
| 1 | at least one was |
| 2 | no full answer: nothing was held, tests did not finish, or the command did not run |

## How often it is wrong

### Version 0.1.0, 20 projects on Windows

In December 2026 version 0.1.0 ran on 20 open source projects: 8 in Go, 6 in Python, 3 in Rust and 3 in Node. They were drawn at random from public package lists about files, caches, configuration, databases and logging, without reading their code first. Only projects whose tests ran in under 30 seconds on Linux and wrote files were kept.

It reported 124 failures in 7 of the projects. All 124 were compared with the source, and none was a false alarm. They come from 9 calls that rename or delete a file, in the projects or in libraries they use.

In 5 projects some tests changed and version 0.1.0 could not say why. In one project the `strict` holder stopped the run before the first test, and the report said so.

These numbers belong to version 0.1.0 only. No later version has run on the 20 projects again.

### Versions 0.2.0 and 0.3.0, two newer rules under Wine

Version 0.2.0 added two rules that work without a file name in the output: one for renames whose error the program hides, one for Rust's error 5. To look for false alarms, both ran in December 2026 on 45 projects under Wine, on Linux. The projects were picked because they rename files, so they say nothing about projects in general, and Wine is not Windows: there a folder can be renamed while a file in it is held.

- Version 0.2.0 tied 38 failures to a hidden rename. For 31 of them it showed a rename that belonged to another test. In another project it counted 3 failures (error 32 in Rust) that came from a helper in the test file. Version 0.3.0 has stricter rules for both.
- With version 0.3.0 the saved output of the same runs gives 50 failures tied to a hidden rename, each to a file of the test itself, and the 3 false alarms are gone.
- All 17 failures with Rust's error 5 were right in both versions, but they come from a single project.

## Before you trust it

- It does not copy any particular antivirus. No vendor documents how long a scan keeps a file open, or in which mode.
- Tests often rewrite a file they created a moment earlier, so they meet a held file far more often than your users do.
- A program that retries for less than the hold time fails here. The report states the hold time, and `--hold` changes it.
- When a program tries again and again with new file names, the tool stops after three, so that a retry can succeed. The report counts these files as "let through".
- Rust's own errors do not name the file. Error 32 or 33 still counts if the test line that reported it calls the project and makes no file call of its own, and no helper in that test file renames or deletes files and passes the error on. Error 5 has many causes, so it counts only if the run also had a blocked rename for every test that shows it. If two tests show it and only one rename was blocked, both are listed under "Changed, cause not shown".
- When a program hides the error, the tool can still see a rename that did not happen, but only inside one folder. Windows reports a move into another folder as a new file, and a delete that failed looks like one that was never tried. Those tests stay under "Changed, cause not shown".
- A program can be faster than the tool. The report counts files that were gone before they could be opened as "missed".
- To tell test code from project code in Go and Rust, the tool reads the source line named in the output. If a helper in your tests deletes files, a failure can land in the wrong list.
- Tests run up to seven times. Whatever they do outside their temp folder happens seven times too.

The tool opens files for reading only. It creates one temp folder and removes it at the end.

## Related work

[FileMeddler](https://github.com/hatton/FileMeddler) locks new files from a second console window. It is the closest older tool.

## License

GPL-3.0-or-later. Changed copies must keep the [NOTICE](NOTICE) and must say that they were changed.
