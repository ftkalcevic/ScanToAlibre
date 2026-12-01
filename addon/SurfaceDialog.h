// SurfaceDialog.h : 5 Surface, a modeless dialog that fits a B-spline surface
// to selected areas of the scan and inserts it into the part as an Alibre
// design surface (an IGES file through DesignSurfaces->InsertFromFile).
//
// While it's open the scan view draws the selection (orange), the fitted
// surface (a green grid) and the outline it's trimmed to (yellow). Smooth Area
// down: a click selects the smooth area round it; Brush down: the triangles
// within the radius. Clicking a selected triangle takes that area away again.

#pragma once

#include "StepDialog.h"
#include "SurfaceFit.h"

class CSurfaceDlg : public CStepDialog
{
public:
    explicit CSurfaceDlg(const std::wstring& sessionId);

    // Shows what the view changed: the selection and the fit.
    void UpdateFromScan();

protected:
    BOOL OnInitDialog() override;

    afx_msg void OnDestroy();
    afx_msg void OnPickSmooth();
    afx_msg void OnPickBrush();
    afx_msg void OnClear();
    afx_msg void OnSelectChanged();
    afx_msg void OnOptionsChanged();
    afx_msg void OnCreate();
    afx_msg void OnExport();
    afx_msg void OnDetect();
    afx_msg void OnSketchDropDown();
    afx_msg void OnSketchChosen();
    afx_msg void OnPickMirrorAlibre();
    afx_msg void OnPickMirrorScan();

    DECLARE_MESSAGE_MAP()

private:
    void SetStatus(const CString& text);
    void ToggleClickMode(int mode);
    void ShowClickMode();
    // Nothing selected in Alibre, so clicking the plane still selected is a change.
    void ClearAlibreSelection();
    // Greys the symmetry box of the base plane (a plane can't mirror across
    // itself), and with Use sketch the offset, which it doesn't use.
    void ShowSymmetryChoices();
    // Fills the sketch list with the part's sketches, keeping the chosen one.
    void FillSketches();
    // With Use sketch or the Perimeter base plane, reads the chosen sketch into
    // the fit's options (or why it can't be used), so edits to it show at every fit.
    void ReadSketch();
    // Ticks the base plane's radio button.
    void ShowBase(scancore::SurfaceBase base);
    // Fits again, then redraws.
    void Refit();

    bool m_filling = false;     // setting the controls, so their change notices are ignored
};

// Called by the scan view when the selection has changed.
void SurfaceViewChanged();
