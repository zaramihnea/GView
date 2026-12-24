#include "gif.hpp"

using namespace GView::Type::GIF;
using namespace AppCUI::Controls;

Panels::Information::Information(Reference<GView::Type::GIF::GIFFile> _gif) : TabPage("&Information")
{
    gif     = _gif;
    general = Factory::ListView::Create(this, "x:0,y:0,w:100%,h:10", { "n:Field,w:22", "n:Value,w:100" }, ListViewFlags::None);
    issues  = Factory::ListView::Create(this, "x:0,y:21,w:100%,h:10", { "n:Info,w:200" }, ListViewFlags::HideColumns);

    this->Update();
}

void Panels::Information::UpdateGeneralInformation()
{
    LocalString<256> tempStr;
    NumericFormatter n;

    general->DeleteAllItems();
    general->AddItem("File");
    general->AddItem({ "Size", tempStr.Format("%s bytes", n.ToString(gif->obj->GetData().GetSize(), { NumericFormatFlags::None, 10, 3, ',' }).data()) });
    general->AddItem({ "Version", tempStr.Format("GIF%s", gif->version) });
    general->AddItem({ "Canvas", tempStr.Format("%u x %u", gif->screen.width, gif->screen.height) });

    if (gif->hasGlobalColorTable)
        general->AddItem({ "Global Color Table", tempStr.Format("%u colors", gif->globalColorTableEntries) });
    else
        general->AddItem({ "Global Color Table", "None" });

    general->AddItem({ "Color Resolution", tempStr.Format("%u bits", ((gif->screen.packed >> 4) & 7) + 1) });
    general->AddItem({ "Sorted", (gif->screen.packed & 0x08) ? "Yes" : "No" });
    general->AddItem({ "Background Index", tempStr.Format("%u", gif->screen.backgroundColorIndex) });

    if (gif->screen.pixelAspectRatio == 0)
        general->AddItem({ "Pixel Aspect Ratio", "Not specified" });
    else
        general->AddItem({ "Pixel Aspect Ratio", tempStr.Format("%u ((N+15)/64)", gif->screen.pixelAspectRatio) });

    general->AddItem({ "Frames", n.ToDec(static_cast<uint64>(gif->frames.size())) });
    if (gif->hasLoopCount) {
        if (gif->loopCount == 0)
            general->AddItem({ "Loop Count", "Infinite (0)" });
        else
            general->AddItem({ "Loop Count", tempStr.Format("%u", gif->loopCount) });
    } else {
        general->AddItem({ "Loop Count", "Not specified" });
    }

    general->AddItem({ "Total Duration", tempStr.Format("%u ms", gif->totalDurationCs * 10) });
    general->AddItem({ "Trailer", gif->hasTrailer ? "Present" : "Missing" });

    if (gif->comments.empty()) {
        general->AddItem({ "Comments", "None" });
    } else {
        for (uint32 i = 0; i < gif->comments.size(); i++)
            general->AddItem({ tempStr.Format("Comment #%u", i + 1), gif->comments[i] });
    }
}

void Panels::Information::UpdateIssues()
{
    issues->DeleteAllItems();
    for (const auto& warning : gif->warnings)
        issues->AddItem(warning).SetType(ListViewItem::Type::WarningInformation);
    issues->SetVisible(issues->GetItemsCount() > 0);
}

void Panels::Information::RecomputePanelsPositions()
{
    int w = this->GetWidth();
    int h = this->GetHeight();

    if ((!general.IsValid()) || (!issues.IsValid()))
        return;

    if (!issues->IsVisible()) {
        general->Resize(w, h);
        return;
    }

    int issuesHeight = (issues->GetItemsCount() + 2 > 8) ? 8 : (int) issues->GetItemsCount() + 2;
    if (issuesHeight >= h && h > 1)
        issuesHeight = h / 2;
    if (issuesHeight < 1)
        issuesHeight = 1;
    int generalHeight = h - issuesHeight;
    if (generalHeight < 1)
        generalHeight = 1;
    general->Resize(w, generalHeight);
    issues->MoveTo(0, generalHeight);
    issues->Resize(w, h - generalHeight);
}

void Panels::Information::Update()
{
    UpdateGeneralInformation();
    UpdateIssues();
    RecomputePanelsPositions();
}
