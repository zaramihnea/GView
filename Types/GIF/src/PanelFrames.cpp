#include "gif.hpp"

using namespace GView::Type::GIF;
using namespace AppCUI::Controls;
using namespace AppCUI::Input;

constexpr uint32 GIF_FRAMES_GOTO   = 1;
constexpr uint32 GIF_FRAMES_SELECT = 2;

static const char* DisposalName(uint8 disposal)
{
    switch (disposal) {
    case 1:
        return "Keep";
    case 2:
        return "Background";
    case 3:
        return "Previous";
    default:
        return "Unspecified";
    }
}

Panels::Frames::Frames(Reference<GView::Type::GIF::GIFFile> _gif, Reference<GView::View::WindowInterface> _win) : TabPage("&Frames")
{
    gif  = _gif;
    win  = _win;
    list = Factory::ListView::Create(
          this,
          "d:c",
          { "n:Frame,w:8",
            "n:Offset,w:14",
            "n:Size,w:12",
            "n:Left,w:8",
            "n:Top,w:8",
            "n:Width,w:8",
            "n:Height,w:8",
            "n:Delay,w:10",
            "n:Disposal,w:12",
            "n:Transparent,w:12",
            "n:Interlace,w:10" },
          ListViewFlags::None);
    Update();
}

void Panels::Frames::GoToSelectedFrame()
{
    auto frame = list->GetCurrentItem().GetData<GIF::Frame>();
    if (frame.IsValid())
        win->GetCurrentView()->GoTo(frame->offset);
}

void Panels::Frames::SelectCurrentFrame()
{
    auto frame = list->GetCurrentItem().GetData<GIF::Frame>();
    if (frame.IsValid())
        win->GetCurrentView()->Select(frame->offset, frame->size);
}

void Panels::Frames::Update()
{
    LocalString<128> temp;
    list->DeleteAllItems();

    uint32 index = 1;
    for (auto& frame : gif->frames) {
        auto item = list->AddItem(temp.Format("%u", index));
        item.SetText(1, temp.Format("0x%llX (%llu)", frame.offset, frame.offset));
        item.SetText(2, temp.Format("0x%llX (%llu)", frame.size, frame.size));
        item.SetText(3, temp.Format("%u", frame.left));
        item.SetText(4, temp.Format("%u", frame.top));
        item.SetText(5, temp.Format("%u", frame.width));
        item.SetText(6, temp.Format("%u", frame.height));
        item.SetText(7, temp.Format("%u ms", frame.delayCs * 10));
        item.SetText(8, DisposalName(frame.disposal));
        if (frame.hasTransparency)
            item.SetText(9, temp.Format("Yes (%u)", frame.transparentIndex));
        else
            item.SetText(9, "No");
        item.SetText(10, frame.interlaced ? "Yes" : "No");
        item.SetData<GIF::Frame>(&frame);
        index++;
    }
}

bool Panels::Frames::OnUpdateCommandBar(AppCUI::Application::CommandBar& commandBar)
{
    commandBar.SetCommand(Key::Enter, "GoTo", GIF_FRAMES_GOTO);
    commandBar.SetCommand(PANEL_KEYS.Select.Key, "Select", GIF_FRAMES_SELECT);
    return true;
}

bool Panels::Frames::OnEvent(Reference<Control> ctrl, Event evnt, int controlID)
{
    if (TabPage::OnEvent(ctrl, evnt, controlID))
        return true;
    if (evnt == Event::ListViewItemPressed) {
        GoToSelectedFrame();
        return true;
    }
    if (evnt == Event::Command) {
        switch (controlID) {
        case GIF_FRAMES_GOTO:
            GoToSelectedFrame();
            return true;
        case GIF_FRAMES_SELECT:
            SelectCurrentFrame();
            return true;
        }
    }
    return false;
}
