# PNG Type Plugin — Defense Walkthrough

This document explains every file of `Types/PNG` so you can walk a teacher through the plugin line by line. The plugin follows the same layout as `Types/JPG`, `Types/BMP`, and `Types/ICO`.

GView opens a file, asks every type plugin `Validate(...)`, and if this plugin says yes it calls `CreateInstance()` and then `PopulateWindow(...)`. From that point the plugin owns the parsed PNG and fills the Image Viewer, the Buffer Viewer, and two panels.

---

## 1. What a PNG file looks like on disk

A PNG file is a **signature** followed by a sequence of **chunks**.

### 1.1 Signature (8 bytes)

| Offset | Bytes                         | Meaning                                      |
|--------|-------------------------------|----------------------------------------------|
| 0      | `89 50 4E 47 0D 0A 1A 0A`     | PNG magic. `50 4E 47` is ASCII `"PNG"`.      |

`Validate` and `UpdateSettings` both use this exact pattern. The first byte is `0x89` so a text editor does not treat the file as plain text. The `0D 0A` / `1A` / `0A` bytes catch accidental CR/LF conversion.

### 1.2 Chunk layout

Every chunk is:

```
+------------+------------+------------------+------------+
| length (4) | type (4)   | data (length)    | CRC (4)    |
| big-endian | ASCII name | payload          | big-endian |
+------------+------------+------------------+------------+
```

- **length** is the size of `data` only. It does **not** include the type or the CRC. The PNG specification caps it at `0x7FFFFFFF`.
- **type** is four ASCII letters. Uppercase first letter = **critical** (`IHDR`, `PLTE`, `IDAT`, `IEND`). Lowercase first letter = **ancillary** (`tEXt`, `pHYs`, …).
- **CRC-32** is the IEEE CRC used by zlib/PNG, computed over `type + data` (not over the length field).

A well-formed file looks like:

```
[signature] [IHDR] [optional ancillary / PLTE] [IDAT ...] [IEND]
```

The parser **stops at IEND**. A zero-length chunk that is not IEND is legal (for example an empty `tEXt`) and must **not** stop the walk. Bytes after IEND are trailing data and are reported as an issue.

---

## 2. Files in this plugin

| File | Role |
|------|------|
| `CMakeLists.txt` | Calls `include(type)` and `create_type(PNG)`, then links libpng + zlib and builds `PNGTests`. |
| `src/CMakeLists.txt` | Lists the `.cpp` files that become `libPNG.tpl`. |
| `include/png.hpp` | Constants, `Chunk` / `TextEntry` structs, `PNGFile` class, panel classes. |
| `src/png.cpp` | Plugin entry points and viewer setup. |
| `src/PNGFile.cpp` | Parser, CRC, metadata, image decode. |
| `src/PanelInformation.cpp` | Information panel. |
| `src/PanelChunks.cpp` | Chunks list panel (same idea as ICO’s Directories panel). |
| `tests/tests_png.cpp` | Automated tests. |
| `WALKTHROUGH.md` | This document. |

The root `CMakeLists.txt` has `add_subdirectory(Types/PNG)` next to `Types/JPG`. Without that line the plugin is never built.

---

## 3. `include/png.hpp`

### 3.1 Constants

```cpp
constexpr uint8 SIGNATURE[8] = { 0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A };
constexpr uint32 CHUNK_OVERHEAD = 12;          // 4 length + 4 type + 4 CRC
constexpr uint32 MAX_CHUNK_LENGTH = 0x7FFFFFFF;
constexpr uint32 MAX_TEXT_OUTPUT_SIZE = 1024 * 1024;
constexpr uint32 MAX_PNG_DIMENSION = 16384;
```

`MatchesSignature` returns false when the buffer is shorter than 8 bytes, then compares the first 8 bytes with `memcmp`. That is the whole of `Validate`.

### 3.2 `struct Chunk`

One parsed chunk:

