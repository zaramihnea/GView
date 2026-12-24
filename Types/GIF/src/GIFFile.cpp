#include "gif.hpp"

// Declarations from the vendored stb_image decoder (implementation is in stb_image_impl.cpp).
extern "C" {
unsigned char* stbi_load_gif_from_memory(unsigned char const* buffer, int len, int** delays, int* x, int* y, int* z, int* comp, int req_comp);
void stbi_image_free(void* retval_from_stbi_load);
}

using namespace GView::Type::GIF;

namespace
{
struct Reader {
    const uint8* data;
    uint32 size;
    uint32 pos;

    Reader(BufferView buf) : data(buf.GetData()), size(buf.GetLength()), pos(0)
    {
    }

    uint32 Remaining() const
    {
        return (pos < size) ? (size - pos) : 0;
    }

    bool ReadU8(uint8& value)
    {
        if (pos >= size)
            return false;
        value = data[pos++];
        return true;
    }

    bool ReadU16(uint16& value)
    {
        if (Remaining() < 2)
            return false;
        value = (uint16) (data[pos] | ((uint16) data[pos + 1] << 8));
        pos += 2;
        return true;
    }

    bool Skip(uint32 count)
    {
        if (Remaining() < count)
            return false;
        pos += count;
        return true;
    }

    bool ReadBytes(void* dest, uint32 count)
    {
        if (Remaining() < count)
            return false;
        memcpy(dest, data + pos, count);
        pos += count;
        return true;
    }
};

uint32 ColorTableBytes(uint8 packed)
{
    return 3U * (2U << (packed & 7));
}

bool SkipSubBlocks(Reader& reader, std::string* text, uint32 maxText)
{
    while (true) {
        uint8 length = 0;
        if (!reader.ReadU8(length))
            return false;
        if (length == 0)
            return true;
        if (reader.Remaining() < length)
            return false;
        if (text != nullptr && text->size() < maxText) {
            const uint32 room = maxText - (uint32) text->size();
            const uint32 take = (length < room) ? length : room;
            text->append(reinterpret_cast<const char*>(reader.data + reader.pos), take);
        }
        if (!reader.Skip(length))
            return false;
    }
}
} // namespace

GIFFile::GIFFile()
{
    hasGlobalColorTable     = false;
    globalColorTableEntries = 0;
    globalColorTableOffset  = 0;
    globalColorTableSize    = 0;
    hasLoopCount            = false;
    loopCount               = 0;
    totalDurationCs         = 0;
    hasTrailer              = false;
    tooManyFrames           = false;
    decoded                 = false;
    memset(&screen, 0, sizeof(screen));
}

