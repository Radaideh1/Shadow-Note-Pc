# Shadow Note data format (shared by every version)

All versions — web, iPad, Windows — read and write exactly this. Any field a version does not know
must be kept unchanged when the record is saved again.

## Records
There are two kinds of record, both JSON objects with a string `id` (`[A-Za-z0-9_-]{1,60}`).

### Item (the library tree)
| field | type | meaning |
|---|---|---|
| `id` | string | |
| `type` | `bag` · `group` · `book` · `section` · `page` | |
| `parentId` | string or null | bags have `null` |
| `order` | number | sort order among siblings |
| `title` | string | up to 200 characters |
| `color` | `#rrggbb` or null | |
| `collapsed` | bool | sidebar state |
| `deleted` | bool | in the Recycle bin |
| `kind` | `"pdf"` (pages only) | a page that is a PDF |
| `links` | array | page links `{id, p, b, label}` |
| `createdAt`, `updatedAt` | number | milliseconds since 1970 |
| `dev` | string | device that saved it last |

### Doc (the content of one page; same `id` as its page item)
| field | type | meaning |
|---|---|---|
| `paper` | object | `rule`, `color`, `a4`, `orient` (`p`/`l`), `margin`, `bg`; from OneNote also `gap` (exact distance between the rules) and `line` (their exact colour, used only while its lightness is within 0.5 of the page's; otherwise `color` counts) |
| `strokes` | array | ink, see below |
| `blocks` | array | text boxes `{id, x, y, w, html, fs?, lh?}` — from OneNote: `fs` = letter size where none is written (18 without it), `lh` = least line height (0 = as the font has it) |
| `images` | array | `{id, x, y, w, h, r, back, src, tpl?, keep?, lock?, name?, in?}` — `src` is a data URL. `in` = id of the text box whose words it stands in: that box's `html` has `<img data-id="x-ID" width height>` (never the data) where it goes, and this version draws it there. `x, y, w, h` are kept up to date, so a version that does not know `in` shows it at the same place; when the box no longer names it, it is an ordinary picture |
| `pdfs` | array | `{id, file, name, x, y, w, pages: [[w, h], …]}` |
| `updatedAt`, `dev` | | as above |

The template library is a doc with id `tpl-lib` (`images` with `tpl:1`, `tl` = hidden built-ins).

### Stroke
| field | type | meaning |
|---|---|---|
| `id` | string | |
| `t` | `pen` or `hl` | highlighter strokes share one layer at 38 % |
| `c` | `#rrggbb` or `auto` | `auto` = the paper's ink colour |
| `w` | number | width in page units |
| `p` | numbers | `x, y, pressure` repeated, page units |
| `s` | 1 | straight line (no smoothing) |
| `np` | 1 | ignore pressure |

Page units: 1 unit = 1 CSS pixel; an A4 page is 794 × 1123 (portrait). Normal pages are a board of
6 × 3 A4 pages.

### Text (`blocks[].html`)
Allowed tags: `b strong i em u s strike del code pre a ul ol li p div br h1 h2 h3 blockquote span sub sup
mark hr table thead tbody tr td th`. To-do: `<span class="todo" data-on="0|1">`. Page link:
`<a class="nlink" data-p="pageId" data-b="blockId">`.

A picture among the words: `<img data-id="x-ID" width="…" height="…">`, see `images`. Without a record of that id it only keeps room (for ink). It normally stands on a line of its own, with the direction and `text-align` of that line saying at which side.

Formulas are plain text, `\(LaTeX\)` in a line or `\[LaTeX\]` on a line of its own; apps that do not draw them show the LaTeX.
Several spaces in a row, and spaces at the ends of a line, are written with `&nbsp;`.

Tables are `<table dir="rtl">` (first column at the right) or without `dir`, with `<th>` for header cells. The web version keeps
only `data-id`, `dir`, `colspan` and colours, so what it would drop is written in `data-id` as well: `x-nb` on a table hides its
borders, `x-tN` gives it a width of N pixels instead of the whole box, with `mc`/`mr` (in the middle, at the right) and `iN` (N pixels
further in), as in `x-nb-t599-mc`; on a cell `x-` is followed by `ac`/`al`/`ar` (alignment), `rN` (rowspan) and `wN` (width in percent), joined by `-`.

Code is one `<pre dir="ltr">` with line breaks in it. Its language, when it is known, ends the id of the line: `data-id="ID-lg-python"`
(a short lower-case name; without it the language is guessed). Colours are never stored: each app draws its own.

## Files
Binary files (PDFs) have `{id, name, type, size}` and their bytes. A doc refers to them by `id`.

## Which copy wins
`newer(a, b)`: a wins when `a.updatedAt > b.updatedAt`, or they are equal and `a.dev > b.dev`
(string compare).

## On the iPad
```
Files › On My iPad › Shadow Note
    items/<id>.json      one item each
    docs/<id>.json       one page each
    files/<id>.bin       PDF bytes
    files/<id>.json      {id, name, type, size}
    state.json           device id, last sync revision
```

## Sync protocol (WebSocket, JSON messages)
- client → `{t:"hello", code, dev, since}` · server → `batch` messages, then `{t:"welcome", rev}`
- client → `{t:"push", items:[], docs:[], files:[{id,name,type,data(base64)}]}`
- server → `{t:"ack", done:{items,docs,files}, newer:{items,docs}, rev}`
- server → `{t:"changes", items, docs, files:[meta], rev}` when another device saved
- client → `{t:"getfile", id}` · server → `{t:"file", id, name, type, size, data}`
- wrong code → `{t:"error", msg}`
