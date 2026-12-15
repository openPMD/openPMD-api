# ADIOS2 metadata features vs `many_iterations`

Analysis of ADIOS2 backend features that could be disabled by default when the
backend-independent `many_iterations` option is enabled. Measurements were
taken with ADIOS2 2.12.1 (BP5, variable-based encoding, serial, 100k tiny
iterations); they are indicative, not a rigorous benchmark.

## 0. Prerequisite: the backend cannot see the flag today

`many_iterations` currently only lives in
`internal::SeriesData::m_manyIterations` (`include/openPMD/Series.hpp:257`),
parsed in `Series::parseJsonOptions` (`src/Series.cpp:3310`) and consumed by
the frontend iterator. `ADIOS2IOHandlerImpl` has no access to it.

Options for plumbing it:

- Read the top-level JSON key inside `ADIOS2IOHandlerImpl::init`
  (`src/IO/ADIOS/ADIOS2IOHandler.cpp:228`). Works for JSON/TOML, but misses
  the `OPENPMD_MANY_ITERATIONS` env fallback because that is applied in
  `getJsonOption` (`src/Series.cpp:3249-3259`) and not written back into the
  JSON.
- Preferred: add `bool m_manyIterations` to `AbstractIOHandler` next to
  `m_verify_homogeneous_extents`
  (`include/openPMD/IO/AbstractIOHandler.hpp:379`), carry it through
  `Series::ParsedInput` (`src/Series.cpp:207-219`) and set it in
  `emplace_parse_config_options_into_iohandler` (`src/Series.cpp:956-961`).
  This covers both direct and deferred handler initialization and works with
  the env var.

Also gate any default change on `access::linear(m_handler->m_frontendAccess)`
and on the user not having set the ADIOS2 option explicitly
(`m_useGroupTable.has_value()`,
`m_modifiableAttributes != Unspecified`). Explicit JSON/env configuration must
keep winning.

## 1. Recommendations at a glance

| Feature | Current default | Proposed under `many_iterations` | Confidence / risk |
|---|---|---|---|
| `adios2.use_group_table` | variable/group write: **Yes**, file write: **No**, read: auto-detect | **No** for variable-based **write**; keep **Yes** for group-based; file already No; read keeps auto-detect (optional opt-in to force No) | Medium confidence, medium benefit. Safe under a documented homogeneity contract. Append is a blocker. |
| `adios2.modifiable_attributes` | variable: **Yes**, else No | **Keep Yes** | High confidence. Homogeneous *structure* does not imply constant `time`/`dt`; disabling loses changing attributes. |
| Attribute/variable preparsing (`readAttributeAllsteps`, `m_preparsed`, `PreloadAdiosAttributes`) | RA-only | No default change; add a guard/documentation | High confidence: already unreachable in linear access. |
| Static metadata caching (`AvailableVariables`/`AvailableAttributes` reuse across steps) | Refresh whenever the step changes | **Enable** under `many_iterations` | High benefit, low risk under homogeneity. Not a user-facing toggle. |
| `adios2.attribute_writing_ranks` | all writing ranks | Keep default; document `0` for many-iteration parallel runs | Behavior-changing; not safe to silently default. |
| `StatsLevel` | `1` on ADIOS2 >= 2.12.1, else `0` | Optional low-priority experiment | Small measured win; stats are data, not metadata. |
| `BufferChunkSize` / `InitialBufferSize` | ADIOS2 defaults | Not a metadata feature; already documented | Separate memory/performance knob. |
| `optimizeAttributesStreaming` | set only for non-persistent engines | Dead after `closePath` removal | Cleanup, not a default change. |

## 2. Group table (`adios2.use_group_table`)

The main lever.

What it does:

- Write: `ADIOS2File::markActive` defines one modifiable attribute
  `__openPMD_groups/<path> = currentStep` per group along the active
  hierarchy, per step (`src/IO/ADIOS/ADIOS2File.cpp:1380-1409`). It is invoked
  from every `createPath`/`openPath`
  (`src/IO/ADIOS/ADIOS2IOHandler.cpp:875,1201`).
