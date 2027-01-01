// Eclipse - the Camera view: Permanent Selection.
#include "canvas/Canvas.h"

void Canvas::setPermanentSelection(bool on)
{
    if (on == m_permanentSelection)
        return;
    m_permanentSelection = on;
    emit permanentSelectionChanged(on);
}
