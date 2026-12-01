// SketchReader.h : reads a part's sketch for 5 Surface's Use sketch perimeter.
//
// The sketch's lines, circular arcs, circles and B-splines are sampled in its
// own (s, t) millimetres and joined end to end into closed loops; the largest
// trims the surface. The sketch's plane, from MapFromSketchToWorld, is the
// surface's base plane. Reference (construction) figures, points and figures
// Alibre won't read (its hidden reference figures) are left out.

#pragma once

#include <string>
#include <vector>

#include "SketchPerimeter.h"
#include "SurfaceFit.h"

// The names of the part's 2D sketches, in Alibre's order.
std::vector<std::wstring> ListPartSketches(const std::wstring& sessionId);

// Reads the named sketch's plane and its largest closed loop, sampled within
// tolerance (mm). Returns false with a message for the dialog if the sketch
// can't be found, or (with needOutline, for the Use sketch perimeter) has no
// closed loop; for the Perimeter base plane alone its plane is enough.
bool ReadSketchPerimeter(const std::wstring& sessionId, const std::wstring& name, double tolerance,
                         bool needOutline, scancore::SurfaceFrame& frame, std::vector<scancore::Point2>& outline,
                         std::wstring& message);