- Read: `listPaths` uses this table instead of scanning variables/attributes,
  and checks `value == currentStep` to decide whether a group exists *in this
  step* (`src/IO/ADIOS/ADIOS2IOHandler.cpp:1889-2001`).

Current defaults are set in `ADIOS2File::configure_IO_Write`
(`src/IO/ADIOS/ADIOS2File.cpp:475-505`): variable/group write -> Yes, file
write -> No; read auto-detects (`ADIOS2File.cpp:845-869`). Docs describe this
in `docs/source/backends/adios2.rst:166-191`.

Why disabling is consistent with `many_iterations`:

- The flag already requires strictly increasing, single-pass iteration.
  Assuming homogeneous structure means the set of groups/datasets is identical
  for every iteration, so the old layout (union of variables/attributes)
  yields the same hierarchy as the group table, and per-step "is this group
  active now" information is unnecessary.
- Readers already auto-detect the layout (`detectGroupTable()`); a file
  written without the group table remains readable and is backward/forward
  compatible apart from per-step group presence.

Measured on 100k tiny variable-based iterations (one mesh `E/x`):

```
default (group table on)  write 17.98 s  451 MB   read 2.62 s
use_group_table=false     write 17.53 s  428 MB   read 2.53 s
force use_group_table=false on read of the group-table file: read 2.42 s
```

The 5% file-size/meta reduction is for a very shallow hierarchy; the per-step
cost scales with the number of groups in the iteration tree, so real PIC-like
hierarchies should see a larger effect. The CPU effect in serial is small, but
the metadata aggregation effect in parallel is likely larger.

Risks / blockers:

1. **APPEND is not safe.** Group-table attributes are ordinary ADIOS2
   attributes and persist globally. If an existing variable-based file was
   written with the group table and an `APPEND_LINEAR` run with
   `many_iterations` defaults it off, the old attributes remain and readers
   will detect `UseGroupTable::Yes`, but the new steps never update them ->
   new groups appear inactive (`value != currentStep`). Do not apply the new
   default in append mode unless the existing layout is detected first (e.g.
   open/inspect before `configure_IO_Write`, or persist a layout marker) - or
   restrict the default to `CREATE_*`.
2. **Group-based encoding** should keep the group table. ADIOS2 explicitly
   rejects group-based + no group table + linear read
   (`src/IO/ADIOS/ADIOS2File.cpp:909-931`; warning attribute written at
   `ADIOS2IOHandler.cpp:786-793`). Also BP5 group encoding has the 100-step
   limit (`ADIOS2File.cpp:1240-1300`), so many-iteration group-based runs are
   already a bad fit; consider a warning or rejecting that combination.
3. **Streaming**: without the group table, a per-step reader sees
   attributes/variables from previous/other steps. With homogeneous iterations
   that is equivalent, but it must be part of the documented contract. There is
   also no test today that the no-group-table layout is correct for SST.
4. **Read side**: defaulting to No on read only makes sense as an opt-in.
   Auto-detection is safer for files written by other tools. Forcing No on an
   existing group-table file works mechanically (tested), but gives wrong group
   presence for genuinely heterogeneous iterations - exactly what
   `many_iterations` assumes away.
5. The homogeneity assumption is **not documented or enforced** today:
   `docs/source/details/backendconfig.rst:106-116` only mentions memory/
   single-pass behavior. Either extend the `many_iterations` contract
   explicitly, or add a separate knob (e.g. `adios2.assume_homogeneous` or a
   `many_iterations` sub-option) so users with monotonic-but-heterogeneous
   iterations can keep the frontend memory behavior without the backend
   metadata shortcuts.

## 3. Modifiable attributes (`adios2.modifiable_attributes`)

