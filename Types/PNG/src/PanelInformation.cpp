#include "png.hpp"

using namespace GView::Type::PNG;
using namespace AppCUI::Controls;

static const char* ColorTypeName(uint8 colorType)
{
    switch (colorType) {
    case 0:
        return "Grayscale";
    case 2:
        return "Truecolor (RGB)";
    case 3:
        return "Indexed (palette)";
    case 4:
        return "Grayscale + alpha";
    case 6:
        return "Truecolor + alpha (RGBA)";
    default:
        return "Unknown";
    }
}

static const char* SrgbIntentName(uint8 intent)
{
    switch (intent) {
    case 0:
        return "Perceptual";
    case 1:
        return "Relative colorimetric";
    case 2:
        return "Saturation";
    case 3:
        return "Absolute colorimetric";
    default:
        return "Unknown";
    }
}

Panels::Information::Information(Reference<GView::Type::PNG::PNGFile> _png) : TabPage("&Information")
{
    png     = _png;
    general = Factory::ListView::Create(this, "x:0,y:0,w:100%,h:10", { "n:Field,w:18", "n:Value,w:100" }, ListViewFlags::None);
    issues  = Factory::ListView::Create(this, "x:0,y:21,w:100%,h:10", { "n:Info,w:200" }, ListViewFlags::HideColumns);

    this->Update();
}

void Panels::Information::UpdateGeneralInformation()
{
    LocalString<256> tempStr;
    NumericFormatter n;

    general->DeleteAllItems();
    general->AddItem("File");
    general->AddItem({ "Size", tempStr.Format("%s bytes", n.ToString(png->obj->GetData().GetSize(), { NumericFormatFlags::None, 10, 3, ',' }).data()) });

    general->AddItem("Image");
    if (png->hasIHDR) {
        general->AddItem({ "Width", tempStr.Format("%u", png->width) });
        general->AddItem({ "Height", tempStr.Format("%u", png->height) });
        general->AddItem({ "Dimensions", tempStr.Format("%u x %u", png->width, png->height) });
        general->AddItem({ "Bit depth", tempStr.Format("%u", png->bitDepth) });
        general->AddItem({ "Color type", tempStr.Format("%u (%s)", png->colorType, ColorTypeName(png->colorType)) });
        general->AddItem({ "Compression", tempStr.Format("%u", png->compression) });
        general->AddItem({ "Filter", tempStr.Format("%u", png->filter) });
        general->AddItem({ "Interlace", png->interlace == 0 ? "None" : (png->interlace == 1 ? "Adam7" : "Unknown") });
    } else {
        general->AddItem({ "IHDR", "Missing" });
    }

    general->AddItem("Chunks");
    general->AddItem({ "Count", tempStr.Format("%u", (uint32) png->chunks.size()) });
    general->AddItem({ "IDAT count", tempStr.Format("%u", png->idatCount) });
    general->AddItem({ "PLTE", png->hasPLTE ? "Present" : "Absent" });
    general->AddItem({ "IEND", png->hasIEND ? "Present" : "Missing" });
    if (png->trailingBytes > 0)
        general->AddItem({ "Trailing bytes", tempStr.Format("%llu", png->trailingBytes) });

    if (png->hasPHYS) {
        general->AddItem("pHYs");
        general->AddItem({ "Pixels/unit X", tempStr.Format("%u", png->physX) });
        general->AddItem({ "Pixels/unit Y", tempStr.Format("%u", png->physY) });
        if (png->physUnit == 1) {
            const double dpiX = png->physX * 0.0254;
            const double dpiY = png->physY * 0.0254;
            general->AddItem({ "DPI", tempStr.Format("%.2f x %.2f", dpiX, dpiY) });
        } else {
            general->AddItem({ "Unit", "Unknown (aspect ratio only)" });
        }
        if (png->physY != 0)
            general->AddItem({ "Aspect ratio", tempStr.Format("%.4f", (double) png->physX / (double) png->physY) });
    }

    if (png->hasGAMA) {
        general->AddItem("gAMA");
        general->AddItem({ "Gamma", tempStr.Format("%.5f", png->gamma / 100000.0) });
    }

    if (png->hasSRGB) {
        general->AddItem("sRGB");
        general->AddItem({ "Intent", tempStr.Format("%u (%s)", png->srgbIntent, SrgbIntentName(png->srgbIntent)) });
    }

    if (png->hasTIME) {
        general->AddItem("tIME");
        general->AddItem(
              { "Last modified",
                tempStr.Format(
                      "%04u-%02u-%02u %02u:%02u:%02u", png->timeYear, png->timeMonth, png->timeDay, png->timeHour, png->timeMinute, png->timeSecond) });
    }

    if (png->hasICCP) {
        general->AddItem("iCCP");
        general->AddItem({ "Profile", png->iccpName });
    }

    if (png->hasBKGD) {
        general->AddItem("bKGD");
        general->AddItem({ "Background", png->bkgdText });
    }

    if (!png->texts.empty()) {
        general->AddItem("Text");
        for (const auto& t : png->texts)
            general->AddItem({ tempStr.Format("%s:%s", t.chunkType.c_str(), t.keyword.c_str()), t.text });
    }
}

void Panels::Information::UpdateIssues()
{
    issues->DeleteAllItems();
    if (png->issues.empty()) {
        issues->SetVisible(false);
        return;
    }

    auto header = issues->AddItem("Issues");
    header.SetType(ListViewItem::Type::Highlighted);
    for (const auto& issue : png->issues) {
        auto item = issues->AddItem(issue);
        item.SetType(ListViewItem::Type::WarningInformation);
        item.SetXOffset(2);
    }
    issues->SetVisible(true);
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

    int generalHeight = h / 2;
    if (generalHeight < 1)
        generalHeight = 1;
    if (generalHeight >= h && h > 1)
        generalHeight = h - 1;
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
