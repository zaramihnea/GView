#include "png.hpp"

using namespace GView::Type::PNG;
using namespace AppCUI::Controls;
using namespace AppCUI::Input;

constexpr uint32 PNG_CHUNKS_GOTO   = 1;
constexpr uint32 PNG_CHUNKS_SELECT = 2;

Panels::Chunks::Chunks(Reference<GView::Type::PNG::PNGFile> _png, Reference<GView::View::WindowInterface> _win) : TabPage("&Chunks")
{
    png = _png;
    win = _win;

    list = Factory::ListView::Create(
          this, "d:c", { "n:Index,w:8", "n:Type,w:8", "n:Kind,w:12", "n:Offset,w:14", "n:Length,w:12", "n:CRC,w:10", "n:Detail,w:60" }, ListViewFlags::None);

    Update();
}

void Panels::Chunks::GoToSelectedChunk()
{
    const uint64 index = list->GetCurrentItem().GetData((uint64) 0xFFFFFFFF);
    if (index < png->chunks.size())
        win->GetCurrentView()->GoTo(png->chunks[(uint32) index].offset);
}

void Panels::Chunks::SelectCurrentChunk()
{
    const uint64 index = list->GetCurrentItem().GetData((uint64) 0xFFFFFFFF);
    if (index >= png->chunks.size())
        return;

    const auto& chunk = png->chunks[(uint32) index];
    uint64 size       = PNG::CHUNK_OVERHEAD + (uint64) chunk.length;
    auto dataSize     = png->obj->GetData().GetSize();
    if (chunk.offset >= dataSize)
        return;
    if (chunk.truncated || size > dataSize - chunk.offset)
        size = dataSize - chunk.offset;
    win->GetCurrentView()->Select(chunk.offset, size);
}

void Panels::Chunks::Update()
{
    LocalString<128> temp;

    list->DeleteAllItems();

    for (uint32 i = 0; i < png->chunks.size(); i++) {
        const auto& chunk = png->chunks[i];
        auto item         = list->AddItem(temp.Format("%u", i));
        item.SetText(1, chunk.type);
        item.SetText(2, chunk.critical ? "Critical" : "Ancillary");
        item.SetText(3, temp.Format("0x%llX (%llu)", chunk.offset, chunk.offset));
        item.SetText(4, temp.Format("%u", chunk.length));
        if (chunk.truncated)
            item.SetText(5, "Trunc");
        else
            item.SetText(5, chunk.crcValid ? "OK" : "BAD");
        item.SetText(6, chunk.detail);
        item.SetData((uint64) i);

        if (chunk.truncated || !chunk.crcValid)
            item.SetType(ListViewItem::Type::ErrorInformation);
    }
}

bool Panels::Chunks::OnUpdateCommandBar(AppCUI::Application::CommandBar& commandBar)
{
    commandBar.SetCommand(Key::Enter, "GoTo", PNG_CHUNKS_GOTO);
    commandBar.SetCommand(PANEL_KEYS.Select.Key, "Select", PNG_CHUNKS_SELECT);
    return true;
}

bool Panels::Chunks::OnEvent(Reference<Control> ctrl, Event evnt, int controlID)
{
    if (TabPage::OnEvent(ctrl, evnt, controlID))
        return true;
    if (evnt == Event::ListViewItemPressed) {
        GoToSelectedChunk();
        return true;
    }
    if (evnt == Event::Command) {
        switch (controlID) {
        case PNG_CHUNKS_GOTO:
            GoToSelectedChunk();
            return true;
        case PNG_CHUNKS_SELECT:
            SelectCurrentChunk();
            return true;
        }
    }
    return false;
}
