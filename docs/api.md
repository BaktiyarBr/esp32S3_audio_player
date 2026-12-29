# Web pages, API and WebDAV

While the player is on a Wi-Fi network it serves web pages, a JSON API and a
WebDAV share of the SD card.

| What | Address |
|---|---|
| Pages | `http://walkman.local/` (`/settings`, `/eq`, `/files`, `/update`) |
| API | `http://walkman.local/api/...` |
| WebDAV | `http://walkman.local/dav/` |

Switch Wi-Fi on (Settings > Wi-Fi, or `wifi connect` on the console). The server
stops when Wi-Fi goes.

**In the `setup` mode** port 80 belongs to the Wi-Fi setup page. The pages, API
and WebDAV are then on port 8080 of the setup network:
`http://192.168.4.1:8080/`.

The device's IP address works in place of `walkman.local`.

## Who may do what

Anyone on the network can **read**: the pages, the settings (secrets show as
`***`), what is playing, the list of files, and the files themselves.

**Changing** anything (settings, equaliser, files, update) depends on the
password:

| Web password | Player on a network | Over the setup network |
|---|---|---|
| not set | refused (403) | allowed |
| set | HTTP Basic needed (401) | HTTP Basic needed (401) |

The first password is made on the player: **Settings > Web password > New**. The
player shows it once. Any user name goes with it. After that it can be changed on
the Settings page (at least 8 characters; **Remove web password** removes it) or
removed on the player. It is never sent out by the player.

Further rules, for every request:

- The `Host` header must name the player: `walkman`, `walkman.local`,
  `walkman.lan`, `walkman.home`, `walkman.home.arpa`, `walkman.fritz.box` or one
  of its addresses. Else 403. This keeps a web page on the internet from reaching
  the player under a name of its own.
- A change sent by another web page (its `Origin` or `Sec-Fetch-Site` says so) is
  refused (403).
- After 5 wrong passwords, all passwords are refused for 30 s (429). This holds
  for everyone, so a device that keeps guessing keeps you out too.
- Headers, and a body that is not an upload, have 10 s to arrive.
- One request is served at a time: a long transfer makes the others wait.

The connection is plain HTTP: someone who can listen on your network can read the
password. Use one that you use nowhere else, on a network that you trust.

## Paths

A path is a path on the card: `/Music/song.flac`. In an address each byte may be
percent-encoded. These are refused:

- `..` or `.` as a name, and names that end in a dot or a space: 400
- `\ : * ? " < > |` and control characters in a name: 400
- a name over 255 bytes, or a whole path over 511: 400
- the player's own folder `/.aka`: 403
- an existing name written otherwise than the folder lists it, such as a FAT
  short name (`SONGFI~1.FLA`) or another case of a non-ASCII letter: 404

Without a card every file request gets 503 `no card`. The file that is playing,
and the folders that hold it, cannot be replaced, moved or deleted (409).

## API

Errors are `{"error":"<text>"}` with an HTTP status. Request bodies are flat JSON
objects of at most 4 kB.

### Status

`GET /api/status`

```json
{"playing":{"state":"playing","title":"…","artist":"…","album":"…",
            "format":"FLAC 24/96","position_ms":1000,"duration_ms":200000},
 "battery":{"percent":80,"millivolts":3900,"state":"discharging"},
 "system":{"version":"1.0.0","uptime_s":120,"heap_internal":60000,
           "heap_psram":8000000,"card":{"total":64000000000,"free":32000000000}},
 "access":"password"}
```

`access` is `password`, `open` (setup network, no password) or `readonly`.
`card` is `null` without a card.

### Settings

- `GET /api/settings`: every setting as one object. Numbers for numbers and
  switches, text for text, `"***"` for a secret that is set.
- `GET /api/settings/info`: `[{"key":"volume","type":"int","min":0,"max":100,"secret":false}, …]`
- `POST /api/settings`: `{"volume":35,"gapless":0}`. All members are checked
  before the first is set. A secret sent as `"***"` is left alone.

```sh
curl -u user:PASSWORD -X POST -d '{"volume":35}' http://walkman.local/api/settings
```

### Equaliser

- `GET /api/eq`: `{"enabled":true,"preset":0,"presets":["Flat",…],"bands":[{"hz":31.0,"gain_db":0.00,"q":1.00},…]}`
- `POST /api/eq`: any of `{"enabled":false}`, `{"preset":2}`,
  `{"band":3,"gain_db":2.5,"hz":250,"q":1.4}`. Changing a band makes the preset
  Custom.