- `offset` — file offset of the length field (what the Chunks panel jumps to).
- `length` — payload size from the file.
- `type[5]` — four letters plus a terminating `'\0'` so we can print it.
- `storedCrc` / `computedCrc` / `crcValid`.
- `truncated` — header or payload ran past the end of the file.
- `critical` — first letter is uppercase.
- `detail` — short human text for the panel (`"2 x 2, 8-bit RGB"`).

### 3.3 `class PNGFile`

`PNGFile` inherits two interfaces, same as `JPGFile`:

1. `TypeInterface` — GView type plugin (`GetTypeName`, `UpdateKeys`, smart-assistant JSON, selection zones).
2. `View::ImageViewer::LoadImageInterface` — `LoadImageToObject`, called by the Image Viewer.

Public fields hold everything the panels need: chunk list, text list, issues list, IHDR fields, and decoded ancillary metadata (`gAMA`, `sRGB`, `pHYs`, `tIME`, …).

Important methods:

- `Parse(BufferView)` — the real parser. Tests call this directly.
- `Update()` — reads the whole file from GView’s `DataCache` and calls `Parse`.
- `DecodeToImage` — turns PNG bytes into `AppCUI::Graphics::Image`.
- `LoadImageToObject` — Image Viewer callback; loads the file and calls `DecodeToImage`.

`UpdateKeys` registers `PANEL_KEYS` so F9 (“Select”) works in the Chunks panel, matching ICO.

---

## 4. `src/png.cpp` — plugin entry points

GView loads `libPNG.tpl` and looks up C symbols inside `GVIEW_PLUGIN_ENTRY_POINTS`.

### 4.1 `Validate`

```cpp
return PNG::MatchesSignature(buf);
```

If the first 8 bytes are the PNG signature, GView treats the file as PNG. We do **not** require a perfect IHDR here: a truncated PNG should still open so the Information panel can show the issues.

### 4.2 `CreateInstance`

```cpp
return new PNG::PNGFile();
```

GView stores this object on the opened file. Later `PopulateWindow` retrieves it with `GetContentType<PNG::PNGFile>()`.

### 4.3 `PopulateWindow`

Order of work, same as JPG/ICO:

1. `png->Update()` — parse the file.
2. `CreateImageView` — Image Viewer is the first (smart) viewer.
3. `CreateBufferView` — hex Buffer Viewer with colored zones.
4. Add **Information** and **Chunks** panels.

### 4.4 `CreateImageView`

```cpp
settings.SetLoadImageCallback(...);
settings.AddImage(0, fileSize);
win->CreateViewer(settings);
```

One image covering the whole file. The viewer later calls `LoadImageToObject(img, 0)`.

### 4.5 `CreateBufferView`

Zones:

1. Bytes 0–7: `"PNG Signature"` (magenta).
2. Each chunk: `"IHDR #0"`, `"IDAT #3"`, … alternating teal / yellow.
3. If IEND was found and extra bytes remain: `"Trailing data"` (red).

If a chunk is truncated, the zone is clipped to the real file size so we never paint past EOF.

Bookmarks 1–9 jump to the first nine chunks.

`GetSelectionZoneInterfaceFromViewerCreation` stores the zone list on `png->selectionZoneInterface`, which `GetSelectionZonesCount` / `GetSelectionZone` expose to GView.

### 4.6 `UpdateSettings`

```cpp
sect["Pattern"]     = "magic:89 50 4E 47 0D 0A 1A 0A";
sect["Priority"]    = 1;
sect["Description"] = "PNG image file (*.png)";
```

Same priority as JPG/BMP. The magic string is what GView’s type matcher uses together with `Validate`.

### 4.7 `RegisterPlugin`

Empty, like JPG and ICO. BMP registers HDF predicates; PNG does not need that for this assignment.

---

## 5. `src/PNGFile.cpp` — parser (the important part)

Lab 2 rule: **every read is bounds-checked**. A hostile file must never crash, hang, or read past the buffer.

### 5.1 Helpers

- `ReadU32BE` — reads 4 bytes only if `offset + 4` is inside the buffer. PNG integers are big-endian, so byte 0 is the high byte.
- `IsAsciiLetter` — chunk types must be `A–Z` / `a–z`.
- `InflateZlib` — decompresses `zTXt` / compressed `iTXt`. Output is capped at 1 MiB. If inflate would grow past the cap, we abort and report an issue (zip-bomb defense).
- `FindNull` — finds a `0x00` separator without scanning past `length`.

