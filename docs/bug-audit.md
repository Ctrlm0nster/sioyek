# Sioyek Bug Audit

This audit covers crashes, annotation persistence, rendering, search, and the reliability of the test tools. The highest priorities are document and window lifetime, preservation of highlight notes, and database migration integrity. The review used the `development` worktree at `54783539` with the local repaint and profiling changes present.

The evidence for each finding identifies whether it was reproduced in Sioyek, reproduced with a focused test, or inferred from the code. Runtime checks used disposable profiles and synthetic documents.

## Crash and data loss risks

### Detached document workers can outlive their document or window

**Impact.** A background document load can access a freed `Document` or write to a closed window. The timing depends on the document size and which background tasks are still running when the view or document goes away.

**Cause.** Page-dimension and drawing loaders detach threads that access the `Document`. The destructor waits for the indexing thread, then releases the document and its caches. The detached tasks can still be running at that point. The indexing and dimension loaders also notify the UI by writing through a raw pointer to a window's invalidation flag. A cached document can outlive the window that supplied the pointer.

**Repair and regression check.** Give the document ownership of its background jobs and cancel or join them before releasing document state. Deliver completion on the GUI thread through a connection tied to the receiving window's lifetime. Exercise close, rename, and reload while a large PDF is still loading. Include a case where one window closes while another keeps the PDF open.

