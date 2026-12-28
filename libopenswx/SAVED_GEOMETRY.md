# Saved geometry identities and unresolved model state

`openswx/saved_geometry.h` provides `ResolveSavedGeometry` for an explicitly
named SolidWorks configuration, including an inactive one. The overloads accept
a file path or an existing `ContainerInspection`. Results own all their data.
The resolver reads existing saved metadata; it does not rebuild features.

```cpp
#include "openswx/saved_geometry.h"

auto result = openswx::ResolveSavedGeometry(path, "Standard");
if (!result.ok()) {
  // Handle I/O, invalid input or resource limits.
  return;
}
const auto& resolution = result.value();
// A resolved partition identity alone is insufficient for final-body display.
```

## Independent status fields

| Field | Meaning |
| --- | --- |
| `configuration_status` | Whether stored metadata identifies a partition index for the requested configuration |
| `partition_status` | Whether one extracted configuration partition matches that identity, or is only a sole-partition heuristic |
| `state_status` | Whether the saved target state has been established; associated delta candidates currently produce `unsupported` |
| `body_membership_status` | Whether the complete final SolidWorks body set has been established; currently `unresolved` |

The vocabulary is `resolved`, `heuristic`, `unresolved`, `unsupported`.
The first implementation resolves configuration/partition identities. It never
certifies a reconstructed target state or final body membership. A successful
`Result` means a report was produced, not that the saved model was resolved.

`was_last_active` and `needs_rebuild` are independent nullable metadata fields.
A uniquely last-active configuration is not a selector for a different requested
configuration. A cache flagged for rebuild remains so, even with a proven
partition identity. Absence of a rebuild flag is not a freshness certificate.

## Stored associations

The resolver reads direct `Keywords/Configuration` definitions and their
`SourceIndex` and `id` attributes. It accepts the observed native one-byte `86`
serialization tag before UTF-8 Keywords XML, as well as plain XML. `SourceIndex`
selects the partition namespace. Keywords `id` identifies a ResolvedFeatures
slot and is returned separately as `resolved_features_index`.

The `swXmlContents/Features` manifest must use the namespace
`http://www.solidworks.com/sw2003/schema`, including when a prefix is used.
A configuration row's `swModelRef` must identify exactly one `swModel` whose
configuration name matches the request and whose `swConfigurationId` agrees
with the row's decimal `swID`. The XML row `id` is a separate identity. Matching
rows establish the requested configuration's partition index even when another
configuration has the unique `swMostRecentConfiguration="YES"` flag.

Explicit SourceIndex and manifest bindings must agree. Invalid, contradictory,
duplicate or unreadable selector records are not overridden by a precedence
rule. Stored assertions retain their stream names, container offsets, fields
and values. Missing evidence remains absent rather than being filled by an
ordinal or the payload number.

If neither stream names an index, the configuration manager (`CMgrHdr2` or
`CMgrHdr`) supplies the `configId` of the configuration. Files of SolidWorks
2010 and earlier usually need it. In the 99 configurations of sample files with
both sources, the two numbers are equal. Several entries with the requested name
leave the index open.

Source names with and without `Contents/` are recognized. Numeric stream slots
remain family-scoped. `FeatureBodies/LocalBodies` and `ResolvedFeatures` are
reported as `internal_feature_geometry`: this describes provenance, not proof
that each body is intermediate. Ghost partitions are retained but never selected.

A sole configuration partition is a heuristic only when the configuration is
known from metadata and has no conflicting or missing explicit target.
Duplicate partition chunks block selection even if the container's existing
primary-chunk policy kept only one payload. Physical order, maximum IDs,
export success and geometric measures do not select the current model.

## Location of the bodies

`body_source` tells where the bodies of the configuration are stored, and
`selected_body_source` marks the payloads:

