# Disk Bridge test results

[Project overview](../../README.md) · [简体中文](README.md) · [Test archive](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0-52/DiskBridge-0.4.0-52-tests.zip) · [Comparison CSV](direct-comparison-20261219.csv) · [CPU and memory](resources.md)

**Read the build number first.** Builds 49, 51 and 52 open eligible volumes from the root. The physical SSD measurements below come from earlier builds limited to a test folder. All speeds are decimal MB/s. File sizes use binary MiB and GiB.

## Build 52

[Verification checklist](direct-52-verification-20261220.csv) · [When eject fails](../guide.en.md#when-eject-fails) · [Package sizes](resources.md)

On December 20, 2026, an Apple silicon Mac running macOS 26.5.1 passed 29 core and volume tests, 15 packaging checks and 174 offscreen UI cases. The UI count includes 72 menu panel, 54 settings and 48 setup renders across three languages and two appearances.

- A separate process kept a file open on a temporary HFS+ image. macOS refused a normal detach. The probe identified the holder in 47 ms before the attempt and 42 ms afterward. Closing the file removed the match and allowed a normal detach. These are two samples from one test.
- An isolated notification transport exercised permission denial, submission failure, delayed authorization, click routing, stale events and retries. A simulated NTFS worker covered busy files, interrupted verification and mixed partitions. The real Notification Center banner was not tested.
- A temporary NTFS image mounted over the private NFSv3 endpoint, unmounted and passed verification. macOS denied the command-line client permission to open that network volume. The live busy-file test through that mount is still open.
- Twenty-two checks exercised install, update from build 51 and removal in temporary directories with simulated system jobs. Rebuilding from source reproduced all 18 installed files. Gatekeeper rejected the unsigned packages.
- No fresh SSD timing, physical power loss, office app save, Windows round trip or second-Mac installation was performed for build 52. The comparison CSV contains earlier measurements.

## Build 51

[Verification checklist](direct-51-verification-20261220.csv) · [Simulation counters](direct-51-simulation-20261220.csv) · [Setup guide](../guide.en.md)

On December 20, 2026, an Apple silicon Mac running macOS 26.5.1 passed 29 automated core and volume tests, eight NTFS image configurations, 15 packaging tests and 156 offscreen UI cases across English and both Chinese scripts. Some tests cover the same operations.

- The installer, updater and remover passed 24 checks in temporary paths using simulated system services, receipts, ownership and login sessions. All 18 installed files matched across builds from source. Gatekeeper rejected the unsigned packages.
- Two images with the same volume label used 512-byte and 4,096-byte sectors. A test client edited DOCX text, an XLSX cell and a PDF annotation in place and by temporary-file replacement. All 12 saves passed independent byte and format checks after reopening.
- The volume worker matches the public build 49 binary byte for byte. Four simulated workloads produced the same counters as builds 48 and 49. We tested 64 GiB creation, overwrite, readback and interruption recovery for a single file and a 380-file project. A simulated partial commit left the last 16 MiB unchanged until retry. Keep independent backups.
- A temporary volume mounted, unmounted and passed verification. macOS denied the command-line client network-volume access, so saves and busy-file checks through that mount were skipped. This run did not cover physical SSD performance, physical power loss, Windows, real office apps or installation and login on a second Mac.

## Build 49

| Check | Result |
|---|---|
| Automated tests | 29 of 29 passed. Eight sector, cluster and content configurations also passed independent checks. These groups overlap. |
| Whole-volume operations | Two NTFS images with the same label used 512-byte and 4,096-byte logical sectors. Tests covered root creation, editing pre-existing files, replacing files across directories, deletion, reopening and isolation between volumes. |
| Faults and recovery | Simulated interruptions and retries included a 64 GiB file and a 380-file project. After the simulated partial commit, 65,520 MiB of new data and the previous last 16 MiB remained. The test retried the tail before verifying the entire file. |
| macOS integration | The private NFS mount, unmount and verification worked. macOS denied the test process access to the network volume, so that run skipped app-level saves and busy-file checks. |
| Packaging | All 13 installed files matched an independent rebuild. Three arm64 executables use system libraries. Gatekeeper rejected the installer without a distribution signature. |
| Still untested | A fresh download and installation on another Mac, physical SSD takeover and sustained transfer rates for this build, Windows round-trip editing and actual power loss. |

Build 49 retains six workers, 1 MiB blocks and up to 72 requests per batch. Builds 48 and 49 produced matching read, write and sync counts across four simulated workloads. Device timings and application responsiveness require separate measurements.

[Build 49 checklist, including skipped checks](direct-49-verification-20261219.csv) · [Simulated counters](direct-48-49-simulation-20261219.csv) · [Technical report in Chinese](../NTFS-DIRECT.md)

## 64 GiB sustained transfers

On December 19, 2026, we tested an M5 Mac with 16 GiB of memory running macOS 26.5.1. The external 512.1 GB SSD used USB 10 Gb/s, GPT and 512-byte logical sectors. Each build ran each workload once. Wall time includes opening the files, preparing data, performing I/O, synchronizing writes and closing files. Later readback and eject checks are timed separately.

| Build | Workload | New write | Read | Overwrite | Read after overwrite |
|---|---|---:|---:|---:|---:|
| [47](direct-47-20261219.csv) | Single file | 869.1 | 948.3 | 782.3 | 963.3 |
| 47 | 380 files | 522.6 | 940.0 | 704.9 | 943.3 |
| [44](direct-44-20261219.csv) | Single file | 719.2 | 966.8 | 716.5 | 967.0 |
| 44 | 380 files | 466.0 | 943.6 | 644.3 | 952.1 |
| [43](direct-43-20261219.csv) | Single file | 699.2 | 947.2 | 700.6 | 961.2 |
| 43 | 380 files | 472.2 | 935.0 | 628.3 | 953.8 |
| [42](direct-42-20261219.csv) | Single file | 752.7 | 959.6 | 740.6 | 962.1 |
| 42 | 380 files | 487.6 | 943.7 | 661.7 | 951.8 |

Both build 47 overwrites exceeded 700 MB/s and fell short of 800 MB/s. The project’s first segment included 353 files and averaged 293.2 MB/s. The remaining 15 segments averaged 777.7 MB/s together. Temperature, free space, SSD cache state and layout can affect a single run. There is no same-drive 64 GiB APFS measurement.

Build 47 also completed 98 temporary-file replacements, 282 partial project edits and one partial edit to a large file. After remounting with the native read-only driver, all 381 files matched their recorded sizes, file records and content digests. These were controlled file operations. Real editors and other operating systems still need their own tests.

[64 overwrite segments](direct-44-47-slices-20261219.csv) · [Segment chart with Chinese labels](direct-44-47-20261219.svg) · [Build 44 queue trials](direct-44-queue-20261219.csv) · [Build 47 queue trials](direct-47-queue-20261219.csv)

## Same-drive APFS comparison

Build 44 and native APFS used the same SSD in separate formatting passes. The table shows **NTFS / APFS** in MB/s. The 8 GiB single-file retest repeated APFS only. Both ratios use the same NTFS observation.

| Workload | First read | New write | Overwrite | NTFS overwrite relative to APFS |
|---|---:|---:|---:|---:|
| 8 GiB single file | 967.3 / 935.7 | 803.9 / 433.8 | 714.4 / 439.8 | 162.4% |
| 8 GiB single file, APFS retest | 967.3 / 929.5 | 803.9 / 902.2 | 714.4 / 902.5 | 79.2% |
| 16 GiB single file | 973.6 / 921.8 | 699.7 / 729.1 | 720.7 / 961.2 | 75.0% |
| 32 GiB single file | 969.2 / 911.9 | 719.9 / 933.6 | 717.4 / 940.1 | 76.3% |
| 8 GiB project | 793.2 / 910.6 | 138.6 / 792.4 | 390.3 / 738.6 | 52.8% |
| 16 GiB project | 884.8 / 923.5 | 235.1 / 813.7 | 497.4 / 855.2 | 58.2% |
| 32 GiB project | 929.4 / 911.2 | 353.6 / 847.0 | 598.2 / 831.2 | 72.0% |

[24 paired measurements](direct-44-apfs-20261219.csv) · [4 APFS retest measurements](direct-44-apfs-repeat-20261219.csv)

## Recalculate the figures

At the root of the repository or the extracted [build 52 test archive](https://github.com/CroissanTTs/DiskBridge/releases/download/v0.4.0-52/DiskBridge-0.4.0-52-tests.zip), run the following command with Python 3. It only reads local CSV files and needs no SSD or third-party modules.

```sh
python3 -B tools/check_direct_results.py
```

The script recomputes 152 application timings, 64 overwrite segments, 24 paired results, four APFS repeats, 14 summary rows, the selected queue and four matched simulations. It checks the published numbers. Original files, raw logs, device identifiers and private permissions are excluded from the archive. The archive includes [resource measurements](resources.md) for earlier builds and the build 51 package sizes.

[Earlier short-file tests](local-ntfs-20261219.csv) · [Historical measurements](../history.md) · [Full data index in Chinese](README.md)
