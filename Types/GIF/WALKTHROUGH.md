# Types/GIF walkthrough

This document explains the GIF type plugin in plain language, file by file, so the implementation can be defended orally. The plugin follows the same layout as `Types/JPG`, `Types/BMP`, and `Types/ICO`.

GView opens a file, asks every type plugin `Validate(buf, extension)`, and if the GIF plugin accepts the bytes it creates a `GIFFile`, then calls `PopulateWindow()`. That function parses the file, registers the Image Viewer and Buffer Viewer, and adds two panels.

---

## 1. What a GIF file looks like

A GIF is a byte stream with this order:

1. **Header** — 6 ASCII bytes: `GIF87a` or `GIF89a`.
2. **Logical Screen Descriptor (LSD)** — 7 bytes: canvas width, canvas height, a packed flags byte, background color index, pixel aspect ratio.
3. **Global Color Table (optional)** — if bit 7 of the packed byte is set, `3 * 2^(N+1)` bytes of RGB triples follow. `N` is the low 3 bits of the packed byte.
4. **Blocks**, repeated until the trailer:
   - `0x2C` **Image Descriptor** — one frame rectangle, optional local palette, LZW pixels.
   - `0x21` **Extension** — a label byte, then data:
     - `0xF9` Graphic Control Extension (delay, disposal, transparency)
     - `0xFE` Comment
     - `0xFF` Application (Netscape loop count lives here)
     - `0x01` Plain Text
     - any other label is skipped safely
   - `0x3B` **Trailer** — end of file.
5. Extension and image payloads are stored as **sub-blocks**: a length byte `1..255`, that many data bytes, repeated until a length byte of `0`.

All multi-byte integers in GIF are little-endian.

---

## 2. Directory layout

```
Types/GIF/
  CMakeLists.txt          include(type) + create_type(GIF), same as JPG/BMP/ICO
  WALKTHROUGH.md          this document
  include/gif.hpp         structs and the GIFFile class
  include/stb_image.h     vendored MIT/public-domain decoder (Sean Barrett)
  src/CMakeLists.txt      lists the .cpp files compiled into libGIF.tpl
  src/gif.cpp             plugin entry points (Validate, PopulateWindow, ...)
  src/GIFFile.cpp         Parse(), Decode(), LoadImageToObject()
  src/PanelInformation.cpp
  src/PanelFrames.cpp     list panel with Enter=GoTo and F9=Select, like ICO
  src/stb_image_impl.cpp  compiles stb_image once
  tests/test_gif.cpp      automated tests
  tests/run_tests.sh      builds and runs those tests
```

The root `CMakeLists.txt` contains `add_subdirectory(Types/GIF)` next to the other image types.

---

## 3. `include/gif.hpp`

This header is the plugin's public surface inside the `.tpl` library.

- `PANEL_KEYS` is the same `StandardPanelKeys` object ICO uses. It registers F9 as Select.
- Constants such as `GIF_IMAGE_SEPARATOR` (`0x2C`) name the GIF markers so the parser does not use magic numbers without a label.
- Safety caps (`MAX_GIF_FRAMES`, `MAX_GIF_DIMENSION`, ...) stop a hostile file from allocating unbounded memory or looping forever.
- `LogicalScreen` stores the 7-byte LSD exactly as it appears on disk.
- `Block` is one colored zone for the Buffer Viewer: offset, size, and a short name (`Header`, `Frame #1`, ...).
- `Frame` is one image: file offset/size, rectangle, delay, disposal, transparency, interlace, local palette size.
- `GIFFile` inherits `TypeInterface` (every type plugin does) and `ImageViewer::LoadImageInterface` (every image plugin does). It owns the parsed metadata, the warning list, and the decoded `AppCUI::Graphics::Image` frames.
- `Parse()` walks the bytes. `Decode()` asks stb_image for pixel matrices. `Update()` is the GView hook that reads `obj->GetData()` and calls both.
- `LoadImageToObject(img, index)` is the Image Viewer callback. ICO does the same thing for each icon.
- `Panels::Information` and `Panels::Frames` are the two tab pages.