Current default: Yes for variable-based, No otherwise
(`ADIOS2File.cpp:491-499`). It sets `allowModification` on `DefineAttribute`
(`ADIOS2IOHandler.cpp:2457-2470`) and writes the informational
`__openPMD_internal/useModifiableAttributes` marker.

**Do not disable this by default in `many_iterations` mode.** Homogeneous
structure does not mean constant attributes:

- `time`, `dt`, and user attributes are written at the iteration level and
  legitimately differ every iteration. In variable-based encoding they share
  the same `/data` path across steps, so they require `allowModification`.
- With `modifiable_attributes=false` the writer skips/drops changed
  attributes; the existing `variableBasedSeries` test encodes this behavior:
  `changing_value` stays at the first step's value when modifiable attributes
  are disabled (`test/SerialIOTest.cpp` around `6180-6190`, notes around
  `6239`/`6280`).
- `snapshot` and constant `value`/`shape` are already marked
  `ChangesOverSteps::IfPossible` (`src/Iteration.cpp:377-384`,
  `src/RecordComponent.cpp:482-494`), so they remain modifiable even with the
  global flag off. The problem is precisely the ordinary per-iteration
  attributes.

A future, narrower optimization is possible: propagate "this attribute changes
over steps" from the frontend for all iteration-level attributes (or
specifically `time`/`dt`) and then default the backend to
`modifiable_attributes=No` with the dedupe path for unchanged attributes.
Until then, keep Yes. Note that in our benchmark (no changing attributes)
turning it off changed file size by ~0% and time by <1%, so there is little to
gain in the common homogeneous case unless the attribute set is coarse.

## 4. Preparsing / preloading

There are two distinct mechanisms:

- `PreloadAdiosAttributes` / `AdiosVariables::m_preparsed` /
  `ADIOS2IOHandlerImpl::readAttributeAllsteps`
  (`src/IO/ADIOS/ADIOS2IOHandler.cpp:1714-1849`,
  `ADIOS2PreloadVariables.cpp:72-118`). These loop over *all steps*, build
  per-step or all-step attribute/variable maps and are O(number of steps) in
  memory/time.
- `Series::preparseSnapshots` (`src/Series.cpp:3822-3850`), which triggers
  `READ_ATT_ALLSTEPS`.

Both are only reachable when `Series::randomAccessSteps()` is true, i.e.
variable-based encoding **and** random-access backend access **and** UpFront
parse preference (`src/Series.cpp:3882-3889`). `many_iterations` is documented
for linear modes, where this is already false. So:

- No default change is needed; "disable preparsing for many_iterations" is
  effectively already the case.
- Worth adding a guard/clear error in `preparseSnapshots` (and/or
  `readAttributeAllsteps`) when `m_manyIterations` is set, because
  `many_iterations` + random access is contradictory and would silently
  reintroduce O(steps) metadata memory.
- `AdiosAttributes::StreamAccess_t` already caches only the current step's
  map; `AdiosVariables` already has a `variables_are_static` shortcut for the
  preparsed random-access path. The missing piece for linear many-iteration
  reads is reusing that idea *without* preparsing - see next point.

## 5. Static metadata caching (not a toggle, but the biggest metadata win for reads)

In linear variable-based reads, the metadata is re-queried on every step
change:

- `AdiosAttributes::withAvailableAttributes` refreshes
  `IO.AvailableAttributes()` whenever `m_currentStep != step`
  (`include/openPMD/IO/ADIOS/ADIOS2PreloadAttributes.hpp:154-206`), i.e. once
  per iteration.
- `AdiosVariables::availableVariables` refreshes `IO.AvailableVariables()`
  whenever the step changes (`src/IO/ADIOS/ADIOS2PreloadVariables.cpp:82-117`);
  the `variables_are_static` shortcut is currently only set by the
  random-access preparser.

heaptrack on a 100k-step read shows the consequence: 3M calls into
`IO::AvailableAttributes` / `GetAvailableAttributes`, and 1M temporary
`std::string` copies in `listAttributes` (plus ~44M temporary allocations
overall). The frontend still re-parses the iteration hierarchy every step, but
the ADIOS2 map construction is avoidable.

