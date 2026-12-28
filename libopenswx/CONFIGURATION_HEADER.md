# Configuration header (`CMgrHdr`, `CMgrHdr2`)

`Contents/CMgrHdr2` (`Contents/CMgrHdr` in the oldest files) lists the
configurations of a part or assembly. It is an MFC archive: a
`dmConfigMgrHeader_c` object, a 16-bit count and one `dmConfigHeader_c` record
per configuration. The class names are stored in the stream.

## Fields

| Field | Type | Meaning | First found in | Last version without it |
|---|---|---|---:|---:|
| 1 | DWORD | not interpreted | 1950 | |
| 2 | string | configuration name | 1950 | |
| 3 | DWORD | `configId`, the N of the `Config-N` streams | 1950 | |
| 4 | DWORD | not interpreted | 1950 | none available |
| 5 | string | not interpreted | 2200 | 1950 |
| 6 | DWORD | `configId` of the parent, `0xFFFFFFFF` if independent | 2200 | 1950 |
| 7 | DWORD | not interpreted | 2200 | 1950 |
| 8, 9 | string | not interpreted | 2800 | 2500 |
| 10 | DWORD | not interpreted | 4100 | 3800 |
| 11 | DWORD | not interpreted | 12000 | 10000 |
| 12, 13 | DWORD | not interpreted | 13000 | 12000 |

The reader expects a field from the version in which it was first found.

## Evidence

The layout was checked with 3,996 different streams of saved files, in the
versions 1950, 2200, 2500, 2800, 3100, 3400, 3800, 4100, 4400, 4700, 5000, 6000,
7000, 8000, 9000, 10000, 12000, 13000, 14000, 15000, 16000 and 18000. No customer
file is part of the repository; the unit tests build their streams.

- With several configurations, a wrong number of fields misses the class tag of
  the next record. This settles all versions but 1950, 2500, 3400 and 4100.
- For these four only streams with one configuration were available. There the
  fields must end where the stream ends or where a trailer begins. From 4100 to
  10000 the trailer is one DWORD that reads as a plausible Unix time of saving.
- Every stored parent is the `configId` of another record of the same stream.

Limits:

- For 1950, field 4 could also be a trailer. This makes no difference to the
  result, because these streams have one configuration.
- No files were available of version 11000 (SolidWorks 2018). The reader assumes
  the layout of 10000. If that is wrong, configurations after the first can be
  missing or wrong.
- No files were available before 1950. The reader uses only fields 1 to 3 there.

## Origin

Earlier revisions took the version limits, and notes on the memory layout of the
objects, from a disassembly of `swdocumentmgr.dll`. On 2026-12-28 the limits were
replaced by the versions above, which follow from saved files alone. This was not
an independent rewrite: the earlier code was known, and the order of the fields
was confirmed with files, not found anew. The earlier revisions remain in the
version history.
