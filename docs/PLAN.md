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
| 0 Repo, CMake, CI, FORMAT.md | done; Windows folder and Linux AppImage |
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

- Printing on paper draws PDF pages as 300 dpi pictures (saving as PDF keeps them vector).
- Pages are opened on the main thread (2000 strokes take about 50 ms); saving and reading sync messages are not.
- A page saved in the last moment before a crash or power cut can be lost (it is written just after).

## Changed from the spec (asked by the owner)

- A4 sheets are numbered in pairs of rows (1 over 2, then 3 over 4), not down three rows; the board has an even number of rows.
- Line height of text does not follow the ruling.
- A click on a section opens or closes it; its summary is in the right-click menu.
- Open or closed (sections and groups) is kept per device; the PC does not read or write the record's `collapsed`.

## Next

1. Try with a copy of the real `shadow-data` and sync with the iPad.
2. Try pen and touch on a real device; compare strokes with the iPad.
3. Open very large pages off the main thread, if real data shows it is needed.
