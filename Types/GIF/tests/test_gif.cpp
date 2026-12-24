// Standalone tests for the GIF type plugin parser and decoder.
// Build and run with Types/GIF/tests/run_tests.sh after a normal GView build.

#include "gif.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace GView::Type::GIF;

static int gFailures = 0;
static int gChecks   = 0;

#define CHECK_TRUE(cond)                                                                                                                                       \
    do {                                                                                                                                                       \
        gChecks++;                                                                                                                                             \
        if (!(cond)) {                                                                                                                                         \
            std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);                                                                               \
            gFailures++;                                                                                                                                       \
        }                                                                                                                                                      \
    } while (0)

#define CHECK_EQ(a, b)                                                                                                                                         \
    do {                                                                                                                                                       \
        gChecks++;                                                                                                                                             \
        auto _va = (a);                                                                                                                                        \
        auto _vb = (b);                                                                                                                                        \
        if (!(_va == _vb)) {                                                                                                                                   \
            std::fprintf(stderr, "FAIL %s:%d: %s == %s (%lld vs %lld)\n", __FILE__, __LINE__, #a, #b, (long long) _va, (long long) _vb);                       \
            gFailures++;                                                                                                                                       \
        }                                                                                                                                                      \
    } while (0)

struct BitWriter {
    std::vector<uint8> bytes;
    uint32 acc  = 0;
    uint32 bits = 0;

    void Write(uint32 code, uint32 width)
    {
        acc |= (code << bits);
        bits += width;
        while (bits >= 8) {
            bytes.push_back((uint8) (acc & 0xFF));
            acc >>= 8;
            bits -= 8;
        }
    }

    void Flush()
    {
        if (bits > 0) {
            bytes.push_back((uint8) (acc & 0xFF));
            acc  = 0;
            bits = 0;
        }
    }
};

static void AppendU16(std::vector<uint8>& out, uint16 value)
{
    out.push_back((uint8) (value & 0xFF));
    out.push_back((uint8) (value >> 8));
}

static void AppendSubBlocks(std::vector<uint8>& out, const std::vector<uint8>& data)
{
    size_t pos = 0;
    while (pos < data.size()) {
        const size_t chunk = (data.size() - pos > 255) ? 255 : (data.size() - pos);
        out.push_back((uint8) chunk);
        out.insert(out.end(), data.begin() + (std::ptrdiff_t) pos, data.begin() + (std::ptrdiff_t) (pos + chunk));
        pos += chunk;
    }
    out.push_back(0);
}

// Literal-only GIF LZW: emit CLEAR before every pixel so the code size never grows.
static std::vector<uint8> EncodeLzw(const std::vector<uint8>& indices, uint8 minCodeSize)
{
    const uint32 clear    = 1U << minCodeSize;
    const uint32 eoi      = clear + 1;
    const uint32 codeSize = minCodeSize + 1U;
    BitWriter writer;
    writer.Write(clear, codeSize);
    for (uint8 index : indices) {
        writer.Write(index, codeSize);
        writer.Write(clear, codeSize);
    }
    writer.Write(eoi, codeSize);
    writer.Flush();
    return writer.bytes;
}

static std::vector<uint8> InterlaceIndices(const std::vector<uint8>& rowMajor, uint16 width, uint16 height)
{
    std::vector<uint8> out;
    out.reserve(rowMajor.size());
    const int starts[4] = { 0, 4, 2, 1 };
    const int steps[4]  = { 8, 8, 4, 2 };
    for (int pass = 0; pass < 4; pass++) {
        for (int y = starts[pass]; y < height; y += steps[pass]) {
            const size_t row = (size_t) y * width;
            out.insert(out.end(), rowMajor.begin() + (std::ptrdiff_t) row, rowMajor.begin() + (std::ptrdiff_t) (row + width));
        }
    }
    return out;
}

struct FrameSpec {
    uint16 left            = 0;
    uint16 top             = 0;
    uint16 width           = 0;
    uint16 height          = 0;
    uint16 delayCs         = 0;
    uint8 disposal         = 0;
    bool hasTransparency   = false;
    uint8 transparentIndex = 0;
    bool interlaced        = false;
    std::vector<uint8> indices;
};

static std::vector<uint8> BuildGif(
      const char* version,
      uint16 canvasW,
      uint16 canvasH,
      const std::vector<std::vector<uint8>>& palette,
      uint8 backgroundIndex,
      const std::vector<FrameSpec>& frames,
      bool netscapeLoop,
      uint16 loopCount,
      const char* comment,
      bool writeTrailer)
{
    std::vector<uint8> out;
    out.insert(out.end(), version, version + 6);
    AppendU16(out, canvasW);
    AppendU16(out, canvasH);

    uint8 gctSizeBits = 0;
    uint32 colors     = (uint32) palette.size();
    while ((2U << gctSizeBits) < colors && gctSizeBits < 7)
        gctSizeBits++;
    const uint32 tableEntries = 2U << gctSizeBits;
    out.push_back((uint8) (0x80 | (7 << 4) | gctSizeBits));
    out.push_back(backgroundIndex);
    out.push_back(0);

    for (uint32 i = 0; i < tableEntries; i++) {
        if (i < palette.size()) {
            out.push_back(palette[i][0]);
            out.push_back(palette[i][1]);
            out.push_back(palette[i][2]);
        } else {
            out.push_back(0);
            out.push_back(0);
            out.push_back(0);
        }
    }

    if (netscapeLoop) {
        out.push_back(0x21);
        out.push_back(0xFF);
        out.push_back(11);
        const char* ident = "NETSCAPE2.0";
        out.insert(out.end(), ident, ident + 11);
        out.push_back(3);
        out.push_back(1);
        AppendU16(out, loopCount);
        out.push_back(0);
    }

    if (comment != nullptr) {
        out.push_back(0x21);
        out.push_back(0xFE);
        const size_t len = std::strlen(comment);
        size_t pos       = 0;
        while (pos < len) {
            const size_t chunk = (len - pos > 255) ? 255 : (len - pos);
            out.push_back((uint8) chunk);
            out.insert(out.end(), comment + pos, comment + pos + chunk);
            pos += chunk;
        }
        out.push_back(0);
    }

    const uint8 minCodeSize = (gctSizeBits + 1 < 2) ? 2 : (uint8) (gctSizeBits + 1);

    for (const auto& frame : frames) {
        out.push_back(0x21);
        out.push_back(0xF9);
        out.push_back(4);
        uint8 packed = (uint8) ((frame.disposal & 7) << 2);
        if (frame.hasTransparency)
            packed |= 1;
        out.push_back(packed);
        AppendU16(out, frame.delayCs);
        out.push_back(frame.transparentIndex);
        out.push_back(0);

        out.push_back(0x2C);
        AppendU16(out, frame.left);
        AppendU16(out, frame.top);
        AppendU16(out, frame.width);
        AppendU16(out, frame.height);
        out.push_back(frame.interlaced ? 0x40 : 0x00);
        out.push_back(minCodeSize);

        std::vector<uint8> indices = frame.indices;
        if (frame.interlaced)
            indices = InterlaceIndices(frame.indices, frame.width, frame.height);
        AppendSubBlocks(out, EncodeLzw(indices, minCodeSize));
    }

    if (writeTrailer)
        out.push_back(0x3B);
    return out;
}

static BufferView ViewOf(const std::vector<uint8>& bytes)
{
    return BufferView(bytes.data(), bytes.size());
}

static bool PixelEquals(const Pixel& pixel, uint8 r, uint8 g, uint8 b, uint8 a)
{
    return pixel.Red == r && pixel.Green == g && pixel.Blue == b && pixel.Alpha == a;
}

static void TestGif87aSingleFrame()
{
    std::vector<std::vector<uint8>> palette = { { 255, 0, 0 }, { 0, 255, 0 }, { 0, 0, 255 }, { 255, 255, 255 } };
    FrameSpec frame;
    frame.width   = 2;
    frame.height  = 2;
    frame.indices = { 0, 1, 2, 3 };
    auto gifBytes = BuildGif("GIF87a", 2, 2, palette, 0, { frame }, false, 0, nullptr, true);

    GIFFile gif;
    CHECK_TRUE(gif.Parse(ViewOf(gifBytes)));
    CHECK_TRUE(std::strcmp(gif.version, "87a") == 0);
    CHECK_EQ(gif.screen.width, 2);
    CHECK_EQ(gif.screen.height, 2);
    CHECK_TRUE(gif.hasGlobalColorTable);
    CHECK_EQ(gif.frames.size(), 1u);
    CHECK_TRUE(gif.hasTrailer);
    CHECK_TRUE(gif.blocks.size() >= 4);
    CHECK_TRUE(gif.Decode(ViewOf(gifBytes)));
    CHECK_EQ(gif.decodedFrames.size(), 1u);
    CHECK_TRUE(PixelEquals(gif.decodedFrames[0].GetPixel(0, 0), 255, 0, 0, 255));
    CHECK_TRUE(PixelEquals(gif.decodedFrames[0].GetPixel(1, 0), 0, 255, 0, 255));
    CHECK_TRUE(PixelEquals(gif.decodedFrames[0].GetPixel(0, 1), 0, 0, 255, 255));
    CHECK_TRUE(PixelEquals(gif.decodedFrames[0].GetPixel(1, 1), 255, 255, 255, 255));
}

static void TestAnimatedGif89a()
{
    std::vector<std::vector<uint8>> palette = { { 255, 0, 0 }, { 0, 0, 255 }, { 0, 255, 0 }, { 0, 0, 0 } };

    FrameSpec first;
    first.width    = 2;
    first.height   = 2;
    first.delayCs  = 10;
    first.disposal = 1;
    first.indices  = { 0, 0, 0, 0 };

    FrameSpec second;
    second.width            = 2;
    second.height           = 2;
    second.delayCs          = 20;
    second.disposal         = 1;
    second.hasTransparency  = true;
    second.transparentIndex = 3;
    second.indices          = { 3, 1, 3, 1 };

    auto gifBytes = BuildGif("GIF89a", 2, 2, palette, 0, { first, second }, true, 7, "hello gif", true);

    GIFFile gif;
    CHECK_TRUE(gif.Parse(ViewOf(gifBytes)));
    CHECK_TRUE(std::strcmp(gif.version, "89a") == 0);
    CHECK_EQ(gif.frames.size(), 2u);
    CHECK_EQ(gif.frames[0].delayCs, 10);
    CHECK_EQ(gif.frames[1].delayCs, 20);
    CHECK_TRUE(gif.frames[1].hasTransparency);
    CHECK_EQ(gif.frames[1].transparentIndex, 3);
    CHECK_TRUE(gif.hasLoopCount);
    CHECK_EQ(gif.loopCount, 7);
    CHECK_EQ(gif.comments.size(), 1u);
    CHECK_TRUE(gif.comments[0] == "hello gif");
    CHECK_EQ(gif.totalDurationCs, 30);

    CHECK_TRUE(gif.Decode(ViewOf(gifBytes)));
    CHECK_EQ(gif.decodedFrames.size(), 2u);
    CHECK_TRUE(PixelEquals(gif.decodedFrames[0].GetPixel(0, 0), 255, 0, 0, 255));
    CHECK_TRUE(PixelEquals(gif.decodedFrames[1].GetPixel(0, 0), 255, 0, 0, 255));
    CHECK_TRUE(PixelEquals(gif.decodedFrames[1].GetPixel(1, 0), 0, 0, 255, 255));
    CHECK_TRUE(PixelEquals(gif.decodedFrames[1].GetPixel(0, 1), 255, 0, 0, 255));
    CHECK_TRUE(PixelEquals(gif.decodedFrames[1].GetPixel(1, 1), 0, 0, 255, 255));
}

static void TestDisposalBackground()
{
    std::vector<std::vector<uint8>> palette = { { 10, 20, 30 }, { 200, 0, 0 }, { 0, 200, 0 }, { 0, 0, 200 } };

    FrameSpec first;
    first.width    = 2;
    first.height   = 2;
    first.disposal = 2;
    first.indices  = { 1, 1, 1, 1 };

    FrameSpec second;
    second.left     = 0;
    second.top      = 0;
    second.width    = 1;
    second.height   = 1;
    second.disposal = 1;
    second.indices  = { 2 };

    auto gifBytes = BuildGif("GIF89a", 2, 2, palette, 0, { first, second }, false, 0, nullptr, true);

    GIFFile gif;
    CHECK_TRUE(gif.Parse(ViewOf(gifBytes)));
    CHECK_EQ(gif.frames[0].disposal, 2);
    CHECK_TRUE(gif.Decode(ViewOf(gifBytes)));
    CHECK_EQ(gif.decodedFrames.size(), 2u);
    CHECK_TRUE(PixelEquals(gif.decodedFrames[1].GetPixel(0, 0), 0, 200, 0, 255));
    CHECK_TRUE(PixelEquals(gif.decodedFrames[1].GetPixel(1, 0), 10, 20, 30, 255));
    CHECK_TRUE(PixelEquals(gif.decodedFrames[1].GetPixel(0, 1), 10, 20, 30, 255));
    CHECK_TRUE(PixelEquals(gif.decodedFrames[1].GetPixel(1, 1), 10, 20, 30, 255));
}

static void TestInterlaced()
{
    std::vector<std::vector<uint8>> palette = { { 1, 2, 3 }, { 4, 5, 6 }, { 7, 8, 9 }, { 10, 11, 12 } };
    FrameSpec frame;
    frame.width      = 2;
    frame.height     = 4;
    frame.interlaced = true;
    frame.indices    = { 0, 1, 2, 3, 1, 0, 3, 2 };
    auto gifBytes    = BuildGif("GIF87a", 2, 4, palette, 0, { frame }, false, 0, nullptr, true);

    GIFFile gif;
    CHECK_TRUE(gif.Parse(ViewOf(gifBytes)));
    CHECK_TRUE(gif.frames[0].interlaced);
    CHECK_TRUE(gif.Decode(ViewOf(gifBytes)));
    CHECK_TRUE(PixelEquals(gif.decodedFrames[0].GetPixel(0, 0), 1, 2, 3, 255));
    CHECK_TRUE(PixelEquals(gif.decodedFrames[0].GetPixel(1, 0), 4, 5, 6, 255));
    CHECK_TRUE(PixelEquals(gif.decodedFrames[0].GetPixel(0, 1), 7, 8, 9, 255));
    CHECK_TRUE(PixelEquals(gif.decodedFrames[0].GetPixel(1, 1), 10, 11, 12, 255));
    CHECK_TRUE(PixelEquals(gif.decodedFrames[0].GetPixel(0, 2), 4, 5, 6, 255));
    CHECK_TRUE(PixelEquals(gif.decodedFrames[0].GetPixel(1, 3), 7, 8, 9, 255));
}

static std::vector<uint8> BuildGifWithLocalPalette()
{
    std::vector<uint8> out;
    const char* version = "GIF89a";
    out.insert(out.end(), version, version + 6);
    AppendU16(out, 1);
    AppendU16(out, 1);
    out.push_back((uint8) (0x80 | (7 << 4) | 0)); // GCT, 2 entries
    out.push_back(0);
    out.push_back(0);
    // Global palette: red, green
    out.insert(out.end(), { 255, 0, 0, 0, 255, 0 });

    out.push_back(0x2C);
    AppendU16(out, 0);
    AppendU16(out, 0);
    AppendU16(out, 1);
    AppendU16(out, 1);
    out.push_back(0x80); // local color table, 2 entries
    // Local palette: blue, white — must override the global table
    out.insert(out.end(), { 0, 0, 255, 255, 255, 255 });
    out.push_back(2); // LZW min code size
    AppendSubBlocks(out, EncodeLzw({ 0 }, 2));
    out.push_back(0x3B);
    return out;
}

static void TestLocalColorTableOverridesGlobal()
{
    auto gifBytes = BuildGifWithLocalPalette();
    GIFFile gif;
    CHECK_TRUE(gif.Parse(ViewOf(gifBytes)));
    CHECK_EQ(gif.frames.size(), 1u);
    CHECK_TRUE(gif.frames[0].hasLocalColorTable);
    CHECK_EQ(gif.frames[0].localColorTableEntries, 2);
    CHECK_TRUE(gif.Decode(ViewOf(gifBytes)));
    CHECK_EQ(gif.decodedFrames.size(), 1u);
    CHECK_TRUE(PixelEquals(gif.decodedFrames[0].GetPixel(0, 0), 0, 0, 255, 255));
    const Pixel& p = gif.decodedFrames[0].GetPixel(0, 0);
    CHECK_EQ(p.Blue, 255);
    CHECK_EQ(p.Green, 0);
    CHECK_EQ(p.Red, 0);
}

static void TestDisposalPrevious()
{
    std::vector<std::vector<uint8>> palette = { { 255, 0, 0 }, { 0, 255, 0 }, { 0, 0, 255 }, { 0, 0, 0 } };

    FrameSpec first;
    first.width    = 2;
    first.height   = 2;
    first.disposal = 1;
    first.indices  = { 0, 0, 0, 0 };

    FrameSpec second;
    second.left     = 0;
    second.top      = 0;
    second.width    = 1;
    second.height   = 1;
    second.disposal = 3;
    second.indices  = { 1 };

    FrameSpec third;
    third.left     = 1;
    third.top      = 1;
    third.width    = 1;
    third.height   = 1;
    third.disposal = 1;
    third.indices  = { 2 };

    auto gifBytes = BuildGif("GIF89a", 2, 2, palette, 0, { first, second, third }, false, 0, nullptr, true);

    GIFFile gif;
    CHECK_TRUE(gif.Parse(ViewOf(gifBytes)));
    CHECK_EQ(gif.frames.size(), 3u);
    CHECK_EQ(gif.frames[1].disposal, 3);
    CHECK_TRUE(gif.Decode(ViewOf(gifBytes)));
    CHECK_EQ(gif.decodedFrames.size(), 3u);
    CHECK_TRUE(PixelEquals(gif.decodedFrames[1].GetPixel(0, 0), 0, 255, 0, 255));
    CHECK_TRUE(PixelEquals(gif.decodedFrames[2].GetPixel(0, 0), 255, 0, 0, 255));
    CHECK_TRUE(PixelEquals(gif.decodedFrames[2].GetPixel(1, 1), 0, 0, 255, 255));
}

static void TestHugeCanvasIsRejected()
{
    std::vector<std::vector<uint8>> palette = { { 255, 0, 0 }, { 0, 255, 0 } };
    auto gifBytes                           = BuildGif("GIF87a", (uint16) (MAX_GIF_DIMENSION + 1), 1, palette, 0, {}, false, 0, nullptr, true);
    GIFFile gif;
    CHECK_TRUE(gif.Parse(ViewOf(gifBytes)));
    bool sawLimit = false;
    for (const auto& warning : gif.warnings)
        sawLimit = sawLimit || warning.find("decoder limit") != std::string::npos;
    CHECK_TRUE(sawLimit);
    CHECK_TRUE(!gif.Decode(ViewOf(gifBytes)));
}

static void TestMalformedDoesNotCrash()
{
    const std::vector<std::vector<uint8>> samples = {
        {},
        { 'G', 'I', 'F' },
        { 'G', 'I', 'F', '8', '9', 'a' },
        { 'G', 'I', 'F', '8', '9', 'a', 0, 0, 0, 0, 0, 0, 0 },
        { 'G', 'I', 'F', '8', '7', 'a', 2, 0, 2, 0, 0x80, 0, 0 },
        { 'N', 'O', 'T', 'G', 'I', 'F' },
        std::vector<uint8>(64, 0xFF),
        std::vector<uint8>(128, 0x00),
    };

    for (const auto& sample : samples) {
        GIFFile gif;
        gif.Parse(ViewOf(sample));
        gif.Decode(ViewOf(sample));
    }

    std::vector<std::vector<uint8>> palette = { { 255, 0, 0 }, { 0, 255, 0 }, { 0, 0, 255 }, { 255, 255, 255 } };
    FrameSpec frame;
    frame.width   = 2;
    frame.height  = 2;
    frame.indices = { 0, 1, 2, 3 };
    auto valid    = BuildGif("GIF89a", 2, 2, palette, 0, { frame }, true, 0, "x", true);

    auto truncated = valid;
    truncated.resize(valid.size() / 2);
    GIFFile gifTrunc;
    gifTrunc.Parse(ViewOf(truncated));
    gifTrunc.Decode(ViewOf(truncated));

    auto noTrailer = valid;
    if (!noTrailer.empty() && noTrailer.back() == 0x3B)
        noTrailer.pop_back();
    GIFFile gifNoTrailer;
    CHECK_TRUE(gifNoTrailer.Parse(ViewOf(noTrailer)));
    CHECK_TRUE(!gifNoTrailer.hasTrailer);

    auto zeroDim = BuildGif("GIF87a", 0, 0, palette, 0, {}, false, 0, nullptr, true);
    GIFFile gifZero;
    gifZero.Parse(ViewOf(zeroDim));
    gifZero.Decode(ViewOf(zeroDim));

    auto badLzw = valid;
    // smash the LZW minimum code size byte: find image separator and skip 9 descriptor bytes
    for (size_t i = 0; i + 10 < badLzw.size(); i++) {
        if (badLzw[i] == 0x2C) {
            badLzw[i + 10] = 1;
            break;
        }
    }
    GIFFile gifBadLzw;
    gifBadLzw.Parse(ViewOf(badLzw));
    gifBadLzw.Decode(ViewOf(badLzw));

    auto garbage = valid;
    for (size_t i = 13; i < garbage.size(); i++)
        garbage[i] = (uint8) (i * 37);
    GIFFile gifGarbage;
    gifGarbage.Parse(ViewOf(garbage));
    gifGarbage.Decode(ViewOf(garbage));

    CHECK_TRUE(true);
}

int main()
{
    TestGif87aSingleFrame();
    TestAnimatedGif89a();
    TestDisposalBackground();
    TestInterlaced();
    TestLocalColorTableOverridesGlobal();
    TestDisposalPrevious();
    TestHugeCanvasIsRejected();
    TestMalformedDoesNotCrash();

    if (gFailures != 0) {
        std::fprintf(stderr, "%d / %d checks failed\n", gFailures, gChecks);
        return 1;
    }
    std::printf("All %d GIF checks passed\n", gChecks);
    return 0;
}