| Value | Meaning |
| --- | --- |
| `partition` | The selected partition contains bodies. Imported bodies that no later feature changed are marked in addition. |
| `imported_features` | The selected partition was decoded and has no body. The transmits in `Config-N-FeatureBodies/` of the same index are used. |
| `body_stream` | There is no partition for the index, but a `Config-N-Body` stream (SolidWorks 2003 and earlier). |
| `none` | No bodies, or a damaged, duplicate or ambiguous source. |

Parts that only consist of imported bodies store them in
`Config-N-FeatureBodies/LocalBodies`. A uint32 before each body tells whether it
is a body of the finished part (0) or not (1). A body with the value 1 belongs to
a suppressed feature, or a later feature changed it and the partition contains
the result. Such bodies are not marked. In all 36 sample parts with these streams
that could be exported and compared, the bodies of the partition and the imported
bodies with the value 0 together are the bodies that SolidWorks exports. If the
structure of the stream is not known, its bodies are used only if the partition is
empty. The value
describes the location only. It does not change `state_status` or
`body_membership_status`: deltas are not applied, and the list of bodies is not
certified.

## Legacy files

Files of SolidWorks 2014 and earlier are OLE2 compound files. They often store
only the bodies of the configuration that was active when the file was saved.

- Since about version 3100 (SolidWorks 2006) the partition streams have the same
  wrappers as modern files.
- Versions 2500 and 2800 (SolidWorks 2004 and 2005) store two blocks, the
  partition and its deltas. A block is a uint32 LE size and PKWARE compressed
  data.
- Versions 1950 and 2200 store one such block in `Config-N-Body`. In version 2200
  a zero byte precedes it.

## Bodies and history

Each ordinary candidate is schema-decoded with bounded work. Its BODY nodes and
source dimensional kinds (`solid`, `sheet`, `wire`, `general`, `unknown`) are
returned in that candidate's `bodies` collection. This is an inventory, without
final-body, topology, exportability or completeness certification. An incomplete
parse withholds the BODY list. Resource exhaustion returns an explicit error.
No bodies are combined across payloads, and no hidden body is silently removed.

Node IDs and payload indices are local to the source file/state. Store the input
file identity or hash alongside the report. Candidate locators include the exact
stream and container/wrapper offsets; they are not persistent model identifiers.

Deltas in the same stream record as the selected partition are recorded as
associated candidates. This does not prove a particular dependency edge or an
application order. Equal numeric indices across unrelated stream families do
not associate a delta. No delta is applied by this resolver.

The separate `openparasolid/delta.h` API can apply a caller-resolved plan.
Automatic wire-status/operation interpretation, partial-image reconstruction
and SolidWorks final-body membership remain open work. XT PARTITION/PMARK metadata
and WORLD body roots describe kernel state (XT 1.1.2, p. 8; 5.3.1, pp. 83-84);
they do not alone prove SolidWorks final/helper body roles.

## Resource budgets

The resolver defaults to 2,000,000 nodes, 20,000,000 field groups and 20,000,000
scalar values per payload, as the export of complete files does. `SavedGeometryOptions.max_nodes_per_payload`,
`max_fields_per_payload` and `max_values_per_payload` are positive independent
caps, forwarded consistently to schema parsing and model construction. Fields
are capped separately for catalog, resolved schema and decoded node storage;
model values and copied geometry values are bounded separately. Model pointer
references share the configured scalar-value cap. The node cap also bounds
delta packets and entries. Input bytes and payload count remain bounded by
their existing separate caps.

A resource limit remains a failed resolution, rather than permission to omit
geometry or silently choose another candidate. Explicit smaller budgets remain
supported. The default profile admits parts with several thousand faces
(about 140,000 nodes in one payload of a sample), without disabling limits or
certifying saved-state currency. Runtime-generated synthetic point partitions cross both
former limits and verify that lowering each cap still fails explicitly.

## Baseline and target evidence