bool GIFFile::Parse(BufferView buf)
{
    version[0] = 0;
    memset(&screen, 0, sizeof(screen));
    hasGlobalColorTable     = false;
    globalColorTableEntries = 0;
    globalColorTableOffset  = 0;
    globalColorTableSize    = 0;
    hasLoopCount            = false;
    loopCount               = 0;
    totalDurationCs         = 0;
    hasTrailer              = false;
    tooManyFrames           = false;
    frames.clear();
    blocks.clear();
    comments.clear();
    warnings.clear();
    decodedFrames.clear();
    decoded = false;

    Reader reader(buf);
    if (reader.size < 13) {
        warnings.push_back("File is too small to contain a GIF header and logical screen descriptor.");
        return false;
    }

    char signature[6]{};
    if (!reader.ReadBytes(signature, 6))
        return false;
    if (memcmp(signature, "GIF87a", 6) != 0 && memcmp(signature, "GIF89a", 6) != 0) {
        warnings.push_back("Missing GIF87a/GIF89a signature.");
        return false;
    }
    memcpy(version, signature + 3, 3);
    version[3] = 0;
    blocks.push_back({ 0, 6, "Header" });

    const uint32 lsdOffset = reader.pos;
    if (!reader.ReadU16(screen.width) || !reader.ReadU16(screen.height) || !reader.ReadU8(screen.packed) || !reader.ReadU8(screen.backgroundColorIndex) ||
        !reader.ReadU8(screen.pixelAspectRatio)) {
        warnings.push_back("Truncated logical screen descriptor.");
        return false;
    }
    blocks.push_back({ lsdOffset, 7, "Logical Screen Descriptor" });

    if (screen.width == 0 || screen.height == 0)
        warnings.push_back("Logical screen has a zero width or height.");
    if (screen.width > MAX_GIF_DIMENSION || screen.height > MAX_GIF_DIMENSION)
        warnings.push_back("Logical screen is larger than the decoder limit.");

    bool colorTableComplete = true;
    if (screen.packed & 0x80) {
        hasGlobalColorTable     = true;
        globalColorTableEntries = 2U << (screen.packed & 7);
        globalColorTableOffset  = reader.pos;
        globalColorTableSize    = ColorTableBytes(screen.packed);
        if (!reader.Skip((uint32) globalColorTableSize)) {
            warnings.push_back("Truncated global color table.");
            globalColorTableSize = reader.size - globalColorTableOffset;
            colorTableComplete   = false;
        }
        blocks.push_back({ globalColorTableOffset, globalColorTableSize, "Global Color Table" });
    }

    bool pendingGce          = false;
    uint16 pendingDelay      = 0;
    uint8 pendingDisposal    = 0;
    uint8 pendingTransparent = 0;
    bool pendingHasTrans     = false;
    uint32 parsedFrameCount  = 0;

    while (colorTableComplete && reader.Remaining() > 0) {
        if (blocks.size() >= MAX_GIF_BLOCKS) {
            warnings.push_back("Stopped parsing after too many blocks.");
            break;
        }

        const uint32 blockOffset = reader.pos;
        uint8 marker             = 0;
        if (!reader.ReadU8(marker))
            break;

        if (marker == GIF_TRAILER) {
            hasTrailer = true;
            blocks.push_back({ blockOffset, 1, "Trailer" });
            break;
        }

        if (marker == GIF_IMAGE_SEPARATOR) {
            Frame frame{};
            uint8 packed = 0;
            if (!reader.ReadU16(frame.left) || !reader.ReadU16(frame.top) || !reader.ReadU16(frame.width) || !reader.ReadU16(frame.height) ||
                !reader.ReadU8(packed)) {
                warnings.push_back("Truncated image descriptor.");
                blocks.push_back({ blockOffset, reader.size - blockOffset, "Image (truncated)" });
                break;
            }

            frame.interlaced             = (packed & 0x40) != 0;
            frame.hasLocalColorTable     = (packed & 0x80) != 0;
            frame.localColorTableEntries = frame.hasLocalColorTable ? (uint16) (2U << (packed & 7)) : 0;
            if (pendingGce) {
                frame.delayCs          = pendingDelay;
                frame.disposal         = pendingDisposal;
                frame.hasTransparency  = pendingHasTrans;
                frame.transparentIndex = pendingTransparent;
                pendingGce             = false;
            }

            if (frame.hasLocalColorTable) {
                const uint32 lctBytes = 3U * frame.localColorTableEntries;
                if (!reader.Skip(lctBytes)) {
                    warnings.push_back("Truncated local color table.");
                    frame.offset = blockOffset;
                    frame.size   = reader.size - blockOffset;
                    frames.push_back(frame);
                    blocks.push_back({ blockOffset, frame.size, "Frame (truncated)" });
                    break;
                }
            }

            uint8 lzwMin = 0;
            if (!reader.ReadU8(lzwMin)) {
                warnings.push_back("Missing LZW minimum code size.");
                frame.offset = blockOffset;
                frame.size   = reader.size - blockOffset;
                frames.push_back(frame);
                blocks.push_back({ blockOffset, frame.size, "Frame (truncated)" });
                break;
            }
            if (lzwMin < 2 || lzwMin > 8)
                warnings.push_back("LZW minimum code size is outside the legal 2..8 range.");

            if (!SkipSubBlocks(reader, nullptr, 0)) {
                warnings.push_back("Truncated image data sub-blocks.");
                frame.offset = blockOffset;
                frame.size   = reader.size - blockOffset;
                frames.push_back(frame);
                blocks.push_back({ blockOffset, frame.size, "Frame (truncated)" });
                break;
            }

            frame.offset = blockOffset;
            frame.size   = reader.pos - blockOffset;
            parsedFrameCount++;
            if (frames.size() >= MAX_GIF_FRAMES) {
                tooManyFrames = true;
                warnings.push_back("Stopped recording frames after the maximum frame count.");
            } else {
                frames.push_back(frame);
                totalDurationCs += frame.delayCs;
            }

            LocalString<64> name;
            name.Format("Frame #%u", parsedFrameCount);
            blocks.push_back({ blockOffset, frame.size, name.GetText() });
            continue;
        }

        if (marker == GIF_EXTENSION) {
            uint8 label = 0;
            if (!reader.ReadU8(label)) {
                warnings.push_back("Truncated extension introducer.");
                blocks.push_back({ blockOffset, reader.size - blockOffset, "Extension (truncated)" });
                break;
            }

            if (label == GIF_GRAPHIC_CONTROL) {
                uint8 blockSize  = 0;
                uint8 packed     = 0;
                uint16 delay     = 0;
                uint8 trans      = 0;
                uint8 terminator = 0;
                if (!reader.ReadU8(blockSize) || blockSize != 4 || !reader.ReadU8(packed) || !reader.ReadU16(delay) || !reader.ReadU8(trans) ||
                    !reader.ReadU8(terminator)) {
                    warnings.push_back("Truncated or invalid graphic control extension.");
                    blocks.push_back({ blockOffset, reader.size - blockOffset, "Graphic Control (truncated)" });
                    break;
                }
                pendingGce         = true;
                pendingDelay       = delay;
                pendingDisposal    = (packed >> 2) & 7;
                pendingHasTrans    = (packed & 1) != 0;
                pendingTransparent = trans;
                blocks.push_back({ blockOffset, reader.pos - blockOffset, "Graphic Control Extension" });
                continue;
            }

            if (label == GIF_COMMENT) {
                std::string text;
                if (!SkipSubBlocks(reader, &text, MAX_COMMENT_BYTES)) {
                    warnings.push_back("Truncated comment extension.");
                    blocks.push_back({ blockOffset, reader.size - blockOffset, "Comment (truncated)" });
                    break;
                }
                comments.push_back(text);
                blocks.push_back({ blockOffset, reader.pos - blockOffset, "Comment Extension" });
                continue;
            }

            if (label == GIF_APPLICATION) {
                uint8 blockSize = 0;
                char ident[8]{};
                char auth[3]{};
                if (!reader.ReadU8(blockSize) || blockSize != 11 || !reader.ReadBytes(ident, 8) || !reader.ReadBytes(auth, 3)) {
                    warnings.push_back("Truncated application extension.");
                    blocks.push_back({ blockOffset, reader.size - blockOffset, "Application (truncated)" });
                    break;
                }

                std::string appData;
                if (!SkipSubBlocks(reader, &appData, 256)) {
                    warnings.push_back("Truncated application extension data.");
                    blocks.push_back({ blockOffset, reader.size - blockOffset, "Application (truncated)" });
                    break;
                }

                const bool isNetscape = memcmp(ident, "NETSCAPE", 8) == 0 && memcmp(auth, "2.0", 3) == 0;
                const bool isAnimExts = memcmp(ident, "ANIMEXTS", 8) == 0 && memcmp(auth, "1.0", 3) == 0;
                if ((isNetscape || isAnimExts) && appData.size() >= 3 && (uint8) appData[0] == 1) {
                    hasLoopCount = true;
                    loopCount    = (uint16) ((uint8) appData[1] | ((uint16) (uint8) appData[2] << 8));
                }
                blocks.push_back({ blockOffset, reader.pos - blockOffset, "Application Extension" });
                continue;
            }

            if (label == GIF_PLAIN_TEXT) {
                uint8 blockSize = 0;
                if (!reader.ReadU8(blockSize) || !reader.Skip(blockSize)) {
                    warnings.push_back("Truncated plain text extension.");
                    blocks.push_back({ blockOffset, reader.size - blockOffset, "Plain Text (truncated)" });
                    break;
                }
                if (!SkipSubBlocks(reader, nullptr, 0)) {
                    warnings.push_back("Truncated plain text data.");
                    blocks.push_back({ blockOffset, reader.size - blockOffset, "Plain Text (truncated)" });
                    break;
                }
                blocks.push_back({ blockOffset, reader.pos - blockOffset, "Plain Text Extension" });
                continue;
            }

            if (!SkipSubBlocks(reader, nullptr, 0)) {
                warnings.push_back("Truncated unknown extension.");
                blocks.push_back({ blockOffset, reader.size - blockOffset, "Unknown Extension (truncated)" });
                break;
            }
            blocks.push_back({ blockOffset, reader.pos - blockOffset, "Unknown Extension" });
            continue;
        }

        warnings.push_back("Unexpected byte while walking GIF blocks.");
        blocks.push_back({ blockOffset, 1, "Unknown" });
        break;
    }

    if (!hasTrailer)
        warnings.push_back("Missing GIF trailer (0x3B).");
    if (frames.empty())
        warnings.push_back("No image frames were found.");

    return true;
}