### 5.2 `PNGFile::Parse`

Reset all fields, then:

1. Empty / `< 8` bytes / bad signature → issue and return false.
2. `offset = 8`.
3. Loop while `offset < size` and IEND has not been seen:
   - If IEND was already stored and bytes remain → `"Trailing data after IEND"` and stop.
   - If fewer than 12 bytes remain → `"Truncated chunk header"` and stop.
   - Read length. If `length > 0x7FFFFFFF` → issue and stop. This also rejects `0xFFFFFFFF` and `0x80000000`.
   - **Overflow-safe size check:**  
     `if (length > size - offset - 12) truncated`.  
     We never compute `offset + 12 + length` as a single addition that could wrap.
   - Read type, payload, CRC.
   - `computedCrc = crc32(0, type+data, 4+length)` (zlib). Compare with the stored big-endian CRC.
   - First chunk should be IHDR. PLTE should not follow IDAT. IDAT chunks should be consecutive.
   - `ParseKnownChunk` fills metadata.
   - `offset += 12 + length`.
   - If the type is IEND, record trailing bytes if any, then **break**. We do **not** stop on a zero-length non-IEND chunk.
4. After the loop: missing IHDR, missing IEND, palette without PLTE, missing IDAT.

`Parse` returns `hasIHDR`. The window still opens when `Update` is called; issues are shown in the panel.

### 5.3 IHDR (must be 13 bytes)

| Bytes | Field |
|-------|--------|
| 0–3   | Width |
| 4–7   | Height |
| 8     | Bit depth |
| 9     | Color type: 0 gray, 2 RGB, 3 palette, 4 gray+alpha, 6 RGBA |
| 10    | Compression (must be 0) |
| 11    | Filter method (must be 0) |
| 12    | Interlace: 0 none, 1 Adam7 |

Illegal width/height/bit-depth/color-type combinations become issues. Width or height above `MAX_PNG_DIMENSION` (16384) is also an issue. We still keep the values so the panel can show what the file claimed.

### 5.4 Other chunks

| Type | What we store |
|------|----------------|
| `PLTE` | Entry count = length / 3. Length must be a multiple of 3 and ≤ 768. |
| `IDAT` | Count of IDAT chunks. Pixel decode is done later by libpng. |
| `IEND` | Marks end of image. Length should be 0. |
| `tRNS` | Transparency. Palette images should already have PLTE. |
| `gAMA` | 4-byte gamma × 100000. |
| `cHRM` | Must be 32 bytes. |
| `sRGB` | 1-byte rendering intent (0–3). |
| `iCCP` | Profile name, then compression method, then compressed profile. |
| `pHYs` | Pixels per unit X/Y + unit. Unit 1 = meter, so DPI = value × 0.0254. |
| `sBIT` | Significant bits. |
| `bKGD` | Background; layout depends on color type. |
| `hIST` | Histogram; needs PLTE; length multiple of 2. |
| `sPLT` | Suggested palette name. |
| `tIME` | Year (2 bytes), month, day, hour, minute, second. |
| `tEXt` | `keyword \0 text` (Latin-1). |
| `zTXt` | `keyword \0 method compressed`. Inflate with the 1 MiB cap. |
| `iTXt` | `keyword \0 flag method language \0 translated \0 text`. Inflate if flag is 1. |
| anything else | Kept as `"Unknown/private chunk"`. The file still parses. |

### 5.5 CRC-32

PNG uses the same CRC-32 as zlib (`crc32`). For each chunk we CRC the 4 type bytes plus the payload and compare with the 4 CRC bytes in the file. A mismatch is an issue; parsing continues so the rest of the file can still be inspected.

### 5.6 `DecodeToImage` / `LoadImageToObject`

AppCUI’s `Image::Create(buffer)` can already decode PNG, but its loader does not request BGRA and always copies `width * height * sizeof(Pixel)` bytes. That is unsafe for RGB (3 bytes/pixel) files and swaps red/blue for RGBA.

