# Task 8 firmware images

All images are host-side builds for `HIHOPE-HH-SLHSP104` (`hihope/slhsp104`, `artery/at32f4xx`, LiteOS-M).
Six variants were built and passed 126 static checks. The user subsequently ran
`task8_msgq.bin`: send/receive and queue deletion completed successfully, followed
by `[ERR][IdleCore000]OsMemFree check error!` during cleanup. That cleanup issue
remains open. Other variants' runtime observations are recorded separately in
`../../../openspec/WORK_STATUS.md`.

| Variant | Demo | BIN bytes | BIN SHA-256 |
| --- | --- | ---: | --- |
| `task8_delay` | delay | 148564 | `b3529302ba7b7e5beee723d8f4063aa36d769c65b507b485e611cc5331bf3bbb` |
| `task8_thread` | thread | 151188 | `f2c5c872ce11c2cd87345a771a8c51fa6c6a297358b1196fe763672516d45425` |
| `task8_mutex` | mutex | 149836 | `857b35391a95a3089abe211d12fd3c720e6f1effc85fc3d4269a31d54ee532f7` |
| `task8_msgq` | msgq | 150372 | `e6069e5bd6b71bb810b66a1cc709d63b0e6c63f6d12e4461c9b372f65ba90d95` |
| `task8_semaphore` | semaphore | 150892 | `33d459bc701b6575d16e8c758033150dfaf538c716819e75c0fa1fa7e2442c53` |
| `task8_chassis` | chassis | 152908 | `1a218e37cb91e92debc69a9036bd717b9f7797ae5088196a7207d2f7efe2b97c` |

`manifest.json` and `SHA256SUMS` in this directory cover the shipped BIN, ELF and
HEX files using relative paths. ELF files retain symbols for review; HEX files
contain the image in Intel HEX form. Run `sha256sum -c SHA256SUMS` from this
directory, or `python tools/firmware_manifest.py --check` from the repository root.

Serial console: USART1, PA9 TX / PA10 (left as input, receiver disabled), 115200 8N1, no flow control. See `../SERIAL_EXPECTED.md`.