### Files

| Request | Body | Does |
|---|---|---|
| `GET /api/files/list?path=/Music` | | the folder: `{"path","total","free","entries":[{"name","dir","size","mtime"}]}` |
| `PUT /api/files/upload/Music/a.flac` | the file | 201 new, 200 replaced (`POST` works too) |
| `POST /api/files/mkdir` | `{"path":"/Music/New"}` | |
| `POST /api/files/rename` | `{"from":"/a","to":"/b"}` | 409 if `to` exists |
| `POST /api/files/delete` | `{"path":"/a"}` | a folder goes with all in it |

An upload is written beside its place and moved there when complete, so a broken
one leaves nothing and does not damage an old file of that name. It needs a
`Content-Length` below 4 GB. Some ten seconds after the last change the music
library looks for new files.

```sh
curl -u user:PASSWORD -T song.flac http://walkman.local/api/files/upload/Music/song.flac
```

### Update

The files are those of [ota.md](ota.md), made with `tools/sign_image.py`. They
are written to `/update` on the card and installed by the same code as an update
from the card: signature, board, version, rollback.

| Request | Does |
|---|---|
| `PUT /api/update/aka_walkman.bin` | the image |
| `PUT /api/update/aka_walkman.sig` | its signature |
| `POST /api/update` | installs the two just sent (202), then restarts |
| `GET /api/update` | `{"state":"idle\|installing\|done\|failed","percent":0,"result":""}` |

Files that fail a check are removed from the card again.

### `POST /api/auth`

Does nothing; answers 200 if the request may change things. The pages send it
before a large body, so that the browser asks for the password first.

## WebDAV

RFC 4918 class 1: `OPTIONS`, `PROPFIND` (depth 0 and 1), `GET`, `HEAD`, `PUT`,
`DELETE`, `MKCOL`, `MOVE`, `COPY`. There are no locks and no `PROPPATCH`.
`PUT` needs a `Content-Length`: a client that sends in pieces (the macOS Finder
does) gets 411.

- **iPhone:** Files > ⋯ > Connect to Server > `http://walkman.local/dav/`. Choose
  *Registered User* and enter the web password to copy files onto the player.
- **rclone:** `rclone copy song.flac :webdav:/Music --webdav-url http://walkman.local/dav/ --webdav-user user --webdav-pass "$(rclone obscure PASSWORD)"`
- **davfs2:** `mount -t davfs http://walkman.local/dav/ /mnt/walkman`, with
  `use_locks 0` in `davfs2.conf`.

## Screen looks: `aka_look.h`

For firmware code, not for clients of the player. `components/aka_ui/include/aka_look.h` is the
kit that draws every screen in the look the user chose, Cassette or Loud type. A screen says what
it shows; the kit draws it, scrolls text that is too long and asks for the draws that its
animations need.

| Call | Draws |
|---|---|
| `aka_look_rows(list)` | A list; `list->row` gives the label and value of a row by its index |
| `aka_look_notice(icon, title, text)` | A message or a state |
| `aka_look_confirm(title, text)` | A yes or no question; the keys are the screen's |
| `aka_look_progress(title, hint, percent)` | Something that runs |
| `aka_look_letter(letter)` | One letter over the whole screen, as a long list jumps |
| `aka_look_picker(text, letters, selected)` | Text entry |
| `aka_look_toast(text)` | A short message over what is drawn (`aka_ui_toast()` shows one for a while) |
| `aka_look_poster(x, y, width, height, text)` | Lines that each fill the width of a box |
| `aka_look_icon(x, y, icon, ink)` | A 21 x 21 pixel icon |

`aka_look()` and `aka_look_set()` read and change the look, `aka_look_motion_set()` the motion
setting, and `aka_ui_may_move()` says whether pictures may move now. The draw calls are for a
screen's draw callback only.

Example, a list screen:

```c
#include "aka_look.h"
#include "aka_ui_widgets.h"

static const char *const NAMES[] = {"Morning", "Evening", "Night"};
static aka_list_t list; // count and selection, moved by the knob

static void on_enter(void)
{
    list = aka_list_init(NAMES, 3, 3, AKA_LCD_FONT_6X8);
}

static aka_look_row_t row(int index, void *ctx)
{
    (void)ctx;
    return (aka_look_row_t){.label = NAMES[index]};
}

static void draw(void)
{
    aka_look_rows(&(aka_look_list_t){
        .count = list.count,
        .selected = aka_list_selected(list),
        .row = row,
    });
}
```
