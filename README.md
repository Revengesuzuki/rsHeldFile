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

The `shared` holder lets other programs rename and delete the file while it is open. The `strict` holder does not. Both run by default, and the report keeps them apart.

The usual repair is to try the rename again for a short time when it fails with 5 or 32.

## Building it

You need CMake 3.20 and a C++20 compiler. There is nothing else to download.

```
cmake -S . -B build
cmake --build build --config Release
```

`rsheldfile check` tells you whether holding files works on the current drive. `rsheldfile --help` lists all options.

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

Files are watched in the project folder and in a new temp folder that the tests get through `TEMP`. Files written elsewhere are not held. `.git`, `__pycache__`, `.pytest_cache` and Go's build folders are skipped.

## What counts

A test must pass in every plain run and fail in every held run of one holder. Its output must also show error 5, 32, 33 or 145 for a file that was held in that run. Then one more plain run checks that the test still passes.

Everything else goes into its own list and does not change the exit code to 1:

- The test's own setup or cleanup deleted a held file.
- The test failed, but the output does not show why.
- The test failed in some of the held runs only.
- The test gave no result, for example because the process crashed before it.

| Exit code | Meaning |
|---|---|
| 0 | no failure was tied to a held file |
| 1 | at least one was |
| 2 | no full answer: nothing was held, tests did not finish, or the command did not run |

## Before you trust it

- It does not copy any particular antivirus. No vendor documents how long a scan keeps a file open, or in which mode.
- Tests often rewrite a file they created a moment earlier, so they meet a held file far more often than your users do.
- A program that retries for less than the hold time fails here. The report states the hold time, and `--hold` changes it.
- When a program tries again and again with new file names, the tool stops after three, so that a retry can succeed. The report counts these files as "let through".
- Some errors do not name the file, for example a plain `std::io::Error` in Rust. Those tests are listed under "Changed, cause not shown".
- A program can be faster than the tool. The report counts files that were gone before they could be opened as "missed".
- To tell test code from project code in Go and Rust, the tool reads the source line named in the output. If a helper in your tests deletes files, a failure can land in the wrong list.
- Tests run up to seven times. Whatever they do outside their temp folder happens seven times too.

The tool opens files for reading only. It creates one temp folder and removes it at the end.

## Related work

[FileMeddler](https://github.com/hatton/FileMeddler) locks new files from a second console window. It is the closest older tool.

## License

GPL-3.0-or-later. Changed copies must keep the [NOTICE](NOTICE) and must say that they were changed.