bool GIFFile::Decode(BufferView buf)
{
    decodedFrames.clear();
    decoded = false;

    if (buf.GetData() == nullptr || buf.GetLength() < 13)
        return false;
    if (screen.width == 0 || screen.height == 0)
        return false;
    if (screen.width > MAX_GIF_DIMENSION || screen.height > MAX_GIF_DIMENSION)
        return false;
    if (tooManyFrames) {
        warnings.push_back("Refusing to decode a GIF with more frames than the safety limit.");
        return false;
    }

    const uint64 canvasBytes  = (uint64) screen.width * (uint64) screen.height * 4ULL;
    const uint64 budgetFrames = frames.empty() ? 1ULL : (uint64) frames.size();
    if (canvasBytes == 0 || canvasBytes > MAX_DECODE_BYTES / budgetFrames) {
        warnings.push_back("Refusing to decode a GIF whose frames would exceed the memory budget.");
        return false;
    }

    int width             = 0;
    int height            = 0;
    int count             = 0;
    int comp              = 0;
    int* delays           = nullptr;
    unsigned char* pixels = stbi_load_gif_from_memory(buf.GetData(), (int) buf.GetLength(), &delays, &width, &height, &count, &comp, 4);
    if (pixels == nullptr || width <= 0 || height <= 0 || count <= 0) {
        if (delays)
            stbi_image_free(delays);
        if (pixels)
            stbi_image_free(pixels);
        warnings.push_back("stb_image failed to decode the GIF frames.");
        return false;
    }

    if ((uint32) width != screen.width || (uint32) height != screen.height)
        warnings.push_back("Decoded canvas size differs from the logical screen descriptor.");

    const uint32 frameCount = ((uint32) count > MAX_GIF_FRAMES) ? MAX_GIF_FRAMES : (uint32) count;
    decodedFrames.reserve(frameCount);
    for (uint32 i = 0; i < frameCount; i++) {
        Image image;
        if (!image.Create((uint32) width, (uint32) height)) {
            stbi_image_free(pixels);
            if (delays)
                stbi_image_free(delays);
            decodedFrames.clear();
            return false;
        }

        Pixel* dest              = image.GetPixelsBuffer();
        const unsigned char* src = pixels + ((size_t) i * (size_t) width * (size_t) height * 4);
        const uint32 pixelCount  = (uint32) width * (uint32) height;
        for (uint32 p = 0; p < pixelCount; p++) {
            dest[p]       = Pixel(src[0], src[1], src[2]);
            dest[p].Alpha = src[3];
            src += 4;
        }
        decodedFrames.push_back(std::move(image));
    }

    stbi_image_free(pixels);
    if (delays)
        stbi_image_free(delays);

    decoded = true;
    return true;
}

