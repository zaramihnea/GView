#include "png.hpp"

using namespace AppCUI;
using namespace AppCUI::Utils;
using namespace AppCUI::Application;
using namespace AppCUI::Controls;
using namespace GView::Utils;
using namespace GView::Type;
using namespace GView;
using namespace GView::View;

GVIEW_PLUGIN_ENTRY_POINTS
{
    PLUGIN_EXPORT bool Validate(const AppCUI::Utils::BufferView& buf, const std::string_view& extension)
    {
        return PNG::MatchesSignature(buf);
    }

    PLUGIN_EXPORT TypeInterface* CreateInstance()
    {
        return new PNG::PNGFile();
    }

    void CreateBufferView(Reference<GView::View::WindowInterface> win, Reference<PNG::PNGFile> png)
    {
        BufferViewer::Settings settings;
        LocalString<128> tempStr;

        const std::vector<ColorPair> colors = { ColorPair{ Color::Teal, Color::DarkBlue }, ColorPair{ Color::Yellow, Color::DarkBlue } };

        auto& data            = png->obj->GetData();
        const uint64 dataSize = data.GetSize();

        if (dataSize >= PNG::SIGNATURE_SIZE)
            settings.AddZone(0, PNG::SIGNATURE_SIZE, ColorPair{ Color::Magenta, Color::DarkBlue }, "PNG Signature");
        else if (dataSize > 0)
            settings.AddZone(0, dataSize, ColorPair{ Color::Magenta, Color::DarkBlue }, "PNG Signature");

        uint32 colorIndex = 0;
        for (uint32 i = 0; i < png->chunks.size(); i++) {
            const auto& chunk = png->chunks[i];
            uint64 zoneSize   = PNG::CHUNK_OVERHEAD + (uint64) chunk.length;
            if (chunk.truncated) {
                if (chunk.offset >= dataSize)
                    continue;
                zoneSize = dataSize - chunk.offset;
            } else if (chunk.offset > dataSize || zoneSize > dataSize - chunk.offset) {
                if (chunk.offset >= dataSize)
                    continue;
                zoneSize = dataSize - chunk.offset;
            }

            settings.AddZone(chunk.offset, zoneSize, colors[colorIndex], tempStr.Format("%s #%u", chunk.type, i));
            colorIndex = (colorIndex + 1) % (uint32) colors.size();

            if (i < 9)
                settings.AddBookmark((uint8) (i + 1), chunk.offset);
        }

        if (png->hasIEND && png->trailingBytes > 0) {
            const auto& last = png->chunks.back();
            uint64 trailOff  = last.offset + PNG::CHUNK_OVERHEAD + (uint64) last.length;
            if (trailOff < dataSize)
                settings.AddZone(trailOff, dataSize - trailOff, ColorPair{ Color::Red, Color::DarkBlue }, "Trailing data");
        }

        png->selectionZoneInterface = win->GetSelectionZoneInterfaceFromViewerCreation(settings);
    }

    void CreateImageView(Reference<GView::View::WindowInterface> win, Reference<PNG::PNGFile> png)
    {
        GView::View::ImageViewer::Settings settings;
        settings.SetLoadImageCallback(png.ToBase<View::ImageViewer::LoadImageInterface>());
        settings.AddImage(0, png->obj->GetData().GetSize());
        win->CreateViewer(settings);
    }

    PLUGIN_EXPORT bool PopulateWindow(Reference<GView::View::WindowInterface> win)
    {
        auto png = win->GetObject()->GetContentType<PNG::PNGFile>();
        png->Update();

        CreateImageView(win, png);
        CreateBufferView(win, png);

        win->AddPanel(Pointer<TabPage>(new PNG::Panels::Information(png)), true);
        win->AddPanel(Pointer<TabPage>(new PNG::Panels::Chunks(png, win)), true);

        return true;
    }

    PLUGIN_EXPORT void RegisterPlugin([[maybe_unused]] Reference<GView::PluginRegistry> registry)
    {
        // static metadata of the plugin: no HDF vocabulary yet (see docs/source/hdf.rst)
    }

    PLUGIN_EXPORT void UpdateSettings(IniSection sect)
    {
        sect["Pattern"]     = "magic:89 50 4E 47 0D 0A 1A 0A";
        sect["Priority"]    = 1;
        sect["Description"] = "PNG image file (*.png)";
    }
}
