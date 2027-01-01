# openswx

A cross-platform toolkit for reading SolidWorks® files (`.SLDPRT`, `.SLDASM`, `.SLDDRW`) without a SolidWorks installation, COM, or any Windows-only dependency.

---

## Overview

The repository contains five components:

```
openswx/
├── libopenparasolid/  C++20 library + binary Parasolid inspector
├── libopenswx/   Pure C++20 library — parses SolidWorks files
├── libopenswstep/ C++20 library — exact STEP export using libopenswx/libopenparasolid/libopenswfeat
├── libopenbom/   Pure C++20 library — builds hierarchical BOMs (built on libopenswx)
├── libopenswfeat/ C++20 library — reads the feature tree of parts and the patterns, cuts and holes of assemblies (built on libopenswx)
└── asmbox/       HTTP server + CLI tool — built on top of both libraries
```

### libopenparasolid

An independent MIT-licensed C++20 library for extracted binary Parasolid streams.
It reads common/internal headers, schema metadata, fixed-layout record candidates,
stream-local reference candidates and uninterpreted byte ranges. The
`parasolid_inspect` CLI writes JSON. Its `--nodes` mode consumes sequential
records using embedded schema edits and a reviewed administration, attribute, topology
and analytic, spline and procedural geometry subset or an explicit matching
catalog. Candidate
scanning remains an inspection aid;
bounded topology traversal, explicit-plan delta application and exact boundary
binding are available through the library API.
`--geometry` builds an owned reference graph and typed analytic/NURBS objects
for complete partition/transmit streams, with explicit unresolved-reference and
unsupported-geometry diagnostics. See the
[model builder](libopenparasolid/MODEL.md) and
[library documentation](libopenparasolid/README.md) for the API and supported scope.

### libopenswx

A C++20 static library that reads the metadata and the Parasolid bodies of SolidWorks files:

| Format | Versions | Detection |
|--------|----------|-----------|
| Modern chunk format | SW 2015 and later | byte scan for `14 00 06 00 08 00` marker |
| OLE2 Compound Document | SW 2014 and earlier | magic `D0 CF 11 E0 A1 B1 1A E1` |

Extracted data per document:

- **Document type** (part / assembly / drawing)
- **Model version** number
- **Global custom properties** (`docProps/custom.xml`, or OLE property sets in legacy files)
- **Display unit, bitmap previews, assembly bounding boxes and virtual components**
- **Typed custom properties** per file, configuration and cut-list item: value type, stored text and formula (`typed_properties`)
- **Document preview** PNG thumbnail
- Per **configuration**: name, custom properties, mass properties (CoG, volume, surface area, mass, inertia tensor), preview PNG, cut-list items (weldments), assembly component references
- **Mates** of assemblies per configuration: type, components, suppression, alignment and dimension
- Per **drawing sheet**: name, preview PNG, view references
- **Dimensions** of drawings: the model edges and faces that they refer to

### libopenswstep

An MIT-licensed C++20 static library that writes STEP AP214 or AP242 files using
`libopenswx` extraction and `libopenparasolid` decoding, topology and geometry
binding. The supported subset covers analytic wire bodies, point-only
acorns, planar polygon sheets with holes and closed planar solids with through
holes. Planar sheets also support exact circle/ellipse disks and circular faces
with round holes. Full cylindrical bands, solid cylinders and tubes retain
analytic surfaces and shared circular boundaries. Complete conical frustums and
conical tubes also retain their analytic surfaces. Source units, payload
selection and body identity are
explicit. Unsupported geometry returns a typed
error; it is never silently omitted or tessellated. Complete parts and
assemblies are exported with their product structure by `ExportModel` and the
command-line tool `swx2step`, which list every missing component. See the
[API, supported scope and validation](libopenswstep/README.md).

### libopenbom

A C++20 static library that builds hierarchical, recursive Bills of Materials from SolidWorks files. It resolves Windows component paths to host-filesystem paths, aggregates identical instances, and serialises the result to JSON.

Key types:

| Type | Description |
|------|-------------|
| `BomTransformer` | Entry point — call `Build(path)` to produce a `Bom` |
| `BomTransformerConfig` | Controls configuration selection, filtering, recursion depth, path resolution |
| `PathResolverConfig` | Maps Windows paths to host paths via prefix substitutions and directory search |
| `BomItem` | One row in the BOM tree (name, quantity, properties, children) |
| `Bom` | Root `BomItem` plus accumulated warnings |
| `JsonWriter` | Serialises a `Bom` to JSON string or file |

### libopenswfeat

A C++20 static library that reads the feature tree of parts: name, class, order,
rollback and the suppression in each configuration, and also dimensions, end
conditions, plane sketches and cosmetic threads. `ReadFeatureTree` and the
command-line tool `swx_features` leave open what a file does not show
unambiguously. See the [scope and the stored data](libopenswfeat/README.md).

### asmbox

A Linux HTTP server that lets you upload a ZIP archive of SolidWorks files and browse the extracted metadata, BOM trees, and custom properties in a web UI.  It also ships `swx_dump`, a command-line tool that prints a JSON representation of any single SolidWorks file.

---

## Quick Start with Docker or Podman

If you want to try `asmbox` quickly, the container image is the fastest path.

Build the image locally:

```bash
docker build -t openswx:latest .
```

or:

```bash
podman build -t openswx:latest .
```

Start the web server with persistent data and a bootstrap admin account:

```bash
docker run --rm \
  -p 8087:8087 \
  -v openswx-data:/data \
  -e ASMBOX_ADMIN_USER=admin \
  -e ASMBOX_ADMIN_PASSWORD='change-me-now' \
  openswx:latest
```

With Podman:

```bash
podman run --rm \
  -p 8087:8087 \
  -v openswx-data:/data \
  -e ASMBOX_ADMIN_USER=admin \
  -e ASMBOX_ADMIN_PASSWORD='change-me-now' \
  openswx:latest
```

Open `http://localhost:8087`, sign in as `admin`, and create additional users from the admin area.

Run `swx_dump` directly through `--entrypoint`:

```bash
docker run --rm \
  --entrypoint swx_dump \
  -v "$PWD:/files:ro" \
  openswx:latest \
  /files/example.SLDPRT
```

Besides the plain property maps, the JSON output lists `typed_properties` for the
file, each configuration and each cut-list item. Entries contain `name`, `type`,
`stored_type`, `value`, `raw_value` and, for linked properties, `expression`.

Inspect or extract every decoded stream in a modern SolidWorks container:

```bash
swx_dump --list-streams /files/example.SLDDRW
swx_dump --dump-streams /tmp/swx-streams /files/example.SLDDRW
swx_dump --dump-unknown /tmp/swx-unknown /files/example.SLDDRW
```

The inspection output includes marker offsets, type IDs, compressed and decoded
sizes, CRC validation, duplicate names, cache cells, tail-directory entries,
unknown marker candidates, and exact unclaimed byte ranges. For legacy OLE2
files, only the streams are listed. Drawing SVG export and `--dump-unknown`
support the modern block format only.

The modern parser checks each inline stream's decoded size and CRC before
accepting it. Invalid candidates are skipped and reported by container inspection.

Inspect configuration/partition identities without assuming a current model:

```bash
swx_dump --resolve-saved-geometry "Standard" /files/example.SLDPRT
# Equivalent default; the explicit CLI option takes precedence:
SWX_DUMP_RESOLVE_SAVED_GEOMETRY=Standard swx_dump /files/example.SLDPRT
```

The report separates configuration and partition identity from saved-state and
final-body membership. It records selector evidence, source offsets, cache flags
and per-payload BODY candidates, including sheet bodies. `state_evidence`
compares WORLD/current-PMARK identifiers and validates a bounded structural
history path. `body_source` tells where the bodies are stored: in the partition,
in imported features or in the body stream of old files. Matching identifiers do not by themselves require delta replay and do not
certify final body membership. Automatic delta
reconstruction and final/helper-body classification remain unsupported or
unresolved. Exit zero means the report was produced, not that the model is
current or complete. See the [API and selection contract](libopenswx/SAVED_GEOMETRY.md).

Extract embedded binary Parasolid from a part, assembly or drawing:

```bash
swx_dump --extract-parasolid /tmp/part-parasolid /files/example.SLDPRT
swx_dump --extract-parasolid /tmp/assembly-parasolid /files/example.SLDASM
swx_dump --extract-parasolid /tmp/drawing-parasolid /files/example.SLDDRW
```

Use a new or empty output directory. The command searches all active decoded
streams, including configuration partitions, resolved features, drawing
definitions and `SectionBodies`. Historical duplicate chunks are excluded.
It writes separate files under `partitions/`, `deltas/`, `ghost-partitions/`,
`section-bodies/` and `embedded/` as applicable. Binary transmit and partition
payloads use `.x_b`; deltas and payloads with unknown headers use `.bin`.
This extracts existing binary data; it does not generate text `.x_t` files.

`manifest.json` and stdout contain the same JSON report: source stream,
container marker offset, wrapper offset within the decoded stream, compressed
and uncompressed sizes, configuration index/name when available, payload kind,
Parasolid description/schema and decoding issues. Configuration names come from
document metadata; an unavailable name or index is `null`. These legacy fields
are stream-slot lookups, not a cross-family configuration/state certificate;
use `--resolve-saved-geometry` for evidence and independent status fields.

Length-prefixed sections can contain several compressed frames. The exporter
concatenates every frame into one complete payload and rejects the section if
any frame is invalid. `frame_count` and `frames` record each frame's source
header offset and sizes. The payload's compressed/uncompressed sizes are sums
over all frames; `section_offset` identifies the section length field and
`stored_size` includes framing and trailing zero padding. Standalone wrappers
have a `null` section offset. Header parsing accepts variable padding between
the description and the length-prefixed schema token.

Wrapper sizes, zlib checksums and the binary signature are checked. Damaged
blocks are reported without hiding later valid blocks; recoverable payloads
and the manifest are retained, but the command exits with status 1 when issues
occur. No matches produce an empty manifest and status 0. An assembly may
reference external parts without embedding their geometry; this command does
not traverse those references.

The compression marker is also used for non-Parasolid data. Valid unrelated
blocks are skipped and counted as `non_parasolid_block_count`. An unreadable
wrapper is reported even when its content type cannot be determined; a decoding
issue in a third-party stream does not prove that model geometry is damaged.

Extraction does not establish whether a payload is independently readable by
a Parasolid kernel. Delta records require a base; the manifest identifies a
preceding partition in the same stream as a **candidate**, without resolving
dependencies or applying deltas. Ghost partitions remain explicitly separate.
The library exposes the same extraction and diagnostics through
`ExtractParasolidStreams(const ContainerInspection&)` in `openswx/container.h`.

Inspect an extracted binary Parasolid file:

```bash
./build/libopenparasolid/parasolid_inspect --summary /tmp/part-parasolid/partitions/payload-1-offset-4.x_b
./build/libopenparasolid/parasolid_inspect /tmp/part-parasolid/partitions/payload-1-offset-4.x_b > /tmp/inspection.json
./build/libopenparasolid/parasolid_inspect --nodes --summary /tmp/part-parasolid/partitions/payload-1-offset-4.x_b
```

The full report includes record candidates, reference status and uninterpreted
ranges with offsets and byte previews. `--max-records N` bounds the scan. Exit 2
indicates a limited or unsupported candidate scan; exit 0 does not establish
complete topology or a valid saved model. `--nodes` instead reads sequential
schema-defined nodes, reports exact ranges and stops at unknown base types.
Supply `--schema-catalog FILE.json` for additional definitions; without one,
a reviewed 13006 subset is built in. Delta reports include the validated
partition/current-mark pair, bounded reference maps or historical-mark packets,
and supported status-framed node occurrences with their pointer statuses.
Repeated delta indices retain occurrence order. In node mode, `--max-records`,
`--max-fields`, `--max-values` and `--max-delta-entries` set independent resource
bounds; JSON reports the active limits. The built-in catalog includes helical
curve and surface forms. Change application remains unsupported. See the
[inspector documentation](libopenparasolid/README.md).

Export the line and text entities stored in a drawing's XML tables stream:

```bash
swx_dump --export-tables-svg /tmp/tables.svg /files/example.SLDDRW
swx_dump --export-tables-svg /tmp/tables.svg --sheet Sheet1 /files/example.SLDDRW
```

Export the confirmed straight-edge cache of one drawing view from `Contents/VBLists`:

```bash
swx_dump --export-view-svg /tmp/view.svg --view "Drawing View1" /files/example.SLDDRW
```

The reader associates each `uiViewBucket_c` with its stored UTF-16 view reference and projects
confirmed 3D edge endpoint records into the view plane. This diagnostic SVG is auto-cropped.

Compose the first drawing sheet, or select one explicitly, using the view matrices, scales,
placements and clipping rectangles recovered from `Contents/Definition`:

```bash
swx_dump --export-sheet-svg /tmp/sheet.svg /files/example.SLDDRW
swx_dump --export-sheet-svg /tmp/sheet.svg --sheet Sheet1 /files/example.SLDDRW
```

The composed SVG uses the detected physical paper size, view transformations,
scales and clipping, and merges matching entities from `swXmlContents/Tables`.
Supported cached layouts include edge polylines, circular arcs, line patterns
and print widths, text, linear dimensions, BOM balloons, weldment-table lines
and text, sheet-format lines and notes, and sketch bitmaps. Cached face meshes
support shaded views and hidden-line classification. Coverage depends on the
stored record layout; this is not a complete SolidWorks drawing renderer.

The edges, hatch and shaded image of each view are in `<g>` elements with these
attributes, which do not change how the sheet looks:

| Attribute | Contents |
| --- | --- |
| `data-swx-view` | Name of the view as stored in `Contents/Definition`. A section view can have the name of its cut model, such as `part-SectionAssembly-1` |
| `data-swx-doc` | File name of the model, without its folder. Absent if it is not certain, for example for many detail views |
| `data-swx-matrix` | Nine numbers `m0` to `m8` |
| `data-swx-scale` | Scale `s` of the view |
| `data-swx-translation` | Two numbers `tx` and `ty` in metres |

A point of the model in metres is at
`x = 1000 (s (m0 px + m3 py + m6 pz) + tx)` and
`y = -1000 (s (m1 px + m4 py + m7 pz) + ty)` in the SVG. A view can have several
groups, because the order of the elements decides what is on top, and each piece of a
broken view has its own translation. Dimensions and other annotations are not in these
groups.

Document JSON includes drawing replacement and header reference paths, sheet
preview PNGs when present, and `derived_from_index` for configurations whose
parent is stored in `Contents/CMgrHdr2` (see its
[layout](libopenswx/CONFIGURATION_HEADER.md)). Component placement transforms remain
available in each configuration's component records. Localized drawing sheet
types `Sheet`, `Blatt`, and `List` (English, German, Czech/Slovak) are accepted.

Export SolidWorks' stored full-sheet preview or inspect the binary geometry carriers:

```bash
swx_dump --export-sheet-preview-png /tmp/sheet.png --sheet Sheet1 /files/example.SLDDRW
swx_dump --probe-drawing-geometry /files/example.SLDDRW
```

The geometry probe reports class declarations, sketch-marker families, structurally
recognised coordinate-pair candidates, and their bounds for `Definition`, `DisplayLists`,
and `VBLists`. Candidate coordinates are diagnostics, not rendered entities, until their
view ownership and view-to-sheet transform have been confirmed.

Scan a local CAD archive without uploading files:

```bash
./build/asmbox/swx_scan /path/to/archive
```

or through the container:

```bash
docker run --rm \
  --entrypoint swx_scan \
  -v "$PWD:/files:ro" \
  openswx:latest \
  /files
```

`swx_scan` reads `.SLDPRT`, `.SLDASM`, and `.SLDDRW` files locally, prints only aggregate compatibility statistics, and never uploads CAD content anywhere by itself.

The same container patterns work with `podman`. The image runs as a non-root user, exposes port `8087`, stores persistent state in `/data`, and includes `asmbox`, `swx_dump`, `swx_scan`, and `parasolid_inspect`.

## Help Us Test openswx

Real-world SolidWorks files from different versions, configurations, and modelling workflows are the fastest way to improve parser compatibility.

