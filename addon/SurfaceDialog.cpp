// SurfaceDialog.cpp : 5 Surface: fit a B-spline surface to selected areas of the
// scan and insert it into the part.

#include "stdafx.h"
#include "ScanToAlibre.h"
#include "SurfaceDialog.h"
#include "ScanDocument.h"
#include "ScanImport.h"
#include "ScanViewCommand.h"
#include "SketchReader.h"
#include "Log.h"

#include "Symmetry.h"

#include "FileIO.h"
#include "Iges.h"

#include <chrono>
#include <algorithm>
#include <array>
#include <iterator>
#include <cmath>
#include <cwchar>

#ifdef _DEBUG
#define new DEBUG_NEW
#endif

using scancore::SurfaceBase;
using scancore::SurfacePerimeter;

namespace
{
    CString Number(double value)
    {
        CString text;
        text.Format(L"%g", value);
        return text;
    }

    std::wstring Widen(const std::string& text)
    {
        if (text.empty())
            return std::wstring();
        const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
        std::wstring wide(length, L'\0');
        MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), &wide[0], length);
        return wide;
    }

    std::string Narrow(const std::wstring& text)
    {
        if (text.empty())
            return std::string();
        const int length =
            WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
        std::string narrow(length, '\0');
        WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), &narrow[0], length, nullptr,
                            nullptr);
        return narrow;
    }

    // A number from an edit box, or false if it doesn't read as one.
    bool ReadEdit(CWnd* pDialog, int id, double& value)
    {
        CString text;
        pDialog->GetDlgItemText(id, text);
        text.Trim();
        wchar_t* end = nullptr;
        const double read = wcstod(text, &end);
        if (text.IsEmpty() || end == nullptr || *end != L'\0' || !std::isfinite(read))
            return false;
        value = read;
        return true;
    }

    std::string Timestamp()
    {
        SYSTEMTIME now = {};
        GetLocalTime(&now);
        char text[32] = {};
        sprintf_s(text, "%04u%02u%02u.%02u%02u%02u", now.wYear, now.wMonth, now.wDay, now.wHour, now.wMinute,
                  now.wSecond);
        return text;
    }

    // In SurfaceBase's order: Auto, XY, YZ, ZX, Sketch (shown as Perimeter).
    const int kBaseIds[5] = { IDC_SURF_BASE_AUTO, IDC_SURF_BASE_XY, IDC_SURF_BASE_YZ, IDC_SURF_BASE_ZX,
                              IDC_SURF_BASE_SKETCH };
}

void SurfaceViewChanged()
{
    if (CSurfaceDlg* pDialog = dynamic_cast<CSurfaceDlg*>(OpenStepDialog()))
        pDialog->UpdateFromScan();
}

BEGIN_MESSAGE_MAP(CSurfaceDlg, CStepDialog)
    ON_WM_DESTROY()
    ON_BN_CLICKED(IDC_SURF_SMOOTH, &CSurfaceDlg::OnPickSmooth)
    ON_BN_CLICKED(IDC_SURF_BRUSH, &CSurfaceDlg::OnPickBrush)
    ON_BN_CLICKED(IDC_SURF_CLEAR, &CSurfaceDlg::OnClear)
    ON_EN_CHANGE(IDC_SURF_ANGLE, &CSurfaceDlg::OnSelectChanged)
    ON_EN_CHANGE(IDC_SURF_RADIUS, &CSurfaceDlg::OnSelectChanged)
    ON_BN_CLICKED(IDC_SURF_BASE_AUTO, &CSurfaceDlg::OnOptionsChanged)
    ON_BN_CLICKED(IDC_SURF_BASE_XY, &CSurfaceDlg::OnOptionsChanged)
    ON_BN_CLICKED(IDC_SURF_BASE_YZ, &CSurfaceDlg::OnOptionsChanged)
    ON_BN_CLICKED(IDC_SURF_BASE_ZX, &CSurfaceDlg::OnOptionsChanged)
    ON_BN_CLICKED(IDC_SURF_BASE_SKETCH, &CSurfaceDlg::OnOptionsChanged)
    ON_BN_CLICKED(IDC_SURF_SYM_XY, &CSurfaceDlg::OnOptionsChanged)
    ON_BN_CLICKED(IDC_SURF_SYM_YZ, &CSurfaceDlg::OnOptionsChanged)
    ON_BN_CLICKED(IDC_SURF_SYM_ZX, &CSurfaceDlg::OnOptionsChanged)
    ON_BN_CLICKED(IDC_SURF_DETECT, &CSurfaceDlg::OnDetect)
    ON_BN_CLICKED(IDC_SURF_MIRROR, &CSurfaceDlg::OnOptionsChanged)
    ON_BN_CLICKED(IDC_SURF_MIRROR_ALIBRE, &CSurfaceDlg::OnPickMirrorAlibre)
    ON_BN_CLICKED(IDC_SURF_MIRROR_SCAN, &CSurfaceDlg::OnPickMirrorScan)
    ON_BN_CLICKED(IDC_SURF_PROJECTION, &CSurfaceDlg::OnOptionsChanged)
    ON_BN_CLICKED(IDC_SURF_RECTANGLE, &CSurfaceDlg::OnOptionsChanged)
    ON_BN_CLICKED(IDC_SURF_BOX, &CSurfaceDlg::OnOptionsChanged)
    ON_BN_CLICKED(IDC_SURF_SELECTION, &CSurfaceDlg::OnOptionsChanged)
    ON_BN_CLICKED(IDC_SURF_SKETCH_USE, &CSurfaceDlg::OnOptionsChanged)
    ON_CBN_DROPDOWN(IDC_SURF_SKETCH, &CSurfaceDlg::OnSketchDropDown)
    ON_CBN_SELCHANGE(IDC_SURF_SKETCH, &CSurfaceDlg::OnSketchChosen)
    ON_EN_CHANGE(IDC_SURF_OFFSET, &CSurfaceDlg::OnOptionsChanged)
    ON_EN_CHANGE(IDC_SURF_TOLERANCE, &CSurfaceDlg::OnOptionsChanged)
    ON_EN_CHANGE(IDC_SURF_SMOOTHING, &CSurfaceDlg::OnOptionsChanged)
    ON_BN_CLICKED(IDC_SURF_CREATE, &CSurfaceDlg::OnCreate)
    ON_BN_CLICKED(IDC_SURF_EXPORT, &CSurfaceDlg::OnExport)
