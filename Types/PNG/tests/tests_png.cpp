#include "png.hpp"

#include <png.h>
#include <zlib.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace GView::Type::PNG;

static int gPassed = 0;
static int gFailed = 0;

#define CHECK_TEST(cond, name)                                                                                                                                 \
    do {                                                                                                                                                       \
        if (cond) {                                                                                                                                            \
            gPassed++;                                                                                                                                         \
            std::printf("PASS  %s\n", name);                                                                                                                   \
        } else {                                                                                                                                               \
            gFailed++;                                                                                                                                         \
            std::printf("FAIL  %s\n", name);                                                                                                                   \
        }                                                                                                                                                      \
    } while (0)

struct MemoryPng {
    std::vector<uint8> bytes;
};

static void PngWrite(png_structp png, png_bytep data, png_size_t length)
{
    auto* mem = static_cast<MemoryPng*>(png_get_io_ptr(png));
    mem->bytes.insert(mem->bytes.end(), data, data + length);
}

static void PngFlush(png_structp)
{
}

struct EncodedPng {
    std::vector<uint8> bytes;
    uint32 width{ 0 };
    uint32 height{ 0 };
    int colorType{ 0 };
};

static EncodedPng EncodePng(
      uint32 width,
      uint32 height,
      int colorType,
      int bitDepth,
      const std::vector<uint8>& pixels,
      bool interlaced,
      const std::vector<png_color>& palette,
      const std::vector<uint8>& paletteAlpha,
      bool addMetadata)
{
    EncodedPng out;
    out.width     = width;
    out.height    = height;
    out.colorType = colorType;

    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    png_infop info  = png_create_info_struct(png);
    MemoryPng mem;
    png_set_write_fn(png, &mem, PngWrite, PngFlush);

    png_set_IHDR(
          png,
          info,
          width,
          height,
          bitDepth,
          colorType,
          interlaced ? PNG_INTERLACE_ADAM7 : PNG_INTERLACE_NONE,
          PNG_COMPRESSION_TYPE_DEFAULT,
          PNG_FILTER_TYPE_DEFAULT);

    if (colorType == PNG_COLOR_TYPE_PALETTE)
        png_set_PLTE(png, info, palette.data(), (int) palette.size());
    if (!paletteAlpha.empty())
        png_set_tRNS(png, info, paletteAlpha.data(), (int) paletteAlpha.size(), nullptr);

    png_time tIME{};
    png_color_16 bkgd{};
    if (addMetadata) {
        png_set_gAMA(png, info, 0.45455);
        png_set_sRGB_gAMA_and_cHRM(png, info, PNG_sRGB_INTENT_PERCEPTUAL);
        png_set_pHYs(png, info, 2835, 2835, PNG_RESOLUTION_METER); // ~72 DPI
        tIME.year   = 2026;
        tIME.month  = 12;
        tIME.day    = 24;
        tIME.hour   = 1;
        tIME.minute = 2;
        tIME.second = 3;
        png_set_tIME(png, info, &tIME);

        if (colorType == PNG_COLOR_TYPE_RGB || colorType == PNG_COLOR_TYPE_RGB_ALPHA) {
            bkgd.red   = 10;
            bkgd.green = 20;
            bkgd.blue  = 30;
            png_set_bKGD(png, info, &bkgd);
        }

        png_text texts[3]{};
        char key0[]          = "Title";
        char val0[]          = "Sample";
        char key1[]          = "Comment";
        char val1[]          = "Compressed comment";
        char key2[]          = "Author";
        char val2[]          = "GView";
        char lang[]          = "en";
        char trans[]         = "Author";
        texts[0].compression = PNG_TEXT_COMPRESSION_NONE;
        texts[0].key         = key0;
        texts[0].text        = val0;
        texts[1].compression = PNG_TEXT_COMPRESSION_zTXt;
        texts[1].key         = key1;
        texts[1].text        = val1;
        texts[2].compression = PNG_ITXT_COMPRESSION_NONE;
        texts[2].key         = key2;
        texts[2].text        = val2;
        texts[2].lang        = lang;
        texts[2].lang_key    = trans;
        png_set_text(png, info, texts, 3);
    }

    png_write_info(png, info);

    int channels = 1;
    if (colorType == PNG_COLOR_TYPE_RGB)
        channels = 3;
    else if (colorType == PNG_COLOR_TYPE_RGB_ALPHA)
        channels = 4;
    else if (colorType == PNG_COLOR_TYPE_GRAY_ALPHA)
        channels = 2;
    const uint32 stride = width * (uint32) channels * (uint32) ((bitDepth == 16) ? 2 : 1);

    std::vector<png_bytep> rows(height);
    for (uint32 y = 0; y < height; y++)
        rows[y] = const_cast<png_bytep>(pixels.data() + y * stride);

    if (interlaced) {
        const int passes = png_set_interlace_handling(png);
        for (int pass = 0; pass < passes; pass++)
            png_write_rows(png, rows.data(), height);
    } else {
        png_write_image(png, rows.data());
    }

    png_write_end(png, info);
    png_destroy_write_struct(&png, &info);
    out.bytes = std::move(mem.bytes);
    return out;
}