Pixel layout, verified in `AppCUI/AppCUI/include/AppCUI.hpp`:

```cpp
struct Pixel {
    union {
        uint32 ColorValue;
        struct { uint8 Blue, Green, Red, Alpha; };
    };
    Pixel(uint8 red, uint8 green, uint8 blue); // sets Alpha = 255
};
```

So AppCUI stores **BGRA**. The constructor takes `(red, green, blue)`. After decoding we also copy the alpha byte, because GIF transparency produces alpha 0.

---

## 4. `src/gif.cpp` — plugin entry points

`GVIEW_PLUGIN_ENTRY_POINTS` is the macro every type plugin uses. On a normal desktop build it expands to `extern "C"` so GView can `dlopen` `libGIF.tpl`.

### `Validate`

GView calls this with the first bytes of the file. The function returns true only when those bytes are `GIF87a` or `GIF89a`. It does not parse the rest of the file. That is the same style as BMP checking `BM` and ICO checking its magic.

### `CreateInstance`

Returns `new GIF::GIFFile()`. GView owns the object and stores it as the window's content type.

### `CreateImageView`

Creates `ImageViewer::Settings`, sets the load callback to this `GIFFile`, then calls `settings.AddImage(offset, size)` once per parsed frame. That is exactly how ICO registers each icon. The Image Viewer later calls `LoadImageToObject(img, index)` when the user changes frame.

If a file has no frames (truncated after the header), the plugin still adds one image covering the whole file so the viewer has something to open.

### `CreateBufferView`

Creates `BufferViewer::Settings` and adds one color zone per parsed block:

| Block                         | Color   |
|-------------------------------|---------|
| Header / Logical Screen / Trailer | Magenta |
| Global Color Table            | Olive   |
| Extensions                    | Teal    |
| Frames / image descriptors    | Yellow  |

The first nine frames also get bookmarks 1–9, like ICO. `GetSelectionZoneInterfaceFromViewerCreation` stores the zone interface so the type can answer `GetSelectionZone()`.

### `PopulateWindow`

This is the function GView calls after the plugin is chosen:

1. `gif->Update()` — parse + decode.
2. Image Viewer, then Buffer Viewer (ICO order).
3. Information panel, then Frames panel.

### `UpdateSettings`

Writes the plugin's INI keys:

- `Pattern` = `magic:47 49 46 38 37 61` and `magic:47 49 46 38 39 61` (the ASCII bytes of `GIF87a` and `GIF89a`)
- `Priority` = 1
- `Description` = `GIF image file (*.gif)`

GView's magic matcher reads those hex bytes, same as JPG's `magic:FF D8`.

### `RegisterPlugin`

Empty, like JPG and ICO. BMP registers HDF predicates; GIF does not need that for this assignment. The export is still required so `GVIEW_STATIC_PLUGINS` / static linking can find the plugin.

---

## 5. `src/GIFFile.cpp` — parser and decoder

### Bounds-checked reader

The anonymous namespace at the top of the file contains a tiny `Reader`:

- `ReadU8` / `ReadU16` / `ReadBytes` / `Skip` all fail if fewer bytes remain than requested. The reader stores the buffer length as `size_t`, matching `BufferView::GetLength()`.
- `SkipSubBlocks` walks the GIF sub-block chain. Each step consumes at least the length byte, so a hostile file cannot make the loop spin without advancing. If a sub-block claims more bytes than remain, the function returns false.

Every field in `Parse()` is read through this reader. There is no raw pointer arithmetic on unchecked offsets.

### `GIFFile::Parse`

