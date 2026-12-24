#pragma once

#include "GView.hpp"

namespace GView
{
namespace Type
{
    namespace PNG
    {
        inline GView::StandardPanelKeys PANEL_KEYS;

        constexpr uint8 SIGNATURE[8]          = { 0x89, 0x50, 0x4E, 0x47, 0x0D, 0x0A, 0x1A, 0x0A };
        constexpr uint32 SIGNATURE_SIZE       = 8;
        constexpr uint32 CHUNK_HEADER_SIZE    = 8; // length[4] + type[4]
        constexpr uint32 CHUNK_CRC_SIZE       = 4;
        constexpr uint32 CHUNK_OVERHEAD       = 12; // length + type + crc
        constexpr uint32 MAX_CHUNK_LENGTH     = 0x7FFFFFFF;
        constexpr uint32 MAX_TEXT_OUTPUT_SIZE = 1024 * 1024; // 1 MiB cap against zip bombs
        constexpr uint32 MAX_PNG_DIMENSION    = 16384;

        inline bool MatchesSignature(BufferView buf)
        {
            if (buf.GetLength() < SIGNATURE_SIZE)
                return false;
            return memcmp(buf.GetData(), SIGNATURE, SIGNATURE_SIZE) == 0;
        }

        struct Chunk {
            uint64 offset{ 0 }; // file offset of the 4-byte length field
            uint32 length{ 0 };
            char type[5]{};
            uint32 storedCrc{ 0 };
            uint32 computedCrc{ 0 };
            bool crcValid{ false };
            bool truncated{ false };
            bool critical{ false };
            std::string detail;
        };

        struct TextEntry {
            std::string chunkType;
            std::string keyword;
            std::string text;
        };

        class PNGFile : public TypeInterface, public View::ImageViewer::LoadImageInterface
        {
          public:
            std::vector<Chunk> chunks;
            std::vector<TextEntry> texts;
            std::vector<std::string> issues;

            bool hasIHDR{ false };
            bool hasPLTE{ false };
            bool hasIDAT{ false };
            bool hasIEND{ false };
            bool hasGAMA{ false };
            bool hasSRGB{ false };
            bool hasPHYS{ false };
            bool hasTIME{ false };
            bool hasCHRM{ false };
            bool hasICCP{ false };
            bool hasBKGD{ false };

            uint32 width{ 0 };
            uint32 height{ 0 };
            uint8 bitDepth{ 0 };
            uint8 colorType{ 0 };
            uint8 compression{ 0 };
            uint8 filter{ 0 };
            uint8 interlace{ 0 };

            uint32 gamma{ 0 };
            uint8 srgbIntent{ 0 };
            uint32 physX{ 0 };
            uint32 physY{ 0 };
            uint8 physUnit{ 0 };
            uint16 timeYear{ 0 };
            uint8 timeMonth{ 0 };
            uint8 timeDay{ 0 };
            uint8 timeHour{ 0 };
            uint8 timeMinute{ 0 };
            uint8 timeSecond{ 0 };
            std::string iccpName;
            std::string bkgdText;

            uint32 idatCount{ 0 };
            uint64 trailingBytes{ 0 };

            Reference<GView::Utils::SelectionZoneInterface> selectionZoneInterface;

          public:
            PNGFile();
            virtual ~PNGFile()
            {
            }

            bool Parse(BufferView buf);
            bool Update();
            static bool DecodeToImage(BufferView buf, Image& img);

            std::string_view GetTypeName() override
            {
                return "PNG";
            }
            void RunCommand(std::string_view) override
            {
            }

            bool LoadImageToObject(Image& img, uint32 index) override;

            uint32 GetSelectionZonesCount() override
            {
                CHECK(selectionZoneInterface.IsValid(), 0, "");
                return selectionZoneInterface->GetSelectionZonesCount();
            }

            TypeInterface::SelectionZone GetSelectionZone(uint32 index) override
            {
                static auto d = TypeInterface::SelectionZone{ 0, 0 };
                CHECK(selectionZoneInterface.IsValid(), d, "");
                CHECK(index < selectionZoneInterface->GetSelectionZonesCount(), d, "");

                return selectionZoneInterface->GetSelectionZone(index);
            }

            bool UpdateKeys(KeyboardControlsInterface* interface) override
            {
                PANEL_KEYS.Register(interface, true, false);
                return true;
            }

            GView::Utils::JsonBuilderInterface* GetSmartAssistantContext(const std::string_view& prompt, std::string_view displayPrompt) override;

            bool HasIssueContaining(std::string_view text) const;
        };

        namespace Panels
        {
            class Information : public AppCUI::Controls::TabPage
            {
                Reference<GView::Type::PNG::PNGFile> png;
                Reference<AppCUI::Controls::ListView> general;
                Reference<AppCUI::Controls::ListView> issues;

                void UpdateGeneralInformation();
                void UpdateIssues();
                void RecomputePanelsPositions();

              public:
                Information(Reference<GView::Type::PNG::PNGFile> png);

                void Update();
                virtual void OnAfterResize(int newWidth, int newHeight) override
                {
                    RecomputePanelsPositions();
                }
            };

            class Chunks : public AppCUI::Controls::TabPage
            {
                Reference<GView::Type::PNG::PNGFile> png;
                Reference<GView::View::WindowInterface> win;
                Reference<AppCUI::Controls::ListView> list;

                void GoToSelectedChunk();
                void SelectCurrentChunk();

              public:
                Chunks(Reference<GView::Type::PNG::PNGFile> png, Reference<GView::View::WindowInterface> win);
                bool OnUpdateCommandBar(AppCUI::Application::CommandBar& commandBar) override;
                bool OnEvent(Reference<Control> ctrl, Event evnt, int controlID) override;
                void Update();
            };
        }; // namespace Panels
    } // namespace PNG
} // namespace Type
} // namespace GView
