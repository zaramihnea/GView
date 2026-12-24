#include "gif.hpp"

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
        if (buf.GetLength() < 6)
            return false;
        const uint8* p = buf.GetData();
        if (p[0] != 'G' || p[1] != 'I' || p[2] != 'F' || p[3] != '8')
            return false;
        if ((p[4] != '7' && p[4] != '9') || p[5] != 'a')
            return false;
        return true;
    }

    PLUGIN_EXPORT TypeInterface* CreateInstance()
    {
        return new GIF::GIFFile();
    }

    void CreateBufferView(Reference<GView::View::WindowInterface> win, Reference<GIF::GIFFile> gif)
    {
        BufferViewer::Settings settings;

        for (const auto& block : gif->blocks) {
            ColorPair color{ Color::Silver, Color::DarkBlue };
            if (block.name == "Header" || block.name == "Logical Screen Descriptor")
                color = ColorPair{ Color::Magenta, Color::DarkBlue };
            else if (block.name == "Global Color Table")
                color = ColorPair{ Color::Olive, Color::DarkBlue };
            else if (
                  block.name.find("Extension") != std::string::npos || block.name.find("Graphic Control") != std::string::npos ||
                  block.name.find("Comment") != std::string::npos || block.name.find("Application") != std::string::npos ||
                  block.name.find("Plain Text") != std::string::npos)
                color = ColorPair{ Color::Teal, Color::DarkBlue };
            else if (block.name.find("Frame") != std::string::npos || block.name.find("Image") != std::string::npos)
                color = ColorPair{ Color::Yellow, Color::DarkBlue };
            else if (block.name == "Trailer")
                color = ColorPair{ Color::Magenta, Color::DarkBlue };

            if (block.size > 0)
                settings.AddZone(block.offset, block.size, color, block.name);
        }

        uint8 bookmark = 1;
        for (const auto& frame : gif->frames) {
            if (bookmark > 9)
                break;
            settings.AddBookmark(bookmark, frame.offset);
            bookmark++;
        }

        gif->selectionZoneInterface = win->GetSelectionZoneInterfaceFromViewerCreation(settings);
    }

    void CreateImageView(Reference<GView::View::WindowInterface> win, Reference<GIF::GIFFile> gif)
    {
        GView::View::ImageViewer::Settings settings;
        settings.SetLoadImageCallback(gif.ToBase<View::ImageViewer::LoadImageInterface>());

        for (uint32 idx = 0; idx < gif->frames.size(); idx++) {
            if (gif->frames[idx].size > 0)
                settings.AddImage(gif->frames[idx].offset, gif->frames[idx].size);
        }

        if (gif->frames.empty())
            settings.AddImage(0, gif->obj->GetData().GetSize());

        win->CreateViewer(settings);
    }

    PLUGIN_EXPORT bool PopulateWindow(Reference<GView::View::WindowInterface> win)
    {
        auto gif = win->GetObject()->GetContentType<GIF::GIFFile>();
        gif->Update();

        CreateImageView(win, gif);
        CreateBufferView(win, gif);

        win->AddPanel(Pointer<TabPage>(new GIF::Panels::Information(gif)), true);
        win->AddPanel(Pointer<TabPage>(new GIF::Panels::Frames(gif, win)), true);

        return true;
    }

    PLUGIN_EXPORT void RegisterPlugin([[maybe_unused]] Reference<GView::PluginRegistry> registry)
    {
        // static metadata of the plugin: no HDF vocabulary yet (see docs/source/hdf.rst)
    }

    PLUGIN_EXPORT void UpdateSettings(IniSection sect)
    {
        sect["Pattern"] = {
            "magic:47 49 46 38 37 61",
            "magic:47 49 46 38 39 61",
        };
        sect["Priority"]    = 1;
        sect["Description"] = "GIF image file (*.gif)";
    }
}