1. Reset all stored metadata.
2. Require at least 13 bytes (6 header + 7 LSD).
3. Check the signature and copy `87a` or `89a` into `version`.
4. Read width, height, packed flags, background index, aspect ratio.
5. If the global-color-table flag is set, skip `3 * 2^(sizeBits+1)` bytes and record the table offset/size.
6. Loop over blocks:
   - **Trailer `0x3B`**: record it and stop.
   - **Image `0x2C`**: read left, top, width, height, packed flags. If a Graphic Control Extension was seen just before this image, copy delay / disposal / transparency onto the frame (that is how GIF attaches GCE to the next image). Skip the local color table if present, read the LZW minimum code size, skip the image-data sub-blocks, then push a `Frame` and a `Block`.
   - **Extension `0x21`**:
     - `0xF9`: must be 4 data bytes + terminator. Save as "pending GCE".
     - `0xFE`: concatenate comment sub-blocks into `comments`.
     - `0xFF`: read the 11-byte application header. If the identifier is `NETSCAPE2.0` or `ANIMEXTS1.0` and the first data sub-block starts with `1`, bytes 1–2 are the little-endian loop count.
     - `0x01`: skip the 12-byte plain-text header and the following sub-blocks.
     - anything else: skip sub-blocks.
   - any other marker: record a warning and stop.
7. If the trailer or frames are missing, add a warning. The function still returns true after a successful signature so GView can show whatever was recovered.

Zero width/height, oversized canvas, illegal LZW code size, truncation, and missing trailer become entries in `warnings`. They never throw and never read past the buffer.

### `GIFFile::Decode`

This is the 3rd-party call the assignment asks for.

```cpp
stbi_load_gif_from_memory(bytes, length, &delays, &width, &height, &count, &comp, 4);
```

`stb_image` (Sean Barrett) is dual-licensed MIT / public domain. We use the MIT option. The full license text is at the end of `include/stb_image.h`.

What stb_image does for us, which we then hand to AppCUI:

- LZW decompression
- interlacing (the four GIF passes)
- local palettes overriding the global palette
- Graphic Control transparency (transparent pixels get alpha 0)
- disposal methods when composing each frame onto the logical screen
- returns `count` frames, each `width * height * 4` bytes in **RGBA** order

The plugin then:

1. Rejects a zero or huge canvas, and a buffer longer than `INT_MAX`, before calling the decoder (`STBI_MAX_DIMENSIONS` is also set to 8192 in `stb_image_impl.cpp`).
2. For each frame, `Image::Create(width, height)` allocates the AppCUI pixel matrix.
3. For each pixel, `Pixel(r, g, b)` writes BGRA, then `Alpha` is copied from the decoder.
4. Frees the stb buffers with `stbi_image_free`.

`Update()` copies the file through GView's `DataCache` (same pattern as JPG/BMP `LoadImageToObject`) and calls `Parse` then `Decode`.

`LoadImageToObject` returns the already-decoded frame `index` by assigning it to the `Image&` the viewer passed in.

---

## 6. `src/stb_image_impl.cpp` and `include/stb_image.h`

`stb_image.h` is a header-only library. One `.cpp` file must define `STB_IMAGE_IMPLEMENTATION` before including it. That is `stb_image_impl.cpp`.

Defines used:

- `STBI_ONLY_GIF` — do not compile JPEG/PNG/BMP loaders we do not need
- `STBI_NO_STDIO` — decode from memory only, which matches GView's buffer model
- `STBI_MAX_DIMENSIONS 8192` — reject absurd canvases

The CMake file compiles this one translation unit with warnings turned off, because the vendored header is not written in GView's warning style. The rest of the plugin is compiled with the normal GView flags.

---

## 7. `src/PanelInformation.cpp`

Same structure as the JPG/BMP/ICO information panel: a `ListView` of Field/Value rows, plus an issues list.

Rows shown:

- file size
- GIF version (`GIF87a` / `GIF89a`)
- canvas width × height
- global color table size, or "None"
- color resolution (`((packed >> 4) & 7) + 1` bits)
- sort flag
- background color index
- pixel aspect ratio (`0` means unspecified; otherwise the GIF formula is `(N+15)/64`)
- frame count
- loop count (0 means loop forever, Netscape convention)
- total duration in milliseconds (`delay` is stored in centiseconds, so multiply by 10)
- whether the trailer is present
- each comment string

Parse warnings appear in the issues list under the general list. If there are no warnings, the issues list is hidden, matching the other image plugins.

---

## 8. `src/PanelFrames.cpp`

This is the ICO Directories panel, adapted to GIF frames.

Columns: frame number, offset, size, left, top, width, height, delay, disposal, transparency, interlace.

Each row stores a pointer to the `Frame` with `SetData<GIF::Frame>`.

- **Enter** or double-click: `win->GetCurrentView()->GoTo(frame.offset)`
- **F9**: `win->GetCurrentView()->Select(frame.offset, frame.size)`

`OnUpdateCommandBar` publishes those two commands, same as ICO.

Disposal values shown to the user:

| Value | Meaning                         |
|-------|---------------------------------|
| 0     | Unspecified                     |
| 1     | Keep (do not dispose)           |
| 2     | Restore to background           |
| 3     | Restore to previous             |

---

## 9. How the Image Viewer gets pixels

1. User opens `animation.gif`.
2. GIF plugin `Validate` sees `GIF89a`.
3. `PopulateWindow` → `Update` → `Parse` finds N frames → `Decode` builds N `Image` objects.
4. `CreateImageView` calls `AddImage` N times.
5. Image Viewer asks `LoadImageToObject(img, 0)` for the first frame, then `index = 1, 2, ...` as the user steps through frames.
6. Each returned `Image` is a fully composed logical-screen canvas, not a raw sub-rectangle. Transparency and disposal have already been applied by stb_image.

---

## 10. Tests

`tests/run_tests.sh` compiles `test_gif.cpp` together with `GIFFile.cpp` and the stb implementation, links the already-built `libGViewCore` and `libAppCUI`, and runs the binary.

The test file contains a tiny GIF writer (literal-only LZW) so the suite does not depend on external image tools. It checks:

- GIF87a 2×2, exact BGRA/RGBA pixels
- GIF89a animation with delays, transparency, Netscape loop count, comment
- disposal method 2 (restore to background) and disposal method 3 (restore to previous)
- interlaced frame, exact pixels
- local color table overriding the global color table
- canvas larger than `MAX_GIF_DIMENSION`
- truncated, zero-dimension, bad LZW, missing trailer, and garbage inputs (must not crash)

Set `GIF_TEST_SANITIZE=1` to rebuild the same tests with ASan and UBSan.

---

## 11. Questions a professor is likely to ask

**Why not use `Image::Create(buffer)` like JPG/BMP?**  
AppCUI's `Image::Create(const uint8*, size)` only recognizes PNG, BMP, and JPEG magic. GIF is not handled there, so the plugin must decode GIF itself and fill an `Image` with `Create(width, height)` + pixels.

**Why parse the file ourselves if stb_image already decodes it?**  
stb_image gives pixels. GView also needs offsets, sizes, comments, loop count, and Buffer Viewer zones. Those come from the bounds-checked parser.

**Why is a Graphic Control Extension stored on the *next* image?**  
That is the GIF rule: GCE applies to the following Image Descriptor (or Plain Text block). The parser keeps a "pending GCE" and copies it when `0x2C` is seen.

**What is the pixel format?**  
Decoder output is RGBA. AppCUI `Pixel` is BGRA in memory. We convert with `Pixel(r, g, b)` and then set `Alpha`.

**What happens on a truncated file?**  
Every read checks remaining length. The parser records a warning, keeps the blocks it already understood, and returns. The decoder may fail; `LoadImageToObject` then returns false and GView simply does not show a frame.

**License of the decoder?**  
`stb_image.h` v2.34, MIT license text included in the file (alternative A). Compatible with GView's MIT `LICENSE`.