END_MESSAGE_MAP()

CSurfaceDlg::CSurfaceDlg(const std::wstring& sessionId)
    : CStepDialog(IDD_SURFACE, sessionId)
{
}

BOOL CSurfaceDlg::OnInitDialog()
{
    CStepDialog::OnInitDialog();

    m_filling = true;
    if (ScanDocument* pScan = FindScan(m_sessionId))
    {
        pScan->surfacing = true;
        pScan->clickMode = ScanDocument::ClickMode::None;
        const ScanDocument::Surface& s = pScan->surface;
        const scancore::SurfaceFitOptions& o = s.options;
        SetDlgItemText(IDC_SURF_ANGLE, Number(s.smoothAngle));
        SetDlgItemText(IDC_SURF_RADIUS, Number(s.brushRadius));
        ShowBase(o.base);
        CheckDlgButton(IDC_SURF_SYM_XY, o.symmetryXY ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(IDC_SURF_SYM_YZ, o.symmetryYZ ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(IDC_SURF_SYM_ZX, o.symmetryZX ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(IDC_SURF_MIRROR, o.mirrorPair ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(IDC_SURF_PROJECTION, o.perimeter == SurfacePerimeter::Projection ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(IDC_SURF_RECTANGLE, o.perimeter == SurfacePerimeter::Rectangle ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(IDC_SURF_BOX, o.perimeter == SurfacePerimeter::Box ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(IDC_SURF_SELECTION, o.perimeter == SurfacePerimeter::Selection ? BST_CHECKED : BST_UNCHECKED);
        CheckDlgButton(IDC_SURF_SKETCH_USE, o.perimeter == SurfacePerimeter::Sketch ? BST_CHECKED : BST_UNCHECKED);
        SetDlgItemText(IDC_SURF_OFFSET, Number(o.offset));
        SetDlgItemText(IDC_SURF_TOLERANCE, Number(o.tolerance));
        SetDlgItemText(IDC_SURF_SMOOTHING, Number(o.smoothing));
        FillSketches();
        // The scan (or the sketch) may have changed since the last fit.
        CWaitCursor wait;
        ReadSketch();
        pScan->UpdateSurface();
    }
    m_filling = false;
    ShowSymmetryChoices();
    RefreshScanViews();
    UpdateFromScan();
    ShowClickMode();
    SetStatus(L"Push Smooth Area or Brush, then click the scan to select the areas to fit. Click a selected area "
              L"to take it away.");
    return TRUE;
}

void CSurfaceDlg::OnDestroy()
{
    if (ScanDocument* pScan = FindScan(m_sessionId))
    {
        pScan->surfacing = false;
        pScan->clickMode = ScanDocument::ClickMode::None;
        pScan->chosen = -1;
    }
    RefreshScanViews();
    CStepDialog::OnDestroy();
}

void CSurfaceDlg::UpdateFromScan()
{
    ScanDocument* pScan = FindScan(m_sessionId);
    CString info, selected, result, mirror;
    bool canCreate = false, pair = false;
    if (pScan == nullptr)
    {
        info = L"This part has no scan. Load one first.";
    }
    else
    {
        const scancore::Box3& b = pScan->bounds;
        info.Format(L"%s: X %.2f to %.2f, Y %.2f to %.2f, Z %.2f to %.2f mm",
                    ScanDisplayName(pScan->sourceName).c_str(), b.low.x, b.high.x, b.low.y, b.high.y, b.low.z,
                    b.high.z);
        selected.Format(L"%zu of %zu triangles selected.", pScan->selection.size(), pScan->mesh.triangles.size());
        const ScanDocument::Surface& sf = pScan->surface;
        if (sf.haveMirror)
            mirror = Widen(sf.mirrorName).c_str() + CString(sf.mirrorAlibre ? L" (Alibre)" : L" (scan plane)");
        else
            mirror = L"(no plane yet)";
        const scancore::SurfaceFitResult& r = pScan->surface.result;
        if (pScan->selection.empty())
        {
            result = L"Nothing selected yet.";
        }
        else if (!r.ok)
        {
            result = Widen(r.message).c_str();
        }
        else
        {
            result.Format(L"%d x %d control points. 99%% of the scan is within %.3f mm of it (largest %.3f, RMS "
                          L"%.3f), measured square to the base plane.%s",
                          r.surface.countU, r.surface.countV, r.within99, r.largest, r.rms,
                          r.outline.empty() ? L""
                          : pScan->surface.options.perimeter == SurfacePerimeter::Projection
                              ? L" Trimmed to the scan's outline."
                          : pScan->surface.options.perimeter == SurfacePerimeter::Sketch
                              ? static_cast<LPCWSTR>(L" Trimmed to " + CString(pScan->surface.sketchName.c_str()) +
                                                     L"'s outline.")
                              : L" Trimmed to the selection's outline.");
            if (pScan->surface.options.offset > 0.0 &&
                pScan->surface.options.perimeter != SurfacePerimeter::Sketch)
            {
                CString offset;
                offset.Format(L" The perimeter is %g mm bigger.", pScan->surface.options.offset);
                result += offset;
            }
            if (r.mirrored)
            {
                CString pairText;
                pairText.Format(L" Mirrored across %s: %zu points this side and %zu folded from the other fit to "
                                L"%.3f and %.3f mm RMS.",
                                Widen(sf.mirrorName).c_str(), r.nearSamples, r.farSamples, r.nearRms, r.farRms);
                result += pairText;
                pair = true;
            }
            canCreate = true;
        }
    }
    SetDlgItemText(IDC_SURF_INFO, info);
    SetDlgItemText(IDC_SURF_SELECTED, selected);
    SetDlgItemText(IDC_SURF_RESULT, result);
    SetDlgItemText(IDC_SURF_MIRROR_PLANE, mirror);
    SetDlgItemText(IDC_SURF_CREATE, pair ? L"Create Surfaces" : L"Create Surface");
    GetDlgItem(IDC_SURF_CREATE)->EnableWindow(canCreate);
    SetDlgItemText(IDC_SURF_EXPORT, pair ? L"Export Surfaces..." : L"Export Surface...");
    GetDlgItem(IDC_SURF_EXPORT)->EnableWindow(canCreate);
    GetDlgItem(IDC_SURF_MIRROR_ALIBRE)->EnableWindow(pScan != nullptr);
    GetDlgItem(IDC_SURF_MIRROR_SCAN)->EnableWindow(pScan != nullptr);
    ShowClickMode();     // a plane picked in the view releases its button
    GetDlgItem(IDC_SURF_SMOOTH)->EnableWindow(pScan != nullptr);
    GetDlgItem(IDC_SURF_BRUSH)->EnableWindow(pScan != nullptr);
    GetDlgItem(IDC_SURF_CLEAR)->EnableWindow(pScan != nullptr && !pScan->selection.empty());
}

void CSurfaceDlg::SetStatus(const CString& text)
{
    SetDlgItemText(IDC_SURF_STATUS, text);
    GetDlgItem(IDC_SURF_STATUS)->UpdateWindow();
}

void CSurfaceDlg::OnPickSmooth()
{
    ToggleClickMode(static_cast<int>(ScanDocument::ClickMode::Smooth));
}

void CSurfaceDlg::OnPickBrush()
{
    ToggleClickMode(static_cast<int>(ScanDocument::ClickMode::Brush));
}

void CSurfaceDlg::OnPickMirrorAlibre()
{
    ToggleClickMode(static_cast<int>(ScanDocument::ClickMode::Target));
}

void CSurfaceDlg::OnPickMirrorScan()
{
    ToggleClickMode(static_cast<int>(ScanDocument::ClickMode::Scan));
}

void CSurfaceDlg::ClearAlibreSelection()
{
    if (theApp.m_pRoot == nullptr)
        return;
    try
    {
        IADSessionPtr session = theApp.m_pRoot->GetSessions()->GetItem(_variant_t(m_sessionId.c_str()));
        if (session != nullptr)
            session->Select(theApp.m_pRoot->NewObjectCollector());
    }
    catch (const _com_error& error)
    {
        Log(L"[surface] clearing Alibre's selection failed: hr=0x%08X", static_cast<unsigned>(error.Error()));
    }
}

void CSurfaceDlg::ToggleClickMode(int mode)
{
    ScanDocument* pScan = FindScan(m_sessionId);
    if (pScan == nullptr)
        return;
    using Mode = ScanDocument::ClickMode;
    const Mode pushed = static_cast<Mode>(mode);
    pScan->clickMode = (pScan->clickMode == pushed) ? Mode::None : pushed;
    if (pScan->clickMode == Mode::Target)
        ClearAlibreSelection();     // so clicking the plane still selected is a change
    ShowClickMode();
    RefreshScanViews();
    switch (pScan->clickMode)
    {
    case Mode::Target:
        SetStatus(L"Click one of Alibre's design planes or a flat face of the part to mirror the pair across (show "
                  L"the planes in the Design Explorer if they're hidden).");
        break;
    case Mode::Scan:
        SetStatus(L"Click one of the scan's planes to mirror the pair across: its box's centre planes, its own XY, YZ "
                  L"or ZX, or a plane fitted in Orient (such as a symmetry plane).");
        break;
    case Mode::Smooth:
        SetStatus(L"Click the scan to add the smooth area round the click (it stops where the surface bends by "
                  L"more than the angle). Click a selected area to take it away.");
        break;
    case Mode::Brush:
        SetStatus(L"Click the scan to add the triangles within the brush radius of the click. Click a selected "
                  L"triangle to take that much away.");
        break;
    default:
        SetStatus(L"Clicks in the view are Alibre's.");
        break;
    }
}

void CSurfaceDlg::ShowClickMode()
{
    const ScanDocument* pScan = FindScan(m_sessionId);
    const ScanDocument::ClickMode mode = (pScan != nullptr) ? pScan->clickMode : ScanDocument::ClickMode::None;
    CheckDlgButton(IDC_SURF_SMOOTH, mode == ScanDocument::ClickMode::Smooth ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(IDC_SURF_BRUSH, mode == ScanDocument::ClickMode::Brush ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(IDC_SURF_MIRROR_ALIBRE, mode == ScanDocument::ClickMode::Target ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(IDC_SURF_MIRROR_SCAN, mode == ScanDocument::ClickMode::Scan ? BST_CHECKED : BST_UNCHECKED);
}

void CSurfaceDlg::ShowSymmetryChoices()
{
    const ScanDocument* pScan = FindScan(m_sessionId);
    const bool sketch = pScan != nullptr && pScan->surface.options.perimeter == SurfacePerimeter::Sketch;
    const SurfaceBase base = (pScan != nullptr) ? pScan->surface.options.base : SurfaceBase::Auto;
    GetDlgItem(IDC_SURF_SYM_XY)->EnableWindow(base != SurfaceBase::XY);
    GetDlgItem(IDC_SURF_SYM_YZ)->EnableWindow(base != SurfaceBase::YZ);
    GetDlgItem(IDC_SURF_SYM_ZX)->EnableWindow(base != SurfaceBase::ZX);
    GetDlgItem(IDC_SURF_OFFSET)->EnableWindow(!sketch);
}

void CSurfaceDlg::ShowBase(SurfaceBase base)
{
    for (int k = 0; k < 5; ++k)
        CheckDlgButton(kBaseIds[k], k == static_cast<int>(base) ? BST_CHECKED : BST_UNCHECKED);
}

void CSurfaceDlg::FillSketches()
{
    ScanDocument* pScan = FindScan(m_sessionId);
    CComboBox* pList = static_cast<CComboBox*>(GetDlgItem(IDC_SURF_SKETCH));
    pList->ResetContent();
    for (const std::wstring& name : ListPartSketches(m_sessionId))
        pList->AddString(name.c_str());
    if (pScan != nullptr && !pScan->surface.sketchName.empty())
        pList->SelectString(-1, pScan->surface.sketchName.c_str());
    // SelectString takes a prefix; only the exact name counts.
    const int chosen = pList->GetCurSel();
    if (chosen != CB_ERR && pScan != nullptr)
    {
        CString text;
        pList->GetLBText(chosen, text);
        if (pScan->surface.sketchName != static_cast<LPCWSTR>(text))
            pList->SetCurSel(-1);
    }
}

void CSurfaceDlg::ReadSketch()
{
    ScanDocument* pScan = FindScan(m_sessionId);
    if (pScan == nullptr)
        return;
    scancore::SurfaceFitOptions& o = pScan->surface.options;
    const bool outline = o.perimeter == SurfacePerimeter::Sketch;
    if (!outline && o.base != SurfaceBase::Sketch)
        return;
    std::wstring message;
    const double tolerance = std::clamp(o.tolerance, 0.005, 0.05);
    if (ReadSketchPerimeter(m_sessionId, pScan->surface.sketchName, tolerance, outline, o.sketchFrame,
                            o.sketchOutline, message))
    {
        pScan->surface.sketchProblem.clear();
        if (!message.empty())
            SetStatus(message.c_str());
    }
    else
    {
        o.sketchOutline.clear();
        pScan->surface.sketchProblem = Narrow(message);
    }
}

void CSurfaceDlg::OnSketchDropDown()
{
    FillSketches();
}

void CSurfaceDlg::OnSketchChosen()
{
    ScanDocument* pScan = FindScan(m_sessionId);
    if (m_filling || pScan == nullptr)
        return;
    CComboBox* pList = static_cast<CComboBox*>(GetDlgItem(IDC_SURF_SKETCH));
    const int chosen = pList->GetCurSel();
    if (chosen == CB_ERR)
        return;
    CString text;
    pList->GetLBText(chosen, text);
    pScan->surface.sketchName = static_cast<LPCWSTR>(text);
    // Choosing a sketch picks Use sketch and the Perimeter base plane (which
    // can then be changed).
    m_filling = true;
    for (int id : { IDC_SURF_PROJECTION, IDC_SURF_RECTANGLE, IDC_SURF_BOX, IDC_SURF_SELECTION })
        CheckDlgButton(id, BST_UNCHECKED);
    CheckDlgButton(IDC_SURF_SKETCH_USE, BST_CHECKED);
    ShowBase(SurfaceBase::Sketch);
    m_filling = false;
    const scancore::SurfaceFitOptions& o = pScan->surface.options;
    if (o.perimeter == SurfacePerimeter::Sketch && o.base == SurfaceBase::Sketch)
    {
        SetStatus(L"");
        ShowSymmetryChoices();
        Refit();
        return;
    }
    OnOptionsChanged();
}

void CSurfaceDlg::Refit()
{
    ScanDocument* pScan = FindScan(m_sessionId);
    if (pScan == nullptr)
        return;
    {
        CWaitCursor wait;
        ReadSketch();
        pScan->UpdateSurface();
    }
    RefreshScanViews();
    UpdateFromScan();
}

void CSurfaceDlg::OnClear()
{
    ScanDocument* pScan = FindScan(m_sessionId);
    if (pScan == nullptr)
        return;
    pScan->SetSelection({});
    Refit();
}

void CSurfaceDlg::OnSelectChanged()
{
    ScanDocument* pScan = FindScan(m_sessionId);
    if (m_filling || pScan == nullptr)
        return;
    double angle = 0.0, radius = 0.0;
    if (ReadEdit(this, IDC_SURF_ANGLE, angle))
    {
        if (angle > 0.0 && angle < 90.0)
            pScan->surface.smoothAngle = angle;
        else
            SetStatus(L"The angle must be more than 0 and less than 90 degrees.");
    }
    if (ReadEdit(this, IDC_SURF_RADIUS, radius))
    {
        if (radius > 0.0)
            pScan->surface.brushRadius = radius;
        else
            SetStatus(L"The brush radius must be more than 0.");
    }
}

void CSurfaceDlg::OnOptionsChanged()
{
    ScanDocument* pScan = FindScan(m_sessionId);
    if (m_filling || pScan == nullptr)
        return;
    scancore::SurfaceFitOptions o = pScan->surface.options;
    for (int k = 0; k < 5; ++k)
        if (IsDlgButtonChecked(kBaseIds[k]) == BST_CHECKED)
            o.base = static_cast<SurfaceBase>(k);

    o.perimeter = IsDlgButtonChecked(IDC_SURF_RECTANGLE) == BST_CHECKED   ? SurfacePerimeter::Rectangle
                  : IsDlgButtonChecked(IDC_SURF_BOX) == BST_CHECKED        ? SurfacePerimeter::Box
                  : IsDlgButtonChecked(IDC_SURF_PROJECTION) == BST_CHECKED ? SurfacePerimeter::Projection
                  : IsDlgButtonChecked(IDC_SURF_SKETCH_USE) == BST_CHECKED ? SurfacePerimeter::Sketch
                                                                           : SurfacePerimeter::Selection;

    // Picking Use sketch starts with the sketch's own plane as the base plane
    // (Perimeter); it can then be changed.
    m_filling = true;
    if (o.perimeter == SurfacePerimeter::Sketch && pScan->surface.options.perimeter != SurfacePerimeter::Sketch)
    {
        o.base = SurfaceBase::Sketch;
        ShowBase(o.base);
    }
    // The base plane's own symmetry box is greyed and cleared.
    if (o.base == SurfaceBase::XY)
        CheckDlgButton(IDC_SURF_SYM_XY, BST_UNCHECKED);
    if (o.base == SurfaceBase::YZ)
        CheckDlgButton(IDC_SURF_SYM_YZ, BST_UNCHECKED);
    if (o.base == SurfaceBase::ZX)
        CheckDlgButton(IDC_SURF_SYM_ZX, BST_UNCHECKED);
    m_filling = false;
    const bool needSketch = o.perimeter == SurfacePerimeter::Sketch || o.base == SurfaceBase::Sketch;
    o.symmetryXY = IsDlgButtonChecked(IDC_SURF_SYM_XY) == BST_CHECKED;
    o.symmetryYZ = IsDlgButtonChecked(IDC_SURF_SYM_YZ) == BST_CHECKED;
    o.symmetryZX = IsDlgButtonChecked(IDC_SURF_SYM_ZX) == BST_CHECKED;
    o.mirrorPair = IsDlgButtonChecked(IDC_SURF_MIRROR) == BST_CHECKED;
    double tolerance = 0.0, smoothing = 0.0, offset = 0.0;
    if (!ReadEdit(this, IDC_SURF_TOLERANCE, tolerance) || !ReadEdit(this, IDC_SURF_SMOOTHING, smoothing) ||
        !ReadEdit(this, IDC_SURF_OFFSET, offset))
        return;
    if (offset < 0.0 || offset > 10000.0)
    {
        SetStatus(L"The offset must be from 0 to 10000 mm.");
        return;
    }
    if (tolerance < 0.001 || tolerance > 5.0)
    {
        SetStatus(L"The tolerance must be from 0.001 to 5 mm.");
        return;
    }
    if (smoothing < 0.0 || smoothing > 1.0)
    {
        SetStatus(L"The smoothing must be from 0 to 1.");
        return;
    }
    o.tolerance = tolerance;
    o.smoothing = smoothing;
    o.offset = offset;

    const scancore::SurfaceFitOptions& was = pScan->surface.options;
    if (o.base == was.base && o.symmetryXY == was.symmetryXY && o.symmetryYZ == was.symmetryYZ &&
        o.symmetryZX == was.symmetryZX && o.perimeter == was.perimeter && o.tolerance == was.tolerance &&
        o.smoothing == was.smoothing && o.offset == was.offset && o.mirrorPair == was.mirrorPair)
        return;
    pScan->surface.options = o;
    ShowSymmetryChoices();
    SetStatus(needSketch && pScan->surface.sketchName.empty() ? L"Choose the sketch from the list."
              : o.mirrorPair && !pScan->surface.haveMirror
                  ? L"Push Alibre Plane or Scan Plane, then click the plane to mirror the pair across."
                  : L"");
    Refit();
}

namespace
{
    // Writes one surface as IGES to path, trimmed when it has an outline.
    // False with why in problem.
    bool WriteSurfaceFile(const std::wstring& path, const scancore::BSplineSurface& surface,
                          const std::vector<std::array<double, 2>>& outlineUV,
                          const std::vector<scancore::Point3>& outline, CString& problem)
    {
        const bool trimmed = !outline.empty();
        scancore::IgesHeader header;
        for (wchar_t c : std::filesystem::path(path).filename().wstring())
            header.fileName += (c < 128) ? static_cast<char>(c) : '_';      // plain ASCII
        header.timestamp = Timestamp();
        std::string message;
        const std::string bytes = trimmed ? scancore::WriteIgesTrimmedSurface(surface, outlineUV, outline, header)
                                          : scancore::WriteIgesSurface(surface, header);
        if (!scancore::WriteFileAtomically(path, bytes, message))
        {
            Log(L"[surface] %s", Widen(message).c_str());
            problem = Widen(message).c_str();
            return false;
        }
        Log(L"[surface] wrote %s (%s, %d x %d control points, %zu outline points)", path.c_str(),
            trimmed ? L"trimmed" : L"untrimmed", surface.countU, surface.countV, outline.size());
        return true;
    }

    // Writes one surface (trimmed when it has an outline) as IGES beside the
    // log, and inserts it into the part. Returns the new design surface's name,
    // or an empty string with why in problem.
    CString InsertSurface(const std::wstring& sessionId, const std::wstring& fileName,
                          const scancore::BSplineSurface& surface, const std::vector<std::array<double, 2>>& outlineUV,
                          const std::vector<scancore::Point3>& outline, CString& problem)
    {
        const bool trimmed = !outline.empty();
        const std::wstring path = LogFolderPath() + fileName;
        if (!WriteSurfaceFile(path, surface, outlineUV, outline, problem))
            return CString();

        const CString hint = trimmed ? L" Try Use scan bounding rectangle: trimmed surfaces aren't proven yet." : L"";
        const auto start = std::chrono::steady_clock::now();
        try
        {
            IADSessionPtr session = theApp.m_pRoot->GetSessions()->GetItem(_variant_t(sessionId.c_str()));
            IADPartSessionPtr part = session;
            if (part == nullptr)
            {
                problem = L"Surfaces can only be inserted into a part.";
                return CString();
            }
            IADDesignSurfacesPtr surfaces = part->GetDesignSurfaces();
            const long before = surfaces->GetCount();
            IObjectCollectorPtr inserted = surfaces->InsertFromFile(
                _bstr_t(path.c_str()), ADFaceProcessingType_AD_STITCH_ADJOINING_FACES, VARIANT_TRUE /* heal */,
                VARIANT_FALSE /* make tolerant */, ADUnits_AD_MILLIMETERS);
            const long returned = (inserted != nullptr) ? inserted->GetCount() : -1;
            const long after = part->GetDesignSurfaces()->GetCount();
            const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();

            CString surfaceName;
            long faces = 0, edges = 0;
            if (after > before)
            {
                IADDesignSurfacePtr designSurface = part->GetDesignSurfaces()->GetItem(_variant_t(after - 1));
                if (designSurface != nullptr)
                {
                    surfaceName = static_cast<LPCWSTR>(designSurface->GetName());
                    faces = designSurface->GetFaces()->GetCount();
                    edges = designSurface->GetEdges()->GetCount();
                }
            }
            Log(L"[surface] InsertFromFile returned %ld objects; design surfaces %ld to %ld; %s: %ld faces, %ld "
                L"edges; %.2f s",
                returned, before, after, surfaceName.IsEmpty() ? L"(none)" : static_cast<LPCWSTR>(surfaceName), faces,
                edges, seconds);
            if (after > before && faces > 0 && !surfaceName.IsEmpty())
                return surfaceName;
            problem.Format(L"Alibre didn't make a surface from %s.%s", fileName.c_str(), static_cast<LPCWSTR>(hint));
            return CString();
        }
        catch (const _com_error& error)
        {
            const _bstr_t description = error.Description();
            Log(L"[surface] InsertFromFile failed: hr=0x%08X %s", static_cast<unsigned>(error.Error()),
                description.length() > 0 ? static_cast<LPCWSTR>(description) : L"");
            problem.Format(L"Inserting the surface failed (hr=0x%08X) %s%s", static_cast<unsigned>(error.Error()),
                           description.length() > 0 ? static_cast<LPCWSTR>(description) : L"",
                           static_cast<LPCWSTR>(hint));
            return CString();
        }
    }
}

void CSurfaceDlg::OnCreate()
{
    AFX_MANAGE_STATE(AfxGetStaticModuleState());
    ScanDocument* pScan = FindScan(m_sessionId);
    if (pScan == nullptr || !pScan->surface.result.ok || theApp.m_pRoot == nullptr)
        return;
    const scancore::SurfaceFitResult& r = pScan->surface.result;
    const bool trimmed = !r.outline.empty();
    const auto start = std::chrono::steady_clock::now();
    const int number = ++pScan->surface.surfaces;
    wchar_t name[64];
    swprintf_s(name, L"scan-surface-%d.igs", number);

    SetStatus(r.mirrored ? L"Inserting the surfaces..." : L"Inserting the surface...");
    CWaitCursor wait;
    CString problem;
    const CString first = InsertSurface(m_sessionId, name, r.surface, r.outlineUV, r.outline, problem);
    CString second;
    if (!first.IsEmpty() && r.mirrored)
    {
        swprintf_s(name, L"scan-surface-%d-mirror.igs", number);
        second = InsertSurface(m_sessionId, name, r.mirrorSurface, r.mirrorOutlineUV, r.mirrorOutline, problem);
    }
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();

    CString status;
    if (first.IsEmpty() || (r.mirrored && second.IsEmpty()))
    {
        if (!first.IsEmpty())
            status.Format(L"%s inserted, but its mirror image wasn't: %s", static_cast<LPCWSTR>(first),
                          static_cast<LPCWSTR>(problem));
        else
            status = problem;
        MessageBeep(MB_ICONWARNING);
    }
    else if (r.mirrored)
    {
        status.Format(L"%s and its mirror image %s inserted%s in %.1f s. Use them with Alibre's Extrude To Geometry.",
                      static_cast<LPCWSTR>(first), static_cast<LPCWSTR>(second),
                      trimmed ? L", trimmed to the outline" : L"", seconds);
    }
    else
    {
        status.Format(L"%s inserted%s in %.1f s. Use it with Alibre's Extrude To Geometry.",
                      static_cast<LPCWSTR>(first), trimmed ? L", trimmed to the outline" : L"", seconds);
    }
    SetStatus(status);
    RefreshScanViews();
}

void CSurfaceDlg::OnExport()
{
    AFX_MANAGE_STATE(AfxGetStaticModuleState());
    ScanDocument* pScan = FindScan(m_sessionId);
    if (pScan == nullptr || !pScan->surface.result.ok)
        return;
    const scancore::SurfaceFitResult& r = pScan->surface.result;
    const bool trimmed = !r.outline.empty();

    static std::wstring lastFolder;     // where the last export went, for this run of Alibre
    wchar_t suggested[64];
    swprintf_s(suggested, L"scan-surface-%d.igs", pScan->surface.surfaces + 1);
    CFileDialog dialog(FALSE, L"igs", suggested, OFN_OVERWRITEPROMPT | OFN_HIDEREADONLY | OFN_PATHMUSTEXIST,
                       L"IGES files (*.igs;*.iges)|*.igs;*.iges|All files (*.*)|*.*||", this);
    dialog.m_ofn.lpstrTitle = r.mirrored ? L"Export Surfaces" : L"Export Surface";
    if (!lastFolder.empty())
        dialog.m_ofn.lpstrInitialDir = lastFolder.c_str();
    if (dialog.DoModal() != IDOK)
        return;
    const std::filesystem::path path = static_cast<LPCWSTR>(dialog.GetPathName());
    lastFolder = path.parent_path().wstring();

    // The mirror image goes beside it as <name>-mirror, with the same extension.
    std::filesystem::path mirrorPath = path;
    if (r.mirrored)
    {
        mirrorPath.replace_filename(path.stem().wstring() + L"-mirror" + path.extension().wstring());
        std::error_code error;
        if (std::filesystem::exists(mirrorPath, error))
        {
            CString question;
            question.Format(L"%s already exists.\nDo you want to replace it?", mirrorPath.filename().c_str());
            if (MessageBox(question, L"Export Surfaces", MB_YESNO | MB_ICONWARNING) != IDYES)
                return;
        }
    }

    CWaitCursor wait;
    CString problem, status;
    if (!WriteSurfaceFile(path.wstring(), r.surface, r.outlineUV, r.outline, problem) ||
        (r.mirrored && !WriteSurfaceFile(mirrorPath.wstring(), r.mirrorSurface, r.mirrorOutlineUV, r.mirrorOutline,
                                         problem)))
    {
        status = problem;
        MessageBeep(MB_ICONWARNING);
    }
    else if (r.mirrored)
    {
        status.Format(L"Wrote %s and %s (IGES%s). Import them into Alibre to compare.",
                      path.filename().c_str(), mirrorPath.filename().c_str(), trimmed ? L", trimmed" : L"");
    }
    else
    {
        status.Format(L"Wrote %s (IGES%s). Import it into Alibre to compare.",
                      path.filename().c_str(), trimmed ? L", trimmed" : L"");
    }
    SetStatus(status);
}

void CSurfaceDlg::OnDetect()
{
    AFX_MANAGE_STATE(AfxGetStaticModuleState());
    ScanDocument* pScan = FindScan(m_sessionId);
    if (pScan == nullptr)
        return;
    SetStatus(L"Scoring the world planes as planes of symmetry...");
    CWaitCursor wait;
    const auto start = std::chrono::steady_clock::now();
    scancore::SymmetryOptions options;
    const std::array<scancore::SymmetryScore, 3> scores = scancore::ScoreWorldPlanes(pScan->mesh, options);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();

    // Those with 80% within 0.2 mm, but not the base plane, and at most the best two.
    const int ids[3] = { IDC_SURF_SYM_XY, IDC_SURF_SYM_YZ, IDC_SURF_SYM_ZX };
    const wchar_t* names[3] = { L"XY", L"YZ", L"ZX" };
    const double least = 0.8;
    int order[3] = { 0, 1, 2 };
    std::sort(std::begin(order), std::end(order), [&](int a, int b) { return scores[a].within > scores[b].within; });
    int ticked = 0;
    CString text;
    for (int k = 0; k < 3; ++k)
    {
        pScan->detectedSymmetry[k] = scores[k].within >= least;
        CString one;
        one.Format(L"%s%s: %.0f%%", k == 0 ? L"" : L", ", names[k], 100.0 * scores[k].within);
        text += one;
    }
    text += L" within 0.2 mm of the mirror image";
    for (int k : order)
    {
        const bool use = scores[k].within >= least && GetDlgItem(ids[k])->IsWindowEnabled() && ticked < 2;
        CheckDlgButton(ids[k], use ? BST_CHECKED : BST_UNCHECKED);
        ticked += use ? 1 : 0;
    }
    SetDlgItemText(IDC_SURF_SYMMETRY_SCORE, text);
    Log(L"[surface] detect: XY %.1f%%, YZ %.1f%%, ZX %.1f%% within %.2f mm (rms %.4f, %.4f, %.4f mm); %d ticked; "
        L"%.2f s",
        100.0 * scores[0].within, 100.0 * scores[1].within, 100.0 * scores[2].within, options.tolerance,
        scores[0].rms, scores[1].rms, scores[2].rms, ticked, seconds);
    OnOptionsChanged();
    if (ticked == 0)
        SetStatus(L"No world plane is a plane of symmetry (80% within 0.2 mm). Align the scan's symmetry plane to "
                  L"one in Orient first.");
}