If you want to help:

- Run `swx_scan` on representative archives and share the anonymized output or JSON report.
- Mention the SolidWorks version, document type, and whether the file parsed successfully.
- Only share real CAD files intentionally; proprietary or confidential models should stay local unless you explicitly want to disclose them.

## Contributing

Pull requests are welcome.

**Code derived from disassembly or decompilation is not accepted.** This also
applies to constants, data structures and documentation obtained that way, and to
code ported from projects that used it. Suitable sources are saved files, public
documentation, and the documented APIs and their output.

Please state in the pull request how you found out new details of a file format,
for example which SolidWorks versions you compared. Do not add customer files or
other confidential models; tests use synthetic data only.

An early part of openswx did not meet this rule. Its replacement is described in
[Configuration header](libopenswx/CONFIGURATION_HEADER.md#origin).

---

## Prerequisites

| Package | Minimum version | Purpose |
|---------|----------------|---------|
| CMake | 3.20 | Build system |
| GCC or Clang | C++20 capable (GCC 12+) | Compiler |
| zlib (`libz-dev`) | any | Raw-deflate decompression in libopenswx |
| pugixml (`libpugixml-dev`) | 1.11+ | XML parsing in libopenswx |
| nlohmann/json (`nlohmann-json3-dev`) | 3.x | JSON serialization in tools and libopenbom |
| OpenSSL (`libssl-dev`) | 3.x | Password hashing and session token support in asmbox |
| SQLite3 (`libsqlite3-dev`) | 3.x | Result caching and BOM persistence in asmbox |
| libzip (`libzip-dev`) | 1.x | ZIP upload handling in asmbox |

The following are fetched automatically by CMake's `FetchContent` during configuration:

- **Crow** v1.3.3 — HTTP server framework
- **plog** v1.1.10 — Logging
- **googletest** v1.15.2 — Unit tests

On Debian/Ubuntu, install the system packages with:

```bash
sudo apt install cmake build-essential \
    libz-dev libssl-dev libpugixml-dev nlohmann-json3-dev \
    libsqlite3-dev libzip-dev
```

---

## Building

```bash
cd openswx

# Configure (downloads Crow, plog, googletest automatically)
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release

# Build everything
cmake --build build -j$(nproc)
```

Build outputs include these tools (paths are relative to `build/`):

| Binary | Description |
|--------|-------------|
| `asmbox/asmbox` | HTTP server (default port 8087) |
| `asmbox/swx_dump` | CLI tool — prints JSON to stdout |
| `libopenparasolid/parasolid_inspect` | Inspects extracted binary Parasolid streams |
| `asmbox/swx_scan` | CLI tool — scans directories and writes anonymized aggregate reports |

Run the tests:

```bash
ctest --test-dir build --output-on-failure
```

---

## Tutorial

### 1. Inspect a single file with `swx_dump`

```bash
./build/asmbox/swx_dump /path/to/part.SLDPRT | python3 -m json.tool
```

Example output (truncated):

```json
{
  "doc_type": 1,
  "version": 17000,
  "global_properties": {
    "Desc1": "Winkelstecker",
    "Material": "Messing"
  },
  "configurations": [
    {
      "name": "Standard",
      "properties": { "Configuration": "Standard" },
      "mass_properties": {
        "mass": 0.0251,
        "volume": 2.5e-06,
        "surface_area": 0.00654,
        "center_of_gravity": { "x": -0.003, "y": 0.0, "z": 0.013 }
      }
    }
  ]
}
```

`doc_type` values: `1` = part, `2` = assembly, `3` = drawing.
All mass/geometry values are in SI units (kg, m, m², m³).

`swx_dump --mates assembly.SLDASM` lists the mates of every configuration:

```json
{
  "id": 41,
  "name": "Distance1",
  "type": "distance",
  "class": "moMateDistanceDim_c",
  "components": [["block-1"], ["bracket-1", "pin-2"]],
  "references": [
    {"component": ["block-1"], "kind": "face",
     "faces": [[{"class": "moEndFaceSurfIdRep_c", "feature": 32, "numbers": [1, 0]}]]},
    {"component": ["bracket-1", "pin-2"], "kind": "plane", "feature": 2, "name": "Front Plane"}
  ],
  "suppressed": false,
  "alignment": "aligned",
  "value": 0.025
}
```

Distances are in metres and angles in radians. Details that are not stored at a
known place are left out, and the type is `unknown` if the file does not show it
unambiguously (about 4 % of the mates in 676 sample lists). Limit mates also have
a `minimum` and a `maximum`. The options of width, slot and path mates are not read.

`references` has the sides of the mate. The `kind` of a side is `face`, `edge`, `vertex`,
`plane`, `axis`, `point`, `coordinate_system`, `sketch`, `origin` or `unknown`. A side
refers to a `feature` of its part, such as a plane or an axis, or to `faces`: one for a
face, one or several for an edge or a vertex. Each face has the features that made it, the
last one first, with their numbers in the part. `openswfeat::IsMatedFace` finds the face in
the body of the part. A side that belongs to the assembly itself has an empty `component`.
A side without `faces` and `feature` refers to the whole component, or the reference is not
known. Which point or curve of a sketch is mated is not read.

`unknown_references` is the number of sides that are missing, if there are any, in 145 of
7,972 mates of 332 sample assemblies. The file has no name for the component of such a
side, and no other mate tells it. The kinds were compared with the API of SolidWorks 2025
for 49 mates of synthetic assemblies.

Component names and sides are stored from model version 12000 on. Files of version
4400 and earlier and configurations that were never active have no list of mates.

`swx_dump --dimension-references drawing.SLDDRW` lists the faces, edges, vertices
and silhouettes of the model that the dimensions of a drawing are attached to:

```json
{
  "name": "RD1",
  "view": "Drawing View1",
  "value": 0.025,
  "complete": true,
  "edges": [
    {
      "faces": [
        {
          "steps": [
            {
              "class": "moFromSktEntSurfIdRep_c",
              "feature": 31,
              "time_stamp": 1700000000,
              "numbers": [1]
            }
          ],
          "document_number": 812
        },
        {"steps": [{"feature": 45, "time_stamp": 1700000100, "numbers": [2, 0]}],
         "document_number": 812}
      ],
      "end_faces": []
    }
  ]
}
```

An edge is described by the two faces beside it and the faces at its ends, and a
face by the features that made it. The same steps are stored with the face in the
part, see `ModelNode::face_ids` in `libopenparasolid`, and `openswx::IsSameFace()`
compares them. Faces with `section_cut` are the cut of a section view and do not
exist in the part. The class is left out if the file does not show it
unambiguously, and `complete` is false if some references could not be read.

Three further lists are only there if they are not empty. `faces` have the `face` itself
and, for each of its `loops`, the faces beside it in their order. They tell the pieces
of a split face apart. `vertices` have the `faces`
that meet at the vertex. `silhouettes` are outlines of a curved `face`, such as the
side of a shaft, with their `end_faces`. The faces were compared with the bodies of the
parts for 260 drawings, as far as they were found there: they meet in 250 of 253
vertices, and all 121 silhouettes are on a cylinder, cone or torus.

Ordinate dimensions and some others are stored in a sketch of the drawing, which has
copies of the edges. They are marked with `in_sketch`. Some of their ends are not
geometry of a body: `sketch_geometry` has the names of points and curves in sketches of
the model, such as `"Line1@Sketch1"`, and `drawn_ends` is the number of points and
curves that only exist in the drawing. Dimensions in sketches that do not refer to the
model at all are left out. `complete` is false for centre lines and the like, whose
references are not read. For 332 such dimensions between two edges, the distance of the
edges was compared with the bodies of the parts, and it is the value of the dimension in
324 of them. Most of the others measure at an angle to the axes of the part.

Drawings before model version 10000 are an error.

`swx_dump --drawing-annotations drawing.SLDDRW` lists what the annotations of a
drawing say, independent of how they are drawn. Setting
`SWX_DUMP_DRAWING_ANNOTATIONS=1` does the same for calls without another option.

```json
{
  "type": "dimension",
  "number": 1572,
  "name": "RD1",
  "view": "Drawing View1",
  "text": " <MOD-DIAM>20 H7 ",
  "values": [
    {
      "quantity": "diameter",
      "value": 0.02,
      "tolerance": {"type": "fit", "hole_fit": "H7", "lower": 0.0, "upper": 0.0}
    }
  ],
  "link": "linked",
  "edges": [],
  "silhouettes": [
    {
      "face": {"steps": [{"feature": 31, "time_stamp": 1700000000, "numbers": [1]}],
               "document_number": 812},
      "end_faces": []
    }
  ],
  "complete": true
}
```

The other types are `geometric tolerance`, `datum` and `surface finish`. Values are
in metres or radians, and `faces`, `edges`, `vertices`, `silhouettes`, `sketch_geometry`,
`drawn_ends`, `in_sketch` and `complete` are those of `--dimension-references`. `link`
tells why an annotation has none: it has no number, its number is missing or ambiguous
in the drawing, several sketches could have the dimension, or its references are not
read. A symbol that stands free on the sheet is `not attached`. One that is attached to
a dimension has this as `dimension`, with its `name`, `value` and references. Most other
symbols refer to an edge, and the drawing does not say which of its two faces is meant.

SolidWorks stores this only in some drawings, 713 of 2,400 sample drawings; `stored`
is false for the others. In 521 sample drawings with it, 10,244 of 12,955 dimensions are
linked. `unreadable` is the number of records that are not understood, and a geometric
tolerance whose symbol is not known has the characteristic `unknown`. The texts of a
surface finish symbol have the names of their fields in SolidWorks. Drawings often
have the roughness in another field, such as `sampling_length`.

---

### 2. Run the asmbox web server

```bash
./build/asmbox/asmbox
```

The server starts at `http://0.0.0.0:8087`.

Open `http://localhost:8087` in a browser to reach the login screen.

`asmbox` is now a multi-user system. Self-service registration is disabled.
The first account must be bootstrapped as an admin, and additional accounts can
then be created, edited, deactivated, or deleted by an admin user.

To bootstrap an admin account on server start, set both
`ASMBOX_ADMIN_USER` and `ASMBOX_ADMIN_PASSWORD`. If the named user already
exists, `asmbox` promotes that user to admin and keeps the existing password.

```bash
ASMBOX_ADMIN_USER=admin \
ASMBOX_ADMIN_PASSWORD='change-me-now' \
  ./build/asmbox/asmbox
```

You can also create or promote an admin explicitly via CLI:

```bash
./build/asmbox/asmbox create-admin admin --password 'change-me-now'
```

If `--password` is omitted, `asmbox` reads the password from
`ASMBOX_ADMIN_PASSWORD` or prompts on stdin.

After signing in, workspaces, profiles, and account data are private to the
signed-in user and remain available across server restarts as long as
`ASMBOX_DATA_DIR` is persistent.

**Upload a ZIP archive** containing one or more SolidWorks files. The server will:
1. Unpack the archive into `ASMBOX_DATA_DIR/users/<user-id>/workspaces/<workspace-id>/files/`
2. Scan for `.SLDPRT`, `.SLDASM`, and `.SLDDRW` files
3. Analyze each file immediately and cache the result in SQLite
4. Return the list of found files as JSON

**Browse the workspace** in the sidebar, click any file to see its parsed document data and properties. After signing out and back in, the workspace list and extracted files are restored from disk.

**View the BOM** via the "Bill of Materials" tab for assembly and drawing files.  The BOM is built recursively by resolving component paths within the workspace directory. If the BOM cannot be derived from the model or input data, the API returns HTTP `422` instead of a generic internal server error.

**Configure properties** per workspace: mark which properties are visible, and assign semantic roles (`part_number`, `description`, `material`, `revision`).  The property designated as `part_number` is used when persisting BOMs.

**Profiles** let you define reusable mapping and transformation rules that are independent of any workspace (they survive workspace deletion and server restarts):
- **Mappings** link SolidWorks custom property names to structured fields in the output (Part, BomItem, or Bom Thrift entities).
- **Rules** transform the BOM tree on the fly:
  - `kaufgruppe` — keep the matched item but remove its children.
  - `non_bom` — exclude the matched item entirely.
  - `phantom` — exclude the matched item and promote its children one level up.

A profile is applied to a BOM request by appending `?profile=<id>` to the URL.

**Resizable panes** — drag the dividers in the Details view, Bill of Materials view, and sidebar to resize panes.  Widths are persisted in `localStorage`.

---

### 3. Scan a directory tree with `swx_scan`

```bash
./build/asmbox/swx_scan /path/to/archive
```

This recursively scans `.SLDPRT`, `.SLDASM`, and `.SLDDRW` files and prints
only aggregate compatibility statistics.  It does not emit filenames, paths,
 custom properties, configuration names, or other CAD metadata.

To write an anonymized JSON report:

```bash
./build/asmbox/swx_scan --report report.json /path/to/archive
```

The JSON report contains only aggregate counters such as total files,
successful parses, failed parses, document types, detected versions, and
stable error categories.

---

### 4. Configuration via environment variables

All settings use the `ASMBOX_` prefix and have sensible defaults:

| Variable | Default | Description |
|----------|---------|-------------|
| `ASMBOX_BIND_ADDR` | `0.0.0.0` | IP address to bind to |
| `ASMBOX_PORT` | `8087` | TCP port |
| `ASMBOX_DATA_DIR` | `$TMPDIR/sw_portal` | Root directory for workspaces and the SQLite database |
| `ASMBOX_TEMPLATE_DIR` | `<binary-dir>/templates` | Directory containing the Crow HTML templates |
| `ASMBOX_ADMIN_USER` | unset | Optional bootstrap admin username |
| `ASMBOX_ADMIN_PASSWORD` | unset | Optional bootstrap admin password |

The main SQLite database (`main.sqlite`) is stored in `ASMBOX_DATA_DIR` and is
persistent across server restarts. Workspace-specific caches are stored in each
workspace directory as `workspace.sqlite`, typically below
`ASMBOX_DATA_DIR/users/<user-id>/workspaces/<workspace-id>/`. The schema is
created with `CREATE TABLE IF NOT EXISTS`, so restarting the server never
erases users, profiles, workspace metadata, or cached analysis data.

Example — run on a non-default port, binding only to localhost, with a persistent data directory:

```bash
ASMBOX_PORT=9090 \
ASMBOX_BIND_ADDR=127.0.0.1 \
ASMBOX_DATA_DIR=/var/lib/asmbox \
ASMBOX_TEMPLATE_DIR=/usr/share/asmbox/templates \
  ./build/asmbox/asmbox
```

---

### 5. Using libopenswx in your own project

Add libopenswx as a subdirectory and link against it:

```cmake
add_subdirectory(path/to/openswx/libopenswx)
target_link_libraries(my_target PRIVATE openswx)
```

Minimal usage:

```cpp
#include "openswx/document.h"

auto result = openswx::SwxDocument::Open("part.SLDPRT");
if (!result.ok()) {
    std::cerr << result.error() << "\n";
    return 1;
}

const openswx::Document& doc = result.value().doc();

for (const auto& cfg : doc.configurations) {
    std::cout << "Config: " << cfg.name << "\n";
    if (cfg.mass_properties) {
        std::cout << "  Mass: " << cfg.mass_properties->mass << " kg\n";
    }
    for (const auto& [key, val] : cfg.properties) {
        std::cout << "  " << key << " = " << val << "\n";
    }
}
```

If the file is already in memory, pass its bytes and the document type:

```cpp
auto result = openswx::SwxDocument::Parse(bytes, openswx::DocumentType::kPart);
```

`openswx::InspectContainer` accepts bytes as well.

Read the mates of an assembly:

```cpp
#include "openswx/mates.h"

auto inspection = openswx::InspectContainer("assembly.SLDASM");
if (!inspection.ok()) return 1;
auto mates = openswx::ReadMates(inspection.value(), 0);  // configuration index
if (!mates.ok()) return 1;
for (const auto& mate : mates.value())
  std::cout << mate.name << ": " << openswx::ToString(mate.type) << "\n";
```

Find the faces that a dimension of a drawing refers to:

```cpp
#include "openswx/dimension_references.h"

auto drawing = openswx::SwxDocument::Open("drawing.SLDDRW");
auto inspection = openswx::InspectContainer("drawing.SLDDRW");
if (!drawing.ok() || !inspection.ok()) return 1;
auto dimensions = openswx::ReadDimensionReferences(inspection.value(),
                                                   drawing.value().doc());
if (!dimensions.ok()) return 1;
for (const auto& dimension : dimensions.value())
  for (const auto& edge : dimension.edges)
    for (const auto& node : model.nodes())  // openparasolid::Model of the part
      for (const auto& face_id : node.face_ids)
        if (openswx::IsSameFace(edge.faces[0], face_id))
          std::cout << dimension.name << ": face " << node.id.value << "\n";
```

Read what the dimensions of a drawing say, with their tolerances:

```cpp
#include "openswx/drawing_annotations.h"

auto inspection = openswx::InspectContainer("drawing.SLDDRW");
if (!inspection.ok()) return 1;
auto annotations = openswx::ReadDrawingAnnotations(inspection.value());
if (!annotations.ok()) return 1;
for (const auto& annotation : annotations.value().annotations)
  if (const auto* dimension =
          std::get_if<openswx::DimensionAnnotation>(&annotation.content))
    for (const auto& value : dimension->values)
      if (value.value && value.tolerance)
        std::cout << dimension->name << ": " << *value.value << " "
                  << openswx::ToString(value.tolerance->type) << "\n";
```

`openswx::LinkDimensionReferences()` connects them with the result of
`ReadDimensionReferences()`.

Replace, add or remove streams in modern files with the container editor:

```cpp
#include "openswx/container_editor.h"

auto opened = openswx::ContainerEditor::Open("part.SLDPRT");
if (!opened.ok()) return 1;
auto editor = std::move(opened).value();
if (!editor.SetStream("ThirdPty/Example", bytes).ok()) return 1;
if (!editor.Save("copy.SLDPRT").ok()) return 1;
```

All other bytes of the file are kept. The editor does not check whether edited
streams are consistent with each other.

Change custom properties of the file or of one configuration in the same way:

```cpp
#include "openswx/property_editor.h"

using namespace std::string_literals;
if (!openswx::SetProperty(editor, std::nullopt, "Material", "1.4301"s).ok()) return 1;
if (!openswx::SetProperty(editor, 0, "Quantity", 5).ok()) return 1;
if (!openswx::RemoveProperty(editor, 0, "Obsolete").ok()) return 1;
```

The second argument is the configuration index; `std::nullopt` selects the file
level. Values can be text, `int`, `double`, `bool` or
`std::chrono::year_month_day`. Text in the form of a SolidWorks formula is
evaluated when SolidWorks opens the file.

`SetCutListProperty` and `RemoveCutListProperty` do the same for the items of a
weldment cut list, in all configurations at once:

```cpp
if (!openswx::SetCutListProperty(editor, "Tube<1>", "PartNo", "4711"s).ok()) return 1;
```

SolidWorks applies these edits when it opens the file, but restores values that
it determines itself, such as length and quantity.

Change the path of a part or assembly that an assembly or drawing refers to:

```cpp
#include "openswx/reference_editor.h"

auto replaced = openswx::ReplaceReference(editor, "bolt.SLDPRT",
                                          "D:\\parts\\bolt M8.SLDPRT");
if (!replaced.ok() || !replaced.value()) return 1;  // error or no such reference
```

`ReadReferences` lists the stored paths. The new file should be a moved, renamed
or edited version of the old one. SolidWorks updates the remaining data, such as
component names, when it opens and saves the file.

Add-ins can keep their own data in a file. A single stream is stored as
`ThirdPty/<name>` and is edited with `SetStream`. Stores with several streams and
nested storages have their own functions:

```cpp
#include "openswx/third_party_editor.h"

openswx::ThirdPartyStore store = {{"Settings/colors", bytes}, {"version", {1}}};
if (!openswx::SetThirdPartyStore(editor, "MyAddIn", store).ok()) return 1;

auto names = openswx::ReadThirdPartyStoreNames(editor);
auto contents = openswx::ReadThirdPartyStore(editor, "MyAddIn");
auto removed = openswx::RemoveThirdPartyStore(editor, "MyAddIn");
```

Add-ins read this data with `IGet3rdPartyStorage` and `IGet3rdPartyStorageStore`.

---

### 6. Using libopenbom in your own project

Add both libraries and link:

```cmake
add_subdirectory(path/to/openswx/libopenswx)
add_subdirectory(path/to/openswx/libopenbom)
target_link_libraries(my_target PRIVATE openbom openswx)
```

Minimal usage:

```cpp
#include "openbom/transformer.h"
#include "openbom/json_writer.h"

openbom::BomTransformerConfig cfg;

// Map Windows component paths to the host filesystem.
cfg.path_resolver.substitutions.push_back(
    {"C:\\Engineering\\Parts\\", "/mnt/nas/parts/"});

// Or simply search a local directory by filename.
cfg.path_resolver.search_dirs.push_back("/data/parts");
cfg.path_resolver.recursive_search = true;
cfg.path_resolver.case_insensitive = true;

openbom::BomTransformer transformer(cfg);
auto result = transformer.Build("/data/top_asm.SLDASM");
if (!result.ok()) {
    std::cerr << result.error() << "\n";
    return 1;
}

const openbom::Bom& bom = result.value();
for (const auto& w : bom.warnings)
    std::cerr << "Warning: " << w << "\n";

openbom::JsonWriter writer;
writer.WriteToFile(bom, "bom.json");
```

`BomTransformerConfig` options:

| Field | Default | Description |
|-------|---------|-------------|
| `configuration_name` | `""` | SolidWorks configuration to activate; empty = first |
| `include_suppressed` | `false` | Include suppressed assembly components |
| `include_hidden` | `false` | Include hidden assembly components |
| `include_exclude_from_bom` | `false` | Include components flagged "exclude from BOM" |
| `expand_cut_lists` | `true` | Add weldment cut-list items as children |
| `max_depth` | `0` | Max recursion depth (0 = unlimited) |
| `path_resolver` | — | `PathResolverConfig` for Windows-to-host path mapping |
| `item_callback` | `nullptr` | Optional post-processing callback per `BomItem` |

---

## REST API reference

| Method | Path | Description |
|--------|------|-------------|
| `GET` | `/` | Web UI (`index.html`) |
| `POST` | `/api/auth/login` | Sign in with `{username, password}` |
| `POST` | `/api/auth/logout` | Sign out and clear the session cookie |
| `GET` | `/api/auth/me` | Return the authenticated user |
| `GET` | `/api/account` | Return the current user's profile |
| `PUT` | `/api/account` | Update the current user's username and/or password |
| `GET` | `/api/workspaces` | List the current user's workspaces as JSON |
| `GET` | `/api/workspaces/<id>/files` | Rebuild the file tree for one workspace from disk |
| `DELETE` | `/api/workspaces/<id>` | Delete a workspace and its files |
| `POST` | `/upload` | Upload a `multipart/form-data` request with a `file` field (ZIP) |
| `GET` | `/api/doc/<workspace>/<path_b64>` | Parsed document JSON for one file (cached in SQLite) |
| `GET` | `/api/workspaces/<ws>/props` | Property names + configuration for the workspace |
| `POST` | `/api/workspaces/<ws>/props` | Save property configuration (visibility, roles) |
| `GET` | `/api/profiles` | List all profiles |
| `POST` | `/api/profiles` | Create a profile `{name, description}` |
| `GET` | `/api/profiles/<id>` | Full profile (name, description, mappings, rules) |
| `PUT` | `/api/profiles/<id>` | Save full profile (upsert mappings and rules) |
| `DELETE` | `/api/profiles/<id>` | Delete a profile |
| `GET` | `/api/bom/<workspace>/<path_b64>` | Build BOM; optionally apply profile with `?profile=<id>` |
| `GET` | `/api/admin/users` | List all users; admin only |
| `POST` | `/api/admin/users` | Create a user; admin only |
| `PUT` | `/api/admin/users/<id>` | Update username, admin flag, active flag, or password; admin only |
| `DELETE` | `/api/admin/users/<id>` | Delete a user; admin only |

`<path_b64>` is the relative file path within the workspace, Base64url-encoded.

---

## Architecture notes

```
SolidWorks file
      │
      ▼
libopenswx::ParseFile()
  ├─ IsOle2() → ParseOle2Format()   (OLE2 FAT/directory/sector chain)
  └─ ParseModernFormat()            (marker scan + ROL-decoded names + raw deflate)
      │
      ▼
   StreamMap  (flat map: stream-path → decompressed bytes)
      │
      ├─ ParsePropertyXml()         docProps/custom.xml, Config-N-Properties.xml
      ├─ ParseMassProperties()      docProps/ISolidWorksInformation.xml
      ├─ ParseOleps...()            the same data in legacy OLE property sets
      ├─ ParseCutlistXml()          docProps/Config-N-Cutlist-Properties.xml
      ├─ ParseComponents()          swXmlContents/COMPINSTANCETREE
      ├─ ParseSheetNames()          SheetPreviews/SheetNames
      └─ ExtractPng()               PreviewPNG / Config-N-PreviewPNG

libopenbom::BomTransformer::Build()
      │
      ├─ Detect file type (part / assembly / drawing)
      ├─ Select active configuration
      ├─ Recursively expand assembly components
      │    ├─ PathResolver: Windows path → host path
      │    │    ├─ Prefix substitution rules
      │    │    └─ Directory search (shallow + optional recursive)
      │    └─ Aggregate identical instances (quantity > 1)
      └─ Return Bom { root: BomItem, warnings: [...] }

asmbox (server.cc)
      │
      ├─ POST /upload        → unzip, scan, eager-analyze all SWX files
      ├─ GET  /api/doc       → load or analyze + cache in SQLite
      ├─ GET  /api/bom       → BomTransformer::Build() + ApplyBomRules(profile)
      │                        + SaveBom() to SQLite (surrogate-key schema)
      ├─ GET|POST /api/workspaces/<ws>/props  → property config CRUD
      └─ /api/profiles[/<id>]                → profile CRUD (workspace-independent)

SQLite schema (global.sqlite, persistent)
      ├─ workspaces, files, documents, properties
      ├─ boms, bom_items          (surrogate-key BOM persistence)
      ├─ property_configs         (per-workspace property visibility + roles)
      └─ profiles, profile_mappings, profile_rules  (workspace-independent)
```

Both file formats are detected automatically. The library never writes to disk and makes no system calls beyond reading the file.

## Acknowledgements

Many thanks to [CrafterSvK](https://github.com/CrafterSvK) for the contributions
from [their openswx fork](https://github.com/CrafterSvK/openswx): drawing SVG
export and rendering, container inspection and CRC validation, drawing reference
extraction, derived-configuration information, sheet preview serialization, and
Czech/Slovak drawing sheet support.