static bool ParseBytes(const std::vector<uint8>& bytes, PNGFile& png)
{
    BufferView buf(bytes.data(), bytes.size());
    return png.Parse(buf);
}

static bool DecodeAndCheckSize(const EncodedPng& encoded)
{
    Image img;
    BufferView buf(encoded.bytes.data(), encoded.bytes.size());
    if (!PNGFile::DecodeToImage(buf, img))
        return false;
    return img.GetWidth() == encoded.width && img.GetHeight() == encoded.height;
}

static uint32 FindChunk(const std::vector<uint8>& bytes, const char* type)
{
    if (bytes.size() < 8)
        return 0xFFFFFFFF;
    uint32 offset = 8;
    while (offset + 12 <= bytes.size()) {
        const uint32 length = ((uint32) bytes[offset] << 24) | ((uint32) bytes[offset + 1] << 16) | ((uint32) bytes[offset + 2] << 8) | bytes[offset + 3];
        if (memcmp(bytes.data() + offset + 4, type, 4) == 0)
            return offset;
        if (length > bytes.size() || offset + 12 + length < offset)
            break;
        offset += 12 + length;
    }
    return 0xFFFFFFFF;
}

static void WriteU32BE(std::vector<uint8>& bytes, uint32 offset, uint32 value)
{
    bytes[offset]     = (uint8) (value >> 24);
    bytes[offset + 1] = (uint8) (value >> 16);
    bytes[offset + 2] = (uint8) (value >> 8);
    bytes[offset + 3] = (uint8) value;
}

static void RecalcChunkCrc(std::vector<uint8>& bytes, uint32 chunkOffset)
{
    const uint32 length =
          ((uint32) bytes[chunkOffset] << 24) | ((uint32) bytes[chunkOffset + 1] << 16) | ((uint32) bytes[chunkOffset + 2] << 8) | bytes[chunkOffset + 3];
    const uint32 crc = (uint32) crc32(0L, bytes.data() + chunkOffset + 4, 4 + length);
    WriteU32BE(bytes, chunkOffset + 8 + length, crc);
}

static std::vector<uint8> MakeChunk(const char* type, const std::vector<uint8>& payload)
{
    std::vector<uint8> chunk(12 + payload.size());
    WriteU32BE(chunk, 0, (uint32) payload.size());
    memcpy(chunk.data() + 4, type, 4);
    if (!payload.empty())
        memcpy(chunk.data() + 8, payload.data(), payload.size());
    RecalcChunkCrc(chunk, 0);
    return chunk;
}