**Evidence.** Source inspection. [Document teardown](../pdf_viewer/document.cpp#L975) · [Detached dimensions loader](../pdf_viewer/document.cpp#L1161) · [Detached drawing loader](../pdf_viewer/document.cpp#L3616) · [Indexing completion](../pdf_viewer/document.cpp#L1456)

### Application focus changes can call a deleted window

**Impact.** After closing one reader window, changing application focus or suspending the application can call `persist(true)` on the deleted window and crash the remaining session.

**Cause.** The app-wide `applicationStateChanged` connection captures the window through a lambda. The connection has no receiver context tied to that window. The application object remains alive after a window with `WA_DeleteOnClose` is deleted.

**Repair and regression check.** Use the window as the connection context so Qt disconnects it when the window is destroyed. Open two windows, close one, then switch focus away and back while the other stays open. Check that the surviving window persists successfully.

**Evidence.** Source inspection. [Window lifetime](../pdf_viewer/main_widget.cpp#L907) · [Application-state connection](../pdf_viewer/main_widget.cpp#L1327)

### Renaming a PDF can replace another window's main document

**Impact.** Suppose one window shows PDF A and another shows PDF B with A in its helper view. Renaming A can reopen the renamed file in B's main view and leave the actual helper holding a pointer to the released document.

**Cause.** The rename code detects a matching helper but stores the owning window's `main_document_view` in the list of affected views. It then clears, frees, and reopens documents using that list.

**Repair and regression check.** Record the helper view itself, including when its owner's main view is empty. Verify that successful and failed renames both preserve PDF B, update or restore the actual helper, and keep each affected view's position.

**Evidence.** Source inspection. [Rename flow](../pdf_viewer/main_widget.cpp#L10135) · [Helper view selection](../pdf_viewer/main_widget.cpp#L10175) · [Reopening views](../pdf_viewer/main_widget.cpp#L10201)

### Failed migrations can leave a database marked as upgraded

**Impact.** A failed upgrade can leave required columns missing while the database reports the current schema version. Future launches then skip the migration that could have added the columns.

**Cause.** The migration callbacks return no success status. A migration can roll back after an SQL error, and the caller still writes the current `user_version`.

**Repair and regression check.** Report migration failure to the caller and advance the version inside the transaction for each successful step. Cover a clean v1 upgrade and a failed upgrade. Verify that a failed migration preserves the previous version and that a successful migration has the required columns and the expected version.

**Evidence.** Reproduced with a disposable v1 profile whose schema already contained `marks.offset_x`. Startup advanced `user_version` to 2 while `marks.zoom_level` and `opened_books.document_name` remained absent. [Version update](../pdf_viewer/database.cpp#L1723) · [Rollback path](../pdf_viewer/database.cpp#L1753)

### JSON import can lose highlight notes

**Impact.** An exported highlight can keep its selected text and location while losing the note entered by the reader. Annotation sidecar sync can also replace a local note with an empty value when importing a newer highlight.

**Cause.** `Highlight::to_json()` writes `text_annot`, while `Highlight::from_json()` leaves it unset. The full database JSON importer also omits that field when inserting a highlight. Restoring it in the decoder alone leaves the full import path incomplete.

**Repair and regression check.** Restore the field in the decoder and carry it through the database insert. Define how older records without the field interact with a note already in the database. Test an export and import round trip and an update from a sidecar with a nonempty Unicode note.

**Evidence.** Source inspection. [Serialization](../pdf_viewer/book.cpp#L184) · [Deserialization](../pdf_viewer/book.cpp#L208) · [Database import](../pdf_viewer/database.cpp#L1613) · [Sidecar updates](../pdf_viewer/document.cpp#L3679)

### Indexing wait crashes in an empty reader

**Impact.** Running `wait_for_indexing_to_finish` in an empty window can terminate the reader and disconnect the caller without a reply.

**Cause.** The generic wait timer checks readiness before the command's normal document guard runs. `is_index_ready()` dereferences `doc()` even when the view is empty. The middle-button handler has a separate unchecked document access when looking for bookmarks and portals.

**Repair and regression check.** Define a prompt response for indexing wait without a document, then guard the readiness check and reply path. Guard document-specific mouse actions as well. Test a fresh empty window and a document that closes while a wait is pending.

**Evidence.** The indexing-wait crash was reproduced on Wayland with a disposable profile and tutorial autoload disabled. The reader disconnected and exited with status `-11` (SIGSEGV). The middle-button path was identified by source inspection. [Wait timer](../pdf_viewer/input.cpp#L2928) · [Index readiness](../pdf_viewer/main_widget.cpp#L9817) · [Middle-button handling](../pdf_viewer/main_widget.cpp#L3260)

## Rendering and search

### Rotated pages can show blank tiles with sliced rendering enabled

**Impact.** At high zoom, rotating a sliced page can leave part of it blank while the render-readiness command reports completion.

**Cause.** Tile selection tests the viewport against unrotated slice rectangles. Drawing later transposes or reverses the tile placement for rotation. A required tile can therefore be excluded from both rendering and the readiness check.

**Repair and regression check.** Use the same rotated tile geometry for visibility checks, painting, and readiness. Compare against a whole-page reference with the viewport inside a tile and across tile boundaries. Cover 90°, 180°, and 270° rotations at integer and fractional display scales.

**Evidence.** Reproduced on the synthetic scan at 4.25× zoom in a 960 × 600 logical viewport. After rotating 90° and panning, a 200 × 160 central region was uniformly blank in sliced mode. The same region contained 231 colors in whole-page mode. Local captures are under `build/rotated-slices-n4wds62t/` if that build directory is still available. [Tile culling](../pdf_viewer/pdf_view_widget.cpp#L854) · [Tile rotation](../pdf_viewer/pdf_view_widget.cpp#L962)

### Regex anchors can match in the middle of the input

**Impact.** Regex search can return false matches for patterns anchored to the start of the input.

**Cause.** After a match, `search_regex_with_index()` calls `std::regex_search()` again on the suffix. It does not tell the regex engine that the suffix starts within the original input. The engine can treat each new search range as a new beginning.

**Repair and regression check.** Preserve the original boundary context when iterating through matches and define how zero-length matches advance. Test start anchors, word boundaries, and a pattern that produces both empty and nonempty matches.

**Evidence.** A focused C++ test compiled the current search function. Searching `foofoo` for `^foo` returned offsets 0 and 3. The expected result is offset 0 only. [Regex search loop](../pdf_viewer/utils.cpp#L3650) · [Suffix advancement](../pdf_viewer/utils.cpp#L3703)

## Test and benchmark reliability

### Mise can report success with zero CTest tests

**Impact.** A default development build can appear to pass its unit tests even though CTest ran none.

**Cause.** `SIOYEK_BUILD_TESTS` defaults to `OFF`, and the Mise test task accepts CTest's successful zero-test exit status.

**Repair and regression check.** Make the test task fail when no tests are registered. Document how to configure the development build with tests enabled or make the test task configure them itself. Check one build with tests disabled and one with them enabled.

**Evidence.** Reproduced. `mise run test` printed `No tests were found!!!` and exited successfully. [Mise task](../mise.toml#L55) · [CMake test option](../CMakeLists.txt#L245)

### Readiness regression script can accept missing images and failed reader exits

**Impact.** A test run can report timings and succeed even if every framebuffer capture failed or the reader exited unsuccessfully.

**Cause.** Missing screenshots become the string `FAIL` in the results. The script prints the hashes and timings without treating absent captures as errors, and it does not check the return value of `proc.wait()` after quitting the reader.

**Repair and regression check.** Require valid framebuffers, the expected view state, and a successful reader exit before reporting a passing run. Verify that a stub reader with missing output or a nonzero exit makes the script fail.

**Evidence.** Reproduced with a stub reader that acknowledged commands, wrote no framebuffers, and returned exit status 71. The benchmark function returned results with all five hashes set to `FAIL`. [Capture and exit checks](../scripts/test-event-readiness.py#L293) · [Summary output](../scripts/test-event-readiness.py#L399)

### Rapid-jump benchmark can select nonexistent pages and mix cache states

**Impact.** The benchmark can fail on short PDFs. Its reported queue delay can also include the cost difference between a cold raster and a cached page.

**Cause.** The destination generator assumes a range of up to 31 pages without checking the PDF's page count. With the default destination count, the first generated target is page 7, outside the six-page tutorial. The isolated jump is measured after the rapid jump has already rendered that same destination in the same process. A one-second pause leaves that raster eligible for reuse.

**Repair and regression check.** Bound the destination set by the actual PDF length and reduce the number of destinations when necessary. Match the cache state of each rapid and isolated pair, for example with separate fresh sessions. Test a one-page PDF, the tutorial, and a longer scan. Report queue delay only when the cache conditions are comparable.

**Evidence.** The six-page tutorial and destination calculation were verified locally. The cache mismatch follows from the measured operation order in the source. [Destination and comparison logic](../scripts/benchmark-rendering.py#L367) · [Isolated jump](../scripts/benchmark-rendering.py#L274)

## Suggested repair order

1. Address the document worker and window callback lifetimes, then correct helper view tracking during rename.
2. Preserve highlight notes and make migration failures leave a recoverable database version. Cover both areas with disposable-profile regression tests.
3. Fix the empty-reader crash, rotated slice selection, and regex iteration. Use the reproduced cases as regression checks.
4. Make the test tools fail on missing evidence and use matched inputs and cache states for future performance comparisons.