Each fully decoded ordinary candidate exposes its unique WORLD `current_id`
as `world_current_id`, when the field is a scalar 32-bit integer. The wire bits
are retained, including signed integer representations; an unset value remains
absent. No identifier is taken from `highest_id`, BODY IDs or serialization
order. Delta candidates are now schema-decoded too, under the same input/node
limits; `max_nodes_per_payload` additionally bounds delta packet and entry
counts. Their `decoded_complete` is framing evidence only, and their `bodies`
remain empty: transmitted delta images are not standalone bodies.

`state_evidence` compares the selected baseline with exactly one delta in the
same source stream record. It names both payload indices and retains
`baseline_current_id` and the current PMARK's persistent `target_identifier`.
The relation is `unavailable`, `matching_identifiers` or `different_identifiers`.
Multiple delta candidates do not select a target, even if their identifiers
happen to agree. An incomplete base or delta does not establish a comparison.

`history_path_status` refers only to the stored PMARK graph. The check requires
one initial mark, unique persistent identifiers, complete predecessor and
child/sibling links, reciprocal sibling relationships and no cycles, including
disconnected cycles. Identical repeated mark occurrences may share one graph
identity; conflicting occurrences leave the path unresolved. Graph checking is
bounded and nonrecursive. Packet order is irrelevant.

If the baseline identifier belongs to the current mark's ancestry, `mark_path`
contains the XMT mark indices from that baseline mark to the current mark,
inclusive. Matching identifiers therefore give a one-element path: no mark
transition is needed on that path. A different identifier that is absent or on
another branch does not trigger an inferred reverse or sibling-branch replay.
The diagnostic `issue` explains unavailable comparisons or unresolved paths.

A `resolved` history path is neither a resolved operation plan nor proof that
the selected baseline owns all geometry for the SolidWorks configuration. No
delta is applied, and `state_status` and `body_membership_status` retain their
conservative meanings. In particular, delta presence alone never requires
replay, and matching identifiers never certifies final body membership.

The independent synthetic `saved-state-002` corpus demonstrates both limits.
A revolved profile with a bevel is rounded, suppressed and restored, producing
one solid with four/five/four/five faces after save/reopen. Helper sketches and
an auxiliary sheet add stored geometry. The auxiliary sheet's active and
suppressed snapshots both have baseline/current-PMARK identifier 13, the same
one-solid baseline inventory and an internal sheet candidate. Native SolidWorks
reports two bodies (`solid`, `sheet`) in the active snapshot and one solid in
the suppressed snapshot. Even a structurally valid one-mark path cannot decide
the sheet's final membership. These are original MIT fixtures, not copies or
derived geometry from a private model.

## CLI and verification

```sh
swx_dump --resolve-saved-geometry "Standard" part.SLDPRT
SWX_DUMP_RESOLVE_SAVED_GEOMETRY=Standard swx_dump part.SLDPRT
```

The command-line value overrides the environment variable. The action is
exclusive with extraction, stream inspection and drawing export actions.
JSON contains separate statuses, source evidence, limitations and per-payload
`body_candidates`. Exit zero means a valid report, including unresolved results.
Callers must inspect the status fields before making currency/completeness claims.

Unit tests cover conflicting selectors, separate namespaces, inactive configs,
Unicode, native XML framing, duplicate chunks, ghost/internal candidates and
resource limits. Native SolidWorks 2025 SP5 captures in the separate
`openswx-testdata/verification/saved-geometry-001` dataset verify one/two-body
configurations and last-active changes after save and reopen. A separate native sheet case has an empty selected baseline (WORLD only) and
a sheet BODY in internal feature geometry, while SolidWorks reports one sheet.
This demonstrates why an explicit partition identity cannot certify body
completeness. The native oracle confirms these fixtures; the API still does not promote their unapplied deltas
to a generic resolved saved state. Source-less FeatureBodies cases are
reported in `body_source`; their membership status remains unresolved until a
verified state/body-membership association is implemented.

