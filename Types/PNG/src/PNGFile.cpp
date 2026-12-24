#include "png.hpp"

#include <zlib.h>

#ifndef BUILD_FOR_WASM
#    include <png.h>
#endif

using namespace GView::Type::PNG;

PNGFile::PNGFile()
{
    chunks.reserve(16);
    texts.reserve(4);
    issues.reserve(4);
}

static bool ReadU32BE(BufferView buf, uint64 offset, uint32& value)
{
    if (offset > buf.GetLength() || buf.GetLength() - offset < 4)
        return false;
    const uint8* p = buf.GetData() + offset;
    value          = ((uint32) p[0] << 24) | ((uint32) p[1] << 16) | ((uint32) p[2] << 8) | (uint32) p[3];
    return true;
}

static bool IsAsciiLetter(uint8 c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

static bool TypeEquals(const char type[5], const char* name)
{
    return memcmp(type, name, 4) == 0;
}

static bool InflateZlib(const uint8* input, uint32 inputSize, std::string& output, uint32 maxOutput)
{
    output.clear();
    if (input == nullptr || inputSize == 0)
        return false;

    z_stream stream{};
    if (inflateInit(&stream) != Z_OK)
        return false;

    stream.next_in  = const_cast<Bytef*>(input);
    stream.avail_in = inputSize;

    uint8 tmp[4096];
    int ret = Z_OK;
    while (ret == Z_OK) {
        stream.next_out  = tmp;
        stream.avail_out = sizeof(tmp);
        ret              = inflate(&stream, Z_NO_FLUSH);
        const uint32 got = (uint32) (sizeof(tmp) - stream.avail_out);
        if (got > 0) {
            if (output.size() + got > maxOutput) {
                inflateEnd(&stream);
                output.clear();
                return false;
            }
            output.append(reinterpret_cast<char*>(tmp), got);
        }
        if (ret == Z_OK && stream.avail_in == 0 && stream.avail_out > 0)
            break;
    }

    inflateEnd(&stream);
    return ret == Z_STREAM_END;
}

static bool FindNull(const uint8* data, uint32 size, uint32 start, uint32& pos)
{
    if (data == nullptr || start > size)
        return false;
    for (uint32 i = start; i < size; i++) {
        if (data[i] == 0) {
            pos = i;
            return true;
        }
    }
    return false;
}

static std::string ColorTypeDetail(uint8 colorType)
{
    switch (colorType) {
    case 0:
        return "Grayscale";
    case 2:
        return "RGB";
    case 3:
        return "Palette";
    case 4:
        return "Gray+A";
    case 6:
        return "RGBA";
    default:
        return "Unknown color type";
    }
}

bool PNGFile::HasIssueContaining(std::string_view text) const
{
    for (const auto& issue : issues) {
        if (issue.find(text) != std::string::npos)
            return true;
    }
    return false;
}

static void ParseIHDR(PNGFile& png, const uint8* data, uint32 length, Chunk& chunk)
{
    if (length != 13) {
        png.issues.push_back("IHDR length is not 13 bytes");
        chunk.detail = "Invalid IHDR length";
        return;
    }

    png.width       = ((uint32) data[0] << 24) | ((uint32) data[1] << 16) | ((uint32) data[2] << 8) | data[3];
    png.height      = ((uint32) data[4] << 24) | ((uint32) data[5] << 16) | ((uint32) data[6] << 8) | data[7];
    png.bitDepth    = data[8];
    png.colorType   = data[9];
    png.compression = data[10];
    png.filter      = data[11];
    png.interlace   = data[12];
    png.hasIHDR     = true;

    LocalString<128> tmp;
    chunk.detail = tmp.Format("%u x %u, %u-bit %s", png.width, png.height, png.bitDepth, ColorTypeDetail(png.colorType).c_str());

    if (png.width == 0 || png.height == 0)
        png.issues.push_back("IHDR width or height is zero");
    if (png.width > MAX_PNG_DIMENSION || png.height > MAX_PNG_DIMENSION)
        png.issues.push_back("IHDR width or height exceeds the decoder limit");
    if (png.compression != 0)
        png.issues.push_back("IHDR compression method is not 0");
    if (png.filter != 0)
        png.issues.push_back("IHDR filter method is not 0");
    if (png.interlace > 1)
        png.issues.push_back("IHDR interlace method is invalid");

    bool depthOk = false;
    switch (png.colorType) {
    case 0:
        depthOk = png.bitDepth == 1 || png.bitDepth == 2 || png.bitDepth == 4 || png.bitDepth == 8 || png.bitDepth == 16;
        break;
    case 2:
    case 4:
    case 6:
        depthOk = png.bitDepth == 8 || png.bitDepth == 16;
        break;
    case 3:
        depthOk = png.bitDepth == 1 || png.bitDepth == 2 || png.bitDepth == 4 || png.bitDepth == 8;
        break;
    default:
        png.issues.push_back("IHDR color type is invalid");
        break;
    }
    if (!depthOk && (png.colorType == 0 || png.colorType == 2 || png.colorType == 3 || png.colorType == 4 || png.colorType == 6))
        png.issues.push_back("IHDR bit depth is invalid for the color type");
}

static void ParsePLTE(PNGFile& png, uint32 length, Chunk& chunk)
{
    png.hasPLTE = true;
    if (length == 0 || (length % 3) != 0 || length > 768)
        png.issues.push_back("PLTE length is invalid");
    LocalString<64> tmp;
    chunk.detail = tmp.Format("%u palette entries", length / 3);
}

static void ParseGAMA(PNGFile& png, const uint8* data, uint32 length, Chunk& chunk)
{
    if (length != 4) {
        png.issues.push_back("gAMA length is not 4 bytes");
        chunk.detail = "Invalid gAMA";
        return;
    }
    png.gamma   = ((uint32) data[0] << 24) | ((uint32) data[1] << 16) | ((uint32) data[2] << 8) | data[3];
    png.hasGAMA = true;
    LocalString<64> tmp;
    chunk.detail = tmp.Format("gamma %.5f", png.gamma / 100000.0);
}

static void ParseSRGB(PNGFile& png, const uint8* data, uint32 length, Chunk& chunk)
{
    if (length != 1) {
        png.issues.push_back("sRGB length is not 1 byte");
        chunk.detail = "Invalid sRGB";
        return;
    }
    png.srgbIntent = data[0];
    png.hasSRGB    = true;
    LocalString<64> tmp;
    chunk.detail = tmp.Format("intent %u", png.srgbIntent);
    if (png.srgbIntent > 3)
        png.issues.push_back("sRGB rendering intent is invalid");
}

static void ParsePHYS(PNGFile& png, const uint8* data, uint32 length, Chunk& chunk)
{
    if (length != 9) {
        png.issues.push_back("pHYs length is not 9 bytes");
        chunk.detail = "Invalid pHYs";
        return;
    }
    png.physX    = ((uint32) data[0] << 24) | ((uint32) data[1] << 16) | ((uint32) data[2] << 8) | data[3];
    png.physY    = ((uint32) data[4] << 24) | ((uint32) data[5] << 16) | ((uint32) data[6] << 8) | data[7];
    png.physUnit = data[8];
    png.hasPHYS  = true;
    LocalString<96> tmp;
    if (png.physUnit == 1)
        chunk.detail = tmp.Format("%u x %u px/m (%.1f x %.1f DPI)", png.physX, png.physY, png.physX * 0.0254, png.physY * 0.0254);
    else
        chunk.detail = tmp.Format("%u x %u (unit %u)", png.physX, png.physY, png.physUnit);
}

static void ParseTIME(PNGFile& png, const uint8* data, uint32 length, Chunk& chunk)
{
    if (length != 7) {
        png.issues.push_back("tIME length is not 7 bytes");
        chunk.detail = "Invalid tIME";
        return;
    }
    png.timeYear   = (uint16) ((data[0] << 8) | data[1]);
    png.timeMonth  = data[2];
    png.timeDay    = data[3];
    png.timeHour   = data[4];
    png.timeMinute = data[5];
    png.timeSecond = data[6];
    png.hasTIME    = true;
    LocalString<64> tmp;
    chunk.detail = tmp.Format("%04u-%02u-%02u %02u:%02u:%02u", png.timeYear, png.timeMonth, png.timeDay, png.timeHour, png.timeMinute, png.timeSecond);
}

static void ParseCHRM(PNGFile& png, uint32 length, Chunk& chunk)
{
    png.hasCHRM = true;
    if (length != 32)
        png.issues.push_back("cHRM length is not 32 bytes");
    chunk.detail = "Chromaticities";
}

static void ParseICCP(PNGFile& png, const uint8* data, uint32 length, Chunk& chunk)
{
    png.hasICCP = true;
    uint32 nul  = 0;
    if (!FindNull(data, length, 0, nul) || nul == 0 || nul > 79) {
        png.issues.push_back("iCCP profile name is missing or invalid");
        chunk.detail = "Invalid iCCP";
        return;
    }
    png.iccpName.assign(reinterpret_cast<const char*>(data), nul);
    chunk.detail = png.iccpName;
    if (nul + 2 > length)
        png.issues.push_back("iCCP chunk is truncated");
    else if (data[nul + 1] != 0)
        png.issues.push_back("iCCP compression method is not 0");
}

static void ParseSBIT(PNGFile& png, uint32 length, Chunk& chunk)
{
    LocalString<64> tmp;
    chunk.detail = tmp.Format("%u significant-bit bytes", length);
    if (length == 0 || length > 4)
        png.issues.push_back("sBIT length is invalid");
}

static void ParseBKGD(PNGFile& png, const uint8* data, uint32 length, Chunk& chunk)
{
    png.hasBKGD = true;
    LocalString<96> tmp;
    if (png.colorType == 3 && length == 1) {
        png.bkgdText = tmp.Format("palette index %u", data[0]);
    } else if ((png.colorType == 0 || png.colorType == 4) && length == 2) {
        const uint16 gray = (uint16) ((data[0] << 8) | data[1]);
        png.bkgdText      = tmp.Format("gray %u", gray);
    } else if ((png.colorType == 2 || png.colorType == 6) && length == 6) {
        const uint16 r = (uint16) ((data[0] << 8) | data[1]);
        const uint16 g = (uint16) ((data[2] << 8) | data[3]);
        const uint16 b = (uint16) ((data[4] << 8) | data[5]);
        png.bkgdText   = tmp.Format("RGB %u,%u,%u", r, g, b);
    } else {
        png.bkgdText = "present";
        png.issues.push_back("bKGD length does not match the color type");
    }
    chunk.detail = png.bkgdText;
}

static void ParseHIST(PNGFile& png, uint32 length, Chunk& chunk)
{
    LocalString<64> tmp;
    chunk.detail = tmp.Format("%u histogram entries", length / 2);
    if (!png.hasPLTE)
        png.issues.push_back("hIST appears without PLTE");
    if ((length % 2) != 0)
        png.issues.push_back("hIST length is not a multiple of 2");
}

static void ParseSPLT(PNGFile& png, const uint8* data, uint32 length, Chunk& chunk)
{
    uint32 nul = 0;
    if (!FindNull(data, length, 0, nul) || nul == 0 || nul > 79) {
        png.issues.push_back("sPLT palette name is missing or invalid");
        chunk.detail = "Invalid sPLT";
        return;
    }
    chunk.detail.assign(reinterpret_cast<const char*>(data), nul);
}

static void ParseTRNS(PNGFile& png, uint32 length, Chunk& chunk)
{
    LocalString<64> tmp;
    chunk.detail = tmp.Format("%u transparency bytes", length);
    if (png.colorType == 3 && !png.hasPLTE)
        png.issues.push_back("tRNS for a palette image appears without PLTE");
}

static void AddText(PNGFile& png, const char* chunkType, std::string keyword, std::string text, Chunk& chunk)
{
    TextEntry entry;
    entry.chunkType = chunkType;
    entry.keyword   = std::move(keyword);
    entry.text      = std::move(text);
    chunk.detail    = entry.keyword + " = " + entry.text;
    png.texts.push_back(std::move(entry));
}

static void ParseTEXT(PNGFile& png, const uint8* data, uint32 length, Chunk& chunk)
{
    uint32 nul = 0;
    if (!FindNull(data, length, 0, nul) || nul == 0 || nul > 79) {
        png.issues.push_back("tEXt keyword is missing or invalid");
        chunk.detail = "Invalid tEXt";
        return;
    }
    std::string keyword(reinterpret_cast<const char*>(data), nul);
    std::string text;
    if (nul + 1 < length)
        text.assign(reinterpret_cast<const char*>(data + nul + 1), length - nul - 1);
    AddText(png, "tEXt", std::move(keyword), std::move(text), chunk);
}

static void ParseZTXT(PNGFile& png, const uint8* data, uint32 length, Chunk& chunk)
{
    uint32 nul = 0;
    if (!FindNull(data, length, 0, nul) || nul == 0 || nul > 79) {
        png.issues.push_back("zTXt keyword is missing or invalid");
        chunk.detail = "Invalid zTXt";
        return;
    }
    std::string keyword(reinterpret_cast<const char*>(data), nul);
    if (nul + 2 > length) {
        png.issues.push_back("zTXt chunk is truncated");
        chunk.detail = keyword;
        return;
    }
    if (data[nul + 1] != 0) {
        png.issues.push_back("zTXt compression method is not 0");
        chunk.detail = keyword;
        return;
    }

    std::string text;
    const uint32 payloadOff = nul + 2;
    if (payloadOff < length) {
        if (!InflateZlib(data + payloadOff, length - payloadOff, text, MAX_TEXT_OUTPUT_SIZE)) {
            png.issues.push_back("zTXt decompression failed or exceeded the output size cap");
            chunk.detail = keyword + " (compressed)";
            TextEntry entry;
            entry.chunkType = "zTXt";
            entry.keyword   = keyword;
            entry.text      = "(compressed, could not decode)";
            png.texts.push_back(std::move(entry));
            return;
        }
    }
    AddText(png, "zTXt", std::move(keyword), std::move(text), chunk);
}

static void ParseITXT(PNGFile& png, const uint8* data, uint32 length, Chunk& chunk)
{
    uint32 nul = 0;
    if (!FindNull(data, length, 0, nul) || nul == 0 || nul > 79) {
        png.issues.push_back("iTXt keyword is missing or invalid");
        chunk.detail = "Invalid iTXt";
        return;
    }
    std::string keyword(reinterpret_cast<const char*>(data), nul);
    if (nul + 3 > length) {
        png.issues.push_back("iTXt chunk is truncated");
        chunk.detail = keyword;
        return;
    }

    const uint8 compressionFlag   = data[nul + 1];
    const uint8 compressionMethod = data[nul + 2];
    uint32 langEnd                = 0;
    if (!FindNull(data, length, nul + 3, langEnd)) {
        png.issues.push_back("iTXt language tag is not terminated");
        chunk.detail = keyword;
        return;
    }
    uint32 transEnd = 0;
    if (!FindNull(data, length, langEnd + 1, transEnd)) {
        png.issues.push_back("iTXt translated keyword is not terminated");
        chunk.detail = keyword;
        return;
    }

    const uint32 textOff = transEnd + 1;
    std::string text;
    if (compressionFlag == 0) {
        if (textOff < length)
            text.assign(reinterpret_cast<const char*>(data + textOff), length - textOff);
    } else if (compressionFlag == 1) {
        if (compressionMethod != 0) {
            png.issues.push_back("iTXt compression method is not 0");
            chunk.detail = keyword;
            return;
        }
        if (textOff < length && !InflateZlib(data + textOff, length - textOff, text, MAX_TEXT_OUTPUT_SIZE)) {
            png.issues.push_back("iTXt decompression failed or exceeded the output size cap");
            chunk.detail = keyword + " (compressed)";
            TextEntry entry;
            entry.chunkType = "iTXt";
            entry.keyword   = keyword;
            entry.text      = "(compressed, could not decode)";
            png.texts.push_back(std::move(entry));
            return;
        }
    } else {
        png.issues.push_back("iTXt compression flag is invalid");
        chunk.detail = keyword;
        return;
    }

    AddText(png, "iTXt", std::move(keyword), std::move(text), chunk);
}

static void ParseKnownChunk(PNGFile& png, Chunk& chunk, const uint8* data)
{
    if (TypeEquals(chunk.type, "IHDR")) {
        if (png.hasIHDR) {
            png.issues.push_back("Duplicate IHDR chunk");
            chunk.detail = "Duplicate IHDR";
            return;
        }
        ParseIHDR(png, data, chunk.length, chunk);
        return;
    }
    if (TypeEquals(chunk.type, "PLTE")) {
        ParsePLTE(png, chunk.length, chunk);
        return;
    }
    if (TypeEquals(chunk.type, "IDAT")) {
        png.hasIDAT = true;
        png.idatCount++;
        LocalString<64> tmp;
        chunk.detail = tmp.Format("%u bytes of image data", chunk.length);
        return;
    }
    if (TypeEquals(chunk.type, "IEND")) {
        png.hasIEND = true;
        if (chunk.length != 0)
            png.issues.push_back("IEND chunk length is not zero");
        chunk.detail = "End of image";
        return;
    }
    if (TypeEquals(chunk.type, "tRNS")) {
        ParseTRNS(png, chunk.length, chunk);
        return;
    }
    if (TypeEquals(chunk.type, "gAMA")) {
        ParseGAMA(png, data, chunk.length, chunk);
        return;
    }
    if (TypeEquals(chunk.type, "cHRM")) {
        ParseCHRM(png, chunk.length, chunk);
        return;
    }
    if (TypeEquals(chunk.type, "sRGB")) {
        ParseSRGB(png, data, chunk.length, chunk);
        return;
    }
    if (TypeEquals(chunk.type, "iCCP")) {
        ParseICCP(png, data, chunk.length, chunk);
        return;
    }
    if (TypeEquals(chunk.type, "pHYs")) {
        ParsePHYS(png, data, chunk.length, chunk);
        return;
    }
    if (TypeEquals(chunk.type, "sBIT")) {
        ParseSBIT(png, chunk.length, chunk);
        return;
    }
    if (TypeEquals(chunk.type, "bKGD")) {
        ParseBKGD(png, data, chunk.length, chunk);
        return;
    }
    if (TypeEquals(chunk.type, "hIST")) {
        ParseHIST(png, chunk.length, chunk);
        return;
    }
    if (TypeEquals(chunk.type, "sPLT")) {
        ParseSPLT(png, data, chunk.length, chunk);
        return;
    }
    if (TypeEquals(chunk.type, "tIME")) {
        ParseTIME(png, data, chunk.length, chunk);
        return;
    }
    if (TypeEquals(chunk.type, "tEXt")) {
        ParseTEXT(png, data, chunk.length, chunk);
        return;
    }
    if (TypeEquals(chunk.type, "zTXt")) {
        ParseZTXT(png, data, chunk.length, chunk);
        return;
    }
    if (TypeEquals(chunk.type, "iTXt")) {
        ParseITXT(png, data, chunk.length, chunk);
        return;
    }

    LocalString<64> tmp;
    chunk.detail = tmp.Format("Unknown/private chunk, %u bytes", chunk.length);
}

bool PNGFile::Parse(BufferView buf)
{
    chunks.clear();
    texts.clear();
    issues.clear();
    hasIHDR = hasPLTE = hasIDAT = hasIEND = false;
    hasGAMA = hasSRGB = hasPHYS = hasTIME = false;
    hasCHRM = hasICCP = hasBKGD = false;
    width = height = 0;
    bitDepth = colorType = compression = filter = interlace = 0;
    gamma = srgbIntent = 0;
    physX = physY = physUnit = 0;
    timeYear                 = 0;
    timeMonth = timeDay = timeHour = timeMinute = timeSecond = 0;
    iccpName.clear();
    bkgdText.clear();
    idatCount     = 0;
    trailingBytes = 0;

    const uint64 size = buf.GetLength();
    if (buf.GetData() == nullptr || size == 0) {
        issues.push_back("File is empty");
        return false;
    }
    if (size < SIGNATURE_SIZE) {
        issues.push_back("File is shorter than the 8-byte PNG signature");
        return false;
    }
    if (!MatchesSignature(buf)) {
        issues.push_back("PNG signature is missing or invalid");
        return false;
    }

    uint64 offset   = SIGNATURE_SIZE;
    bool seenIDAT   = false;
    bool idatClosed = false;
    bool firstChunk = true;

    while (offset < size) {
        if (hasIEND) {
            trailingBytes = size - offset;
            issues.push_back("Trailing data after IEND");
            break;
        }

        if (size - offset < CHUNK_OVERHEAD) {
            issues.push_back("Truncated chunk header");
            Chunk chunk;
            chunk.offset    = offset;
            chunk.truncated = true;
            chunk.detail    = "Truncated chunk header";
            if (size - offset >= 8) {
                memcpy(chunk.type, buf.GetData() + offset + 4, 4);
                chunk.type[4] = 0;
            }
            chunks.push_back(chunk);
            break;
        }

        uint32 length = 0;
        if (!ReadU32BE(buf, offset, length)) {
            issues.push_back("Unable to read chunk length");
            break;
        }

        Chunk chunk;
        chunk.offset = offset;
        memcpy(chunk.type, buf.GetData() + offset + 4, 4);
        chunk.type[4]  = 0;
        chunk.critical = (chunk.type[0] >= 'A' && chunk.type[0] <= 'Z');
        chunk.length   = length;

        for (uint32 i = 0; i < 4; i++) {
            if (!IsAsciiLetter((uint8) chunk.type[i])) {
                issues.push_back("Chunk type contains a non-letter byte");
                break;
            }
        }

        if (length > MAX_CHUNK_LENGTH) {
            LocalString<96> tmp;
            issues.push_back(std::string(tmp.Format("Chunk length 0x%X exceeds the PNG maximum of 0x7FFFFFFF", length)));
            chunk.truncated = true;
            chunk.detail    = "Chunk length is too large";
            chunks.push_back(chunk);
            break;
        }

        // offset + 12 + length must stay inside the file. Subtraction avoids 64-bit overflow.
        if (length > size - offset - CHUNK_OVERHEAD) {
            issues.push_back("Truncated chunk payload");
            chunk.truncated = true;
            chunk.detail    = "Truncated chunk payload";
            chunks.push_back(chunk);
            break;
        }

        const uint8* typeAndData = buf.GetData() + offset + 4;
        const uint32 crcBytes    = 4 + length;
        chunk.computedCrc        = (uint32) crc32(0L, typeAndData, crcBytes);
        if (!ReadU32BE(buf, offset + 8 + length, chunk.storedCrc)) {
            issues.push_back("Unable to read chunk CRC");
            chunk.truncated = true;
            chunks.push_back(chunk);
            break;
        }
        chunk.crcValid = (chunk.storedCrc == chunk.computedCrc);
        if (!chunk.crcValid) {
            LocalString<128> tmp;
            issues.push_back(std::string(tmp.Format("CRC mismatch in %s chunk at offset %llu", chunk.type, offset)));
        }

        const uint8* data = buf.GetData() + offset + 8;

        if (firstChunk && !TypeEquals(chunk.type, "IHDR"))
            issues.push_back("First chunk is not IHDR");
        firstChunk = false;

        if (TypeEquals(chunk.type, "PLTE") && seenIDAT)
            issues.push_back("PLTE appears after IDAT");
        if (TypeEquals(chunk.type, "IDAT")) {
            if (idatClosed)
                issues.push_back("IDAT chunks are not consecutive");
            seenIDAT = true;
        } else if (seenIDAT && !TypeEquals(chunk.type, "IEND")) {
            idatClosed = true;
        }

        ParseKnownChunk(*this, chunk, data);
        chunks.push_back(chunk);

        offset += CHUNK_OVERHEAD + (uint64) length;

        if (TypeEquals(chunk.type, "IEND")) {
            hasIEND = true;
            if (offset < size) {
                trailingBytes = size - offset;
                issues.push_back("Trailing data after IEND");
            }
            break;
        }
    }

    if (!hasIHDR)
        issues.push_back("Missing IHDR chunk");
    if (!hasIEND)
        issues.push_back("Missing IEND chunk");
    if (hasIHDR && colorType == 3 && !hasPLTE)
        issues.push_back("Indexed image is missing PLTE");
    if (hasIHDR && !hasIDAT)
        issues.push_back("Missing IDAT chunk");

    return hasIHDR;
}

bool PNGFile::Update()
{
    Buffer storage;
    auto bf = obj->GetData().GetEntireFile();
    if (bf.IsValid() == false) {
        storage = obj->GetData().CopyEntireFile();
        CHECK(storage.IsValid(), false, "Fail to copy entire file");
        bf = (BufferView) storage;
    }
    return Parse(bf);
}

bool PNGFile::DecodeToImage(BufferView buf, Image& img)
{
    CHECK(buf.GetData() != nullptr, false, "");
    CHECK(buf.GetLength() > 0 && buf.GetLength() <= 0xFFFFFFFF, false, "");

#ifdef BUILD_FOR_WASM
    return img.Create(buf);
#else
    png_image image{};
    image.version = PNG_IMAGE_VERSION;
    CHECK(png_image_begin_read_from_memory(&image, buf.GetData(), buf.GetLength()) != 0, false, "Failed to read PNG from memory");

    image.format = PNG_FORMAT_BGRA; // matches AppCUI::Graphics::Pixel (Blue, Green, Red, Alpha)
    if (image.width == 0 || image.height == 0 || image.width > MAX_PNG_DIMENSION || image.height > MAX_PNG_DIMENSION) {
        png_image_free(&image);
        return false;
    }

    if (!img.Create(image.width, image.height)) {
        png_image_free(&image);
        return false;
    }

    if (png_image_finish_read(&image, nullptr, img.GetPixelsBuffer(), 0, nullptr) == 0) {
        png_image_free(&image);
        return false;
    }
    return true;
#endif
}

bool PNGFile::LoadImageToObject(Image& img, uint32 index)
{
    Buffer buf;
    auto bf = obj->GetData().GetEntireFile();
    if (bf.IsValid() == false) {
        buf = obj->GetData().CopyEntireFile();
        CHECK(buf.IsValid(), false, "Fail to copy entire file");
        bf = (BufferView) buf;
    }
    CHECK(DecodeToImage(bf, img), false, "");
    return true;
}

GView::Utils::JsonBuilderInterface* PNGFile::GetSmartAssistantContext(const std::string_view& prompt, std::string_view displayPrompt)
{
    auto builder = GView::Utils::JsonBuilderInterface::Create();
    builder->AddU16String("Name", obj->GetName());
    builder->AddUInt("ContentSize", obj->GetData().GetSize());
    builder->AddUInt("Width", width);
    builder->AddUInt("Height", height);
    builder->AddUInt("BitDepth", bitDepth);
    builder->AddUInt("ColorType", colorType);
    builder->AddUInt("ChunkCount", chunks.size());
    return builder;
}