Proposal: when `many_iterations` is set in read mode, treat the metadata
*names* as static after the first step:

- Set `AdiosVariables::variables_are_static = true` once the first map has
  been populated (or add a `many_iterations` parameter); return the cached map
  without the step check.
- Add the analogous "static" mode to `AdiosAttributes::StreamAccess_t`, so
  `m_attributes` is not refreshed on step changes.
- Optionally memoize `availableAttributesPrefixed`/
  `availableVariablesPrefixed` per prefix; with variable encoding the paths are
  identical across steps, so the repeated prefix scan and string-vector
  construction can also be cached.

Correctness: safe only under the homogeneity contract (new variable/attribute
names must not appear in later steps). For BP5 file engines
`AvailableVariables/Attributes` often already represent the global/union
metadata, so caching may be a no-op semantically; for streaming engines it
changes "metadata available in this step" to "metadata of the first step",
which is exactly the many-iterations assumption. This is probably the most
valuable follow-up after the group-table default.

## 6. Other options considered

- **`adios2.attribute_writing_ranks`**
  (`ADIOS2IOHandler.cpp:132-160`, docs `adios2.rst:154`): for large parallel
  runs, restricting metadata to rank 0 is the documented best practice, and it
  also applies to group-table attributes. It is a semantic change (only
  selected ranks' attribute values survive), so keep it opt-in/documentation
  rather than auto-default. If group table is disabled, the pressure is lower
  anyway.
- **`StatsLevel`** (`ADIOS2File.cpp:707-726`): default on for ADIOS2 >= 2.12.1.
  With one tiny step per iteration, per-step min/max are overhead. Measured at
  20k iterations: 3.74 s / 94.42 MB vs 3.63 s / 93.94 MB with `StatsLevel=0`
  (~0.5% size, ~3% time). Not homogeneity-dependent and changes file content,
  so treat as a separate tuning decision, not a metadata default.
- **`BufferChunkSize` / `InitialBufferSize`** (`ADIOS2File.cpp:680-701`):
  BP5's fixed buffer behavior explains the flat 128 MB virtual plateau measured
  during writes; it is independent of iteration count and mostly untouched
  pages (RSS stays ~29 MB). Not a metadata feature; the existing docs section
  already explains tuning it.
- **`optimizeAttributesStreaming`** (`ADIOS2File.hpp:225-232`): its consumer
  was the ADIOS2 `closePath` implementation, which was removed in this branch;
  the field is now assigned but never read. Clean up separately if desired.
- **`FlattenSteps`**: only relevant for append/reopening closed iterations
  (`ADIOS2IOHandler.cpp:2200-2205`), not for the many-iterations default
  discussion.
- **`use_span_based_put`**: affects the write memory contract, not metadata;
  out of scope.

## 7. Decisions needed before implementing

1. Is `many_iterations` allowed to imply homogeneous iteration structure? If
   yes, document it in `backendconfig.rst` and add tests. If not, introduce a
   separate flag for the ADIOS2 metadata shortcuts.
2. How should `APPEND_*` behave? Safest is to leave existing layout decisions
   untouched on append; only change defaults for `CREATE_*`. Otherwise the
   handler must detect the existing file's group-table layout before choosing.
3. What to do with group-based + ADIOS2 + `many_iterations`: keep group table,
   or reject/warn and point users to variable/file encoding.
4. Read side: auto-detect only (recommended initially), or force No under many
   as an opt-in experiment.

Suggested regression tests: write a variable-based ADIOS2 Series with
`many_iterations`, assert no `__openPMD_groups` attributes and that
many-iteration read works; test append to an existing group-table file; test
that `time`/`dt` survive with any new defaults; test that a heterogeneous
iteration layout is either documented as unsupported or triggers a clear error
when the metadata shortcuts are enabled.