## Reconstruction gaps and native delta audit

The original `saved-geometry-001` fixtures were also inspected independently
with `parasolid_inspect --nodes` after extracting their Parasolid streams.
An empty reference-map-shaped packet ending in the raw word zero previously
stopped the sheet delta at offset 152. The reader now retains this bounded
ten-byte packet, without assigning operation or state semantics to its word.
Maps containing entries still require a nonzero terminal word.

| Snapshot | Partition stream slot | Delta framing | Historical PMARK occurrences | Delta node images | BODY images |
| --- | --- | --- | --- | --- | --- |
| baseline | 0 | complete | 2 | 2 | 0 |
| default-active | 0 | complete | 2 | 2 | 0 |
| default-active | 1 | complete | 3 | 19 | 1 |
| two-active | 0 | complete | 2 | 2 | 0 |
| two-active | 1 | complete | 3 | 18 | 1 |
| sheet | 0 | complete | 2 | 1 | 0 |

Occurrences exclude the leading current PMARK. Node images exclude the leading
PARTITION/current-PMARK administration nodes and are not applied operations.
These are observations on these exact saved fixtures, not format guarantees.
All six streams decode without diagnostics. Different image counts between
the two multiconfiguration snapshots do not establish a change in native body
membership: the reopened configuration queries still report one and two bodies.

The sheet delta has one status-framed WORLD image, no BODY image, and two
historical marks. Its selected base also has only WORLD. The native reopened
document has one sheet, stored separately in internal feature geometry.
Consequently this pair does not yet provide a demonstrated route to the sheet
body. Blindly replaying all images, or adding every internal BODY, would not
establish final membership. The missing SolidWorks association must be explained
alongside kernel delta semantics.

Remaining stages, in dependency order:

1. **Saved target and baseline association.** Establish which saved kernel
   mark belongs to the selected configuration and which base represents its
   starting state. A same-stream delta is a candidate association, not proof
   of that relationship. Neither the largest identifier nor serialization
   order establishes the target.
2. **History path validation.** Resolve PMARK predecessor/successor/sibling
   links, repeated occurrences and direction against that base and target.
   Detect missing, contradictory and cyclic history rather than selecting a
   branch by packet order. Reading the complete history bytes is already
   supported for these fixtures. Structural predecessor paths are now checked
   by `state_evidence`; selecting and validating actual replay operations is
   still unsupported.
3. **Automatic operation planning.** Establish wire-reference/status namespaces,
   persistent identities, create/replace/delete operations and any inherited
   fields. `ApplyDelta` already checks an explicit whole-node plan transactionally;
   it does not derive that plan or reconstruct partial node images.
4. **Final body membership.** Validate the reconstructed WORLD/BODY graph and
   its SolidWorks ownership, including sheet, compound/child and helper bodies.
   Explain the sheet fixture's separate geometry before accepting FeatureBodies
   or ResolvedFeatures as final bodies. WORLD roots alone cannot establish
   SolidWorks final/helper classification.
5. **Independent native verification.** Compare complete body sets and geometry
   after save/reopen, with creation, deletion, modification, suppression,
   inactive configurations and sheet/solid transitions. A matching count or
   successful STEP export alone cannot validate identity or currency.

For a reproducible offline audit, run from the OpenSWX checkout with the corpus
as a sibling. Repeat for each snapshot and each `kind: deltas` file named by
the extraction manifest:

```sh
build/asmbox/swx_dump --extract-parasolid /tmp/sheet-state-audit \
  ../openswx-testdata/verification/saved-geometry-001/sheet.sldprt
build/libopenparasolid/parasolid_inspect --nodes \
  /tmp/sheet-state-audit/deltas/payload-2-offset-277.bin
```

The displayed filename is specific to this hashed fixture, not a stable model
identifier. This decoder improvement does not change resolver statuses:
automatic state reconstruction remains `unsupported`, and final-body membership
remains `unresolved`.