bool GIFFile::Update()
{
    Buffer buf;
    auto bf = obj->GetData().GetEntireFile();
    if (bf.IsValid() == false) {
        buf = obj->GetData().CopyEntireFile();
        CHECK(buf.IsValid(), false, "Fail to copy Entire file");
        bf = (BufferView) buf;
    }
    CHECK(Parse(bf), false, "");
    Decode(bf);
    return true;
}

bool GIFFile::LoadImageToObject(Image& img, uint32 index)
{
    if (!decoded) {
        Buffer buf;
        auto bf = obj->GetData().GetEntireFile();
        if (bf.IsValid() == false) {
            buf = obj->GetData().CopyEntireFile();
            CHECK(buf.IsValid(), false, "Fail to copy Entire file");
            bf = (BufferView) buf;
        }
        CHECK(Decode(bf), false, "");
    }

    CHECK(index < decodedFrames.size(), false, "Invalid image index: %u", index);
    img = decodedFrames[index];
    return img.GetPixelsBuffer() != nullptr;
}

GView::Utils::JsonBuilderInterface* GIFFile::GetSmartAssistantContext(const std::string_view& prompt, std::string_view displayPrompt)
{
    auto builder = GView::Utils::JsonBuilderInterface::Create();
    builder->AddU16String("Name", obj->GetName());
    builder->AddUInt("ContentSize", obj->GetData().GetSize());
    builder->AddUInt("Width", screen.width);
    builder->AddUInt("Height", screen.height);
    builder->AddUInt("FramesCount", frames.size());
    return builder;
}