This plugin therefore calls **libpng directly**:

1. `png_image_begin_read_from_memory`
2. set `image.format = PNG_FORMAT_BGRA` (matches `Pixel`: Blue, Green, Red, Alpha)
3. reject a zero canvas or a width/height above `MAX_PNG_DIMENSION`
4. `img.Create(width, height)`
5. `png_image_finish_read` into `img.GetPixelsBuffer()`

That path handles grayscale, palette, alpha, 16-bit, and Adam7. On WebAssembly libpng is not linked, so we fall back to `img.Create(buf)`. AppCUI’s WebAssembly build stubs PNG decoding and returns failure, so that fallback cannot over-read RGB pixels.

`LoadImageToObject` copies the file the same way JPG/BMP do (`GetEntireFile`, or `CopyEntireFile` if the cache cannot give a contiguous view).

---

## 6. Panels

### 6.1 Information (`PanelInformation.cpp`)

A two-column ListView (`Field` / `Value`) shows:

- file size
- IHDR: width, height, bit depth, color type, compression, filter, interlace
- chunk count, IDAT count, PLTE, IEND, trailing bytes
- pHYs (including DPI and aspect ratio), gAMA, sRGB intent, tIME, iCCP, bKGD
- every decoded text pair (`tEXt` / `zTXt` / `iTXt`)

A second ListView lists `png->issues` (CRC errors, missing IHDR/IEND, truncation, …). If there are no issues, that list is hidden and the general list fills the panel.

### 6.2 Chunks (`PanelChunks.cpp`)

Modeled on `Types/ICO/src/PanelDirectories.cpp`.

Columns: Index, Type, Kind (Critical/Ancillary), Offset, Length, CRC (`OK` / `BAD` / `Trunc`), Detail.

- **Enter** or double-click → `GoTo(chunk.offset)` in the current viewer.
- **F9** → `Select(chunk.offset, chunk size)` so the Buffer Viewer highlights that chunk.

The row stores the chunk index with `SetData<uint32>`.

---

## 7. How to answer typical defense questions

**How does GView know this is a PNG?**  
`Validate` checks the 8-byte signature. `UpdateSettings` also registers `magic:89 50 4E 47 0D 0A 1A 0A`.

**Where is the width stored?**  
In IHDR, first 4 payload bytes, big-endian. `ParseIHDR` rebuilds the `uint32` with shifts.

**Why check `length > 0x7FFFFFFF`?**  
The PNG spec forbids larger lengths. Values such as `0xFFFFFFFF` are a classic way to overflow a naïve `offset + length` check.

**Why subtract instead of add when checking sizes?**  
`offset + 12 + length` can wrap around on 32-bit or even 64-bit math if length is huge. `length > size - offset - 12` cannot wrap if we already know `size - offset >= 12`.

**Why not stop at the first zero-length chunk?**  
The Dropper plugin does that as a heuristic. A real parser must continue until IEND. An empty `tEXt` is valid.

**What if CRC is wrong?**  
We record `"CRC mismatch in XXXX chunk at offset N"`, keep the chunk in the list, and continue.

**How is the picture shown?**  
Image Viewer calls `LoadImageToObject`, which decodes with libpng into an AppCUI `Image` in BGRA order.

**How do the panels talk to the viewer?**  
Chunks panel holds a `Reference<WindowInterface>` and calls `win->GetCurrentView()->GoTo` / `Select`.

---

## 8. Tests

`PNGTests` builds real PNGs with libpng (RGB, RGBA, gray, gray+alpha, palette+tRNS, 16-bit RGB, Adam7, metadata) and checks parser fields plus decoded pixels, including BGRA channel order.

Hostile cases: empty, short, bad signature, truncated header/payload, lengths `0xFFFFFFFF` and `0x80000000`, bad CRC, missing IHDR, missing IEND, zero-length ancillary chunk, trailing bytes, zero dimensions, dimensions above `MAX_PNG_DIMENSION`, random fuzz. The requirement is: **no crash, no hang, issues reported**.
