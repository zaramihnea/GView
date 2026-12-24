#pragma once

#include "GView.hpp"

namespace GView
{
namespace Type
{
    namespace GIF
    {
        // keys of the panels (configurable from the "Keyboard shortcuts" window)
        inline GView::StandardPanelKeys PANEL_KEYS;

        constexpr uint32 MAX_GIF_FRAMES    = 1024;
        constexpr uint32 MAX_GIF_BLOCKS    = 8192;
        constexpr uint32 MAX_GIF_DIMENSION = 8192;
        constexpr uint32 MAX_COMMENT_BYTES = 64 * 1024;
        constexpr uint64 MAX_DECODE_BYTES  = 256ULL * 1024 * 1024;

        constexpr uint8 GIF_IMAGE_SEPARATOR = 0x2C;
        constexpr uint8 GIF_EXTENSION       = 0x21;
        constexpr uint8 GIF_TRAILER         = 0x3B;
        constexpr uint8 GIF_GRAPHIC_CONTROL = 0xF9;
        constexpr uint8 GIF_COMMENT         = 0xFE;
        constexpr uint8 GIF_APPLICATION     = 0xFF;
        constexpr uint8 GIF_PLAIN_TEXT      = 0x01;

        struct LogicalScreen {
            uint16 width;
            uint16 height;
            uint8 packed;
            uint8 backgroundColorIndex;
            uint8 pixelAspectRatio;
        };

        struct Block {
            uint64 offset;
            uint64 size;
            std::string name;
        };

        struct Frame {
            uint64 offset;
            uint64 size;
            uint16 left;
            uint16 top;
            uint16 width;
            uint16 height;
            uint16 delayCs;
            uint8 disposal;
            uint8 transparentIndex;
            bool hasTransparency;
            bool interlaced;
            bool hasLocalColorTable;
            uint16 localColorTableEntries;
        };

        class GIFFile : public TypeInterface, public View::ImageViewer::LoadImageInterface
        {
          public:
            char version[4]{};
            LogicalScreen screen{};
            bool hasGlobalColorTable;
            uint32 globalColorTableEntries;
            uint64 globalColorTableOffset;
            uint64 globalColorTableSize;
            bool hasLoopCount;
            uint16 loopCount;
            uint32 totalDurationCs;
            bool hasTrailer;
            bool tooManyFrames;
            std::vector<Frame> frames;
            std::vector<Block> blocks;
            std::vector<std::string> comments;
            std::vector<std::string> warnings;
            std::vector<Image> decodedFrames;
            bool decoded;

            Reference<GView::Utils::SelectionZoneInterface> selectionZoneInterface;

          public:
            GIFFile();
            virtual ~GIFFile()
            {
            }

            bool Parse(BufferView buf);
            bool Decode(BufferView buf);
            bool Update();

            std::string_view GetTypeName() override
            {
                return "GIF";
            }
            void RunCommand(std::string_view) override
            {
            }
            bool UpdateKeys(KeyboardControlsInterface* interface) override
            {
                PANEL_KEYS.Register(interface, true, false);
                return true;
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

            GView::Utils::JsonBuilderInterface* GetSmartAssistantContext(const std::string_view& prompt, std::string_view displayPrompt) override;
        };

        namespace Panels
        {
            class Information : public AppCUI::Controls::TabPage
            {
                Reference<GView::Type::GIF::GIFFile> gif;
                Reference<AppCUI::Controls::ListView> general;
                Reference<AppCUI::Controls::ListView> issues;

                void UpdateGeneralInformation();
                void UpdateIssues();
                void RecomputePanelsPositions();

              public:
                Information(Reference<GView::Type::GIF::GIFFile> gif);

                void Update();
                virtual void OnAfterResize(int newWidth, int newHeight) override
                {
                    RecomputePanelsPositions();
                }
            };

            class Frames : public AppCUI::Controls::TabPage
            {
                Reference<GView::Type::GIF::GIFFile> gif;
                Reference<GView::View::WindowInterface> win;
                Reference<AppCUI::Controls::ListView> list;

                void GoToSelectedFrame();
                void SelectCurrentFrame();

              public:
                Frames(Reference<GView::Type::GIF::GIFFile> gif, Reference<GView::View::WindowInterface> win);
                bool OnUpdateCommandBar(AppCUI::Application::CommandBar& commandBar) override;
                bool OnEvent(Reference<Control> ctrl, Event evnt, int controlID) override;
                void Update();
            };
        }; // namespace Panels
    } // namespace GIF
} // namespace Type
} // namespace GView