int main()
{
    const uint32 W = 2;
    const uint32 H = 2;

    // RGB
    std::vector<uint8> rgb = { 255, 0, 0, 0, 255, 0, 0, 0, 255, 255, 255, 0 };
    auto pngRgb            = EncodePng(W, H, PNG_COLOR_TYPE_RGB, 8, rgb, false, {}, {}, false);
    {
        PNGFile png;
        CHECK_TEST(MatchesSignature(BufferView(pngRgb.bytes.data(), pngRgb.bytes.size())), "Validate RGB signature");
        CHECK_TEST(ParseBytes(pngRgb.bytes, png), "Parse RGB PNG");
        CHECK_TEST(png.hasIHDR && png.width == W && png.height == H && png.colorType == 2, "RGB IHDR fields");
        CHECK_TEST(png.hasIEND && png.hasIDAT, "RGB has IDAT and IEND");
        CHECK_TEST(DecodeAndCheckSize(pngRgb), "Decode RGB dimensions");
        Image img;
        PNGFile::DecodeToImage(BufferView(pngRgb.bytes.data(), pngRgb.bytes.size()), img);
        Pixel p = img.GetPixel(0, 0);
        CHECK_TEST(p.Red == 255 && p.Green == 0 && p.Blue == 0, "Decode RGB pixel (0,0) is red");
        p = img.GetPixel(1, 0);
        CHECK_TEST(p.Red == 0 && p.Green == 255 && p.Blue == 0, "Decode RGB pixel (1,0) is green");
    }

    // RGBA
    std::vector<uint8> rgba = { 255, 0, 0, 255, 0, 255, 0, 128, 0, 0, 255, 64, 255, 255, 255, 0 };
    auto pngRgba            = EncodePng(W, H, PNG_COLOR_TYPE_RGB_ALPHA, 8, rgba, false, {}, {}, false);
    {
        PNGFile png;
        CHECK_TEST(ParseBytes(pngRgba.bytes, png) && png.colorType == 6, "Parse RGBA PNG");
        Image img;
        CHECK_TEST(PNGFile::DecodeToImage(BufferView(pngRgba.bytes.data(), pngRgba.bytes.size()), img), "Decode RGBA");
        Pixel p = img.GetPixel(0, 0);
        CHECK_TEST(p.Red == 255 && p.Green == 0 && p.Blue == 0 && p.Alpha == 255, "Decode RGBA pixel (0,0)");
        p = img.GetPixel(1, 0);
        CHECK_TEST(p.Green == 255 && p.Alpha == 128, "Decode RGBA pixel (1,0) alpha");
    }

    // Grayscale
    std::vector<uint8> gray = { 0, 64, 128, 255 };
    auto pngGray            = EncodePng(W, H, PNG_COLOR_TYPE_GRAY, 8, gray, false, {}, {}, false);
    {
        PNGFile png;
        CHECK_TEST(ParseBytes(pngGray.bytes, png) && png.colorType == 0, "Parse grayscale PNG");
        Image img;
        CHECK_TEST(PNGFile::DecodeToImage(BufferView(pngGray.bytes.data(), pngGray.bytes.size()), img), "Decode grayscale");
        Pixel p = img.GetPixel(1, 1);
        CHECK_TEST(p.Red == 255 && p.Green == 255 && p.Blue == 255, "Decode grayscale white pixel");
    }

    // Grayscale + alpha
    std::vector<uint8> ga = { 10, 255, 20, 128, 30, 64, 40, 0 };
    auto pngGa            = EncodePng(W, H, PNG_COLOR_TYPE_GRAY_ALPHA, 8, ga, false, {}, {}, false);
    {
        PNGFile png;
        CHECK_TEST(ParseBytes(pngGa.bytes, png) && png.colorType == 4, "Parse grayscale+alpha PNG");
        Image img;
        CHECK_TEST(PNGFile::DecodeToImage(BufferView(pngGa.bytes.data(), pngGa.bytes.size()), img), "Decode grayscale+alpha");
        Pixel p = img.GetPixel(0, 0);
        CHECK_TEST(p.Red == 10 && p.Green == 10 && p.Blue == 10 && p.Alpha == 255, "Decode gray+alpha pixel");
    }

    // Palette + tRNS
    std::vector<png_color> pal(2);
    pal[0].red                  = 255;
    pal[0].green                = 0;
    pal[0].blue                 = 0;
    pal[1].red                  = 0;
    pal[1].green                = 0;
    pal[1].blue                 = 255;
    std::vector<uint8> palAlpha = { 255, 16 };
    std::vector<uint8> indexed  = { 0, 1, 1, 0 };
    auto pngPal                 = EncodePng(W, H, PNG_COLOR_TYPE_PALETTE, 8, indexed, false, pal, palAlpha, false);
    {
        PNGFile png;
        CHECK_TEST(ParseBytes(pngPal.bytes, png) && png.colorType == 3 && png.hasPLTE, "Parse palette PNG with PLTE");
        bool sawTrns = false;
        for (const auto& c : png.chunks)
            sawTrns = sawTrns || memcmp(c.type, "tRNS", 4) == 0;
        CHECK_TEST(sawTrns, "Palette PNG contains tRNS");
        Image img;
        CHECK_TEST(PNGFile::DecodeToImage(BufferView(pngPal.bytes.data(), pngPal.bytes.size()), img), "Decode palette PNG");
        Pixel p = img.GetPixel(0, 0);
        CHECK_TEST(p.Red == 255 && p.Blue == 0, "Decode palette pixel is red");
        p = img.GetPixel(1, 0);
        CHECK_TEST(p.Blue == 255 && p.Alpha == 16, "Decode palette tRNS alpha");
    }

    // Adam7 interlaced RGB
    auto pngInterlace = EncodePng(W, H, PNG_COLOR_TYPE_RGB, 8, rgb, true, {}, {}, false);
    {
        PNGFile png;
        CHECK_TEST(ParseBytes(pngInterlace.bytes, png) && png.interlace == 1, "Parse Adam7 interlaced PNG");
        Image img;
        CHECK_TEST(PNGFile::DecodeToImage(BufferView(pngInterlace.bytes.data(), pngInterlace.bytes.size()), img), "Decode interlaced PNG");
        Pixel p = img.GetPixel(0, 1);
        CHECK_TEST(p.Blue == 255 && p.Red == 0, "Decode interlaced pixel (0,1) is blue");
    }

    // Metadata
    auto pngMeta = EncodePng(W, H, PNG_COLOR_TYPE_RGB, 8, rgb, false, {}, {}, true);
    {
        PNGFile png;
        CHECK_TEST(ParseBytes(pngMeta.bytes, png), "Parse PNG with metadata");
        CHECK_TEST(png.hasGAMA && png.hasSRGB && png.hasPHYS && png.hasTIME && png.hasBKGD, "Metadata flags gAMA/sRGB/pHYs/tIME/bKGD");
        CHECK_TEST(png.timeYear == 2026 && png.timeMonth == 12 && png.timeDay == 24, "tIME date");
        bool hasText = false, hasZtxt = false, hasItxt = false;
        for (const auto& t : png.texts) {
            if (t.chunkType == "tEXt" && t.keyword == "Title" && t.text == "Sample")
                hasText = true;
            if (t.chunkType == "zTXt" && t.keyword == "Comment" && t.text == "Compressed comment")
                hasZtxt = true;
            if (t.chunkType == "iTXt" && t.keyword == "Author" && t.text == "GView")
                hasItxt = true;
        }
        CHECK_TEST(hasText, "Decode tEXt Title=Sample");
        CHECK_TEST(hasZtxt, "Decode zTXt Comment");
        CHECK_TEST(hasItxt, "Decode iTXt Author");
        CHECK_TEST(png.physX == 2835 && png.physUnit == 1, "pHYs pixels per meter");
    }

    // CRC of every chunk in a valid file
    {
        PNGFile png;
        ParseBytes(pngRgb.bytes, png);
        bool allCrc = !png.chunks.empty();
        for (const auto& c : png.chunks)
            allCrc = allCrc && c.crcValid && !c.truncated;
        CHECK_TEST(allCrc, "Valid PNG chunk CRCs match");
    }

    // Empty
    {
        PNGFile png;
        std::vector<uint8> empty;
        CHECK_TEST(!png.Parse(BufferView(empty.data(), empty.size())), "Empty file does not parse as PNG");
        CHECK_TEST(png.HasIssueContaining("empty"), "Empty file reports an issue");
    }

    // Shorter than 8 bytes
    {
        PNGFile png;
        std::vector<uint8> tiny = { 0x89, 0x50, 0x4E };
        CHECK_TEST(!png.Parse(BufferView(tiny.data(), tiny.size())), "<8 byte file is rejected");
        CHECK_TEST(!MatchesSignature(BufferView(tiny.data(), tiny.size())), "Validate rejects <8 bytes");
    }

    // Bad signature
    {
        PNGFile png;
        auto bad = pngRgb.bytes;
        bad[0]   = 0x00;
        CHECK_TEST(!png.Parse(BufferView(bad.data(), bad.size())), "Bad signature is rejected");
        CHECK_TEST(png.HasIssueContaining("signature"), "Bad signature reports an issue");
        CHECK_TEST(!MatchesSignature(BufferView(bad.data(), bad.size())), "Validate rejects bad signature");
    }

    // Truncated chunk header
    {
        PNGFile png;
        auto cut = pngRgb.bytes;
        cut.resize(10); // signature + 2 bytes
        CHECK_TEST(png.Parse(BufferView(cut.data(), cut.size())) == false, "Truncated chunk header does not crash");
        CHECK_TEST(png.HasIssueContaining("Truncated chunk header") || png.HasIssueContaining("Missing IHDR"), "Truncated header is reported");
    }

    // Truncated chunk payload
    {
        PNGFile png;
        auto cut = pngRgb.bytes;
        cut.resize(20); // signature + partial IHDR
        png.Parse(BufferView(cut.data(), cut.size()));
        CHECK_TEST(png.HasIssueContaining("Truncated chunk payload") || png.HasIssueContaining("Truncated"), "Truncated payload is reported");
    }

    // Huge / overflowing chunk length
    {
        PNGFile png;
        auto bad = pngRgb.bytes;
        WriteU32BE(bad, 8, 0xFFFFFFFF);
        png.Parse(BufferView(bad.data(), bad.size()));
        CHECK_TEST(png.HasIssueContaining("exceeds the PNG maximum") || png.HasIssueContaining("too large"), "Length 0xFFFFFFFF is rejected");
    }
    {
        PNGFile png;
        auto bad = pngRgb.bytes;
        WriteU32BE(bad, 8, 0x80000000);
        png.Parse(BufferView(bad.data(), bad.size()));
        CHECK_TEST(png.HasIssueContaining("exceeds the PNG maximum") || png.HasIssueContaining("too large"), "Length 0x80000000 is rejected");
    }

    // Bad CRC
    {
        PNGFile png;
        auto bad = pngRgb.bytes;
        bad.back() ^= 0xFF; // IEND CRC
        png.Parse(BufferView(bad.data(), bad.size()));
        CHECK_TEST(png.HasIssueContaining("CRC mismatch"), "Bad CRC is reported");
    }

    // Missing IHDR: replace IHDR type with tEXt (CRC will also fail, but missing IHDR must be reported)
    {
        PNGFile png;
        auto bad = pngRgb.bytes;
        memcpy(bad.data() + 12, "tEXt", 4);
        png.Parse(BufferView(bad.data(), bad.size()));
        CHECK_TEST(png.HasIssueContaining("Missing IHDR") || png.HasIssueContaining("First chunk is not IHDR"), "Missing IHDR is reported");
    }

    // Missing IEND
    {
        PNGFile png;
        auto bad          = pngRgb.bytes;
        const uint32 iend = FindChunk(bad, "IEND");
        CHECK_TEST(iend != 0xFFFFFFFF, "Fixture contains IEND");
        bad.resize(iend);
        png.Parse(BufferView(bad.data(), bad.size()));
        CHECK_TEST(png.HasIssueContaining("Missing IEND"), "Missing IEND is reported");
    }

    // Zero-length ancillary chunk before IEND must not stop parsing
    {
        auto withEmpty    = pngRgb.bytes;
        const uint32 iend = FindChunk(withEmpty, "IEND");
        std::vector<uint8> chunk(12, 0);
        memcpy(chunk.data() + 4, "tEXt", 4);
        const uint32 crc = (uint32) crc32(0L, chunk.data() + 4, 4);
        chunk[8]         = (uint8) (crc >> 24);
        chunk[9]         = (uint8) (crc >> 16);
        chunk[10]        = (uint8) (crc >> 8);
        chunk[11]        = (uint8) crc;
        withEmpty.insert(withEmpty.begin() + iend, chunk.begin(), chunk.end());
        PNGFile png;
        ParseBytes(withEmpty, png);
        CHECK_TEST(png.hasIEND, "Zero-length ancillary chunk does not stop before IEND");
        bool sawEmptyText = false;
        for (const auto& c : png.chunks)
            sawEmptyText = sawEmptyText || (memcmp(c.type, "tEXt", 4) == 0 && c.length == 0);
        CHECK_TEST(sawEmptyText, "Zero-length tEXt chunk is recorded");
    }

    // Trailing bytes after IEND
    {
        auto trail = pngRgb.bytes;
        trail.push_back(0x00);
        trail.push_back(0x11);
        trail.push_back(0x22);
        PNGFile png;
        ParseBytes(trail, png);
        CHECK_TEST(png.hasIEND && png.trailingBytes == 3, "Trailing bytes after IEND are counted");
        CHECK_TEST(png.HasIssueContaining("Trailing data after IEND"), "Trailing data is reported");
    }

    // Duplicate IHDR must not overwrite the first header
    {
        auto dup          = pngRgb.bytes;
        const uint32 iend = FindChunk(dup, "IEND");
        std::vector<uint8> payload(dup.begin() + 16, dup.begin() + 29);
        payload[0]  = 0;
        payload[1]  = 0;
        payload[2]  = 0;
        payload[3]  = 99; // fake width
        auto second = MakeChunk("IHDR", payload);
        dup.insert(dup.begin() + iend, second.begin(), second.end());
        PNGFile png;
        ParseBytes(dup, png);
        CHECK_TEST(png.HasIssueContaining("Duplicate IHDR"), "Duplicate IHDR is reported");
        CHECK_TEST(png.width == W && png.height == H, "Duplicate IHDR does not overwrite the first header");
    }

    // Invalid color type 1 should not also claim the bit depth is wrong
    {
        auto bad       = pngRgb.bytes;
        bad[8 + 8 + 9] = 1; // IHDR color type
        RecalcChunkCrc(bad, 8);
        PNGFile png;
        ParseBytes(bad, png);
        CHECK_TEST(png.HasIssueContaining("color type is invalid"), "Invalid color type is reported");
        CHECK_TEST(!png.HasIssueContaining("bit depth is invalid"), "Invalid color type does not also report a bit-depth error");
    }

    // 16-bit RGB: libpng must down-convert into 8-bit BGRA pixels
    {
        std::vector<uint8> rgb16 = { 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00,
                                     0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00 };
        auto png16               = EncodePng(W, H, PNG_COLOR_TYPE_RGB, 16, rgb16, false, {}, {}, false);
        PNGFile png;
        CHECK_TEST(ParseBytes(png16.bytes, png) && png.bitDepth == 16 && png.colorType == 2, "Parse 16-bit RGB PNG");
        Image img;
        CHECK_TEST(PNGFile::DecodeToImage(BufferView(png16.bytes.data(), png16.bytes.size()), img), "Decode 16-bit RGB PNG");
        Pixel p = img.GetPixel(0, 0);
        CHECK_TEST(p.Red == 255 && p.Green == 0 && p.Blue == 0, "Decode 16-bit RGB pixel (0,0) is red");
        CHECK_TEST(p.Blue == 0 && p.Green == 0 && p.Red == 255, "16-bit decode stores BGRA channel order");
    }

    // Zero dimensions
    {
        auto bad = pngRgb.bytes;
        WriteU32BE(bad, 16, 0); // IHDR width
        RecalcChunkCrc(bad, 8);
        PNGFile png;
        ParseBytes(bad, png);
        CHECK_TEST(png.HasIssueContaining("width or height is zero"), "Zero IHDR width is reported");
        Image img;
        CHECK_TEST(!PNGFile::DecodeToImage(BufferView(bad.data(), bad.size()), img), "Zero-width PNG is not decoded");
    }

    // Huge dimensions must be rejected before allocating a pixel matrix
    {
        auto bad = pngRgb.bytes;
        WriteU32BE(bad, 16, MAX_PNG_DIMENSION + 1);
        RecalcChunkCrc(bad, 8);
        PNGFile png;
        ParseBytes(bad, png);
        CHECK_TEST(png.HasIssueContaining("exceeds the decoder limit"), "Huge IHDR width is reported");
        Image img;
        CHECK_TEST(!PNGFile::DecodeToImage(BufferView(bad.data(), bad.size()), img), "Huge PNG is not decoded");
    }

    // Random / fuzz data: must not crash
    {
        uint32 seed = 0xC0FFEEu;
        for (int n = 0; n < 64; n++) {
            std::vector<uint8> junk(3 + (n * 17) % 200);
            for (auto& b : junk) {
                seed = seed * 1664525u + 1013904223u;
                b    = (uint8) (seed >> 24);
            }
            if (n % 3 == 0 && junk.size() >= 8)
                memcpy(junk.data(), SIGNATURE, 8);
            PNGFile png;
            png.Parse(BufferView(junk.data(), junk.size()));
            Image img;
            PNGFile::DecodeToImage(BufferView(junk.data(), junk.size()), img);
        }
        CHECK_TEST(true, "Random/fuzz buffers do not crash");
    }

    std::printf("\n%d passed, %d failed\n", gPassed, gFailed);
    return gFailed == 0 ? 0 : 1;
}
