# Shadow Note for PC — plan

**Decision:** C++ with Qt 6 (not C# / WinUI 3, the earlier idea), because Linux is wanted too.
The PC app is the sync server. Data is the same `shadow-data` layout and the same protocol as the iPad and web.

## Layout

| Folder | What |
|---|---|
| `src/core` | records, file store, `newer()`, tree, backups |
| `src/sync` | built-in WebSocket server |
| `src/canvas` | page: paper, ink, text boxes, pictures, PDF |
| `src/ui` | window, panes, ribbon, themes, dialogs, print |
| `tests` | protocol test (`sync_test.mjs`), window test (`ui_test.cpp`) |

## Phases

All phases 0–9 of the handoff have a first implementation. "Tested" means covered by the automated tests.

| Phase | State |
|---|---|
| 0 Repo, CMake, CI, FORMAT.md | written; Windows zip and Linux tar.gz (no AppImage yet) |
| 1 Core | tested with generated data, **not yet with a real `shadow-data` folder** |
| 2 Sync server, tray | protocol tested; **not yet with a real iPad** |
| 3 Panes, ribbon, themes, settings, bin | done |
| 4 Page, paper, zoom | done |
| 5 Ink | basics tested with a mouse; **pen, touch, palm rejection, ruler, tool wheel need real hardware** |
| 6 Text, links, section summary | text round-trip and links tested |
| 7 Pictures, templates | template placement tested |
| 8 PDF, print | tested; see gaps |
| 9 Split, search, backup, shortcuts | split and backup tested |

## Known gaps

- Print / PDF export draws PDF pages as 300 dpi pictures, not vector.
- The design fonts (IBM Plex Sans Arabic, Noto Naskh, JetBrains Mono) are not bundled.
- The PDF page cache is in memory only.
- Side panes do not float over the page in a narrow window.
- Pens are reordered from a menu, not by dragging.
- Saving runs on the main thread.
- Keyboard shortcuts of section 18 are only partly covered.

## Next

1. Try with a copy of the real `shadow-data` and sync with the iPad.
2. Try pen and touch on a real device; compare strokes with the iPad.
3. Close the gaps above.
