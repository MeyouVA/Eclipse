// Eclipse - resolve the literal label typed into an exposure cell.
#pragma once

#include "model/scene/Layer.h"

namespace exposure_entry {

// First matching drawing, or the next index for a new drawing. An empty label clears the cell.
inline int drawingTarget(Layer const& layer, QString const& trimmedLabel)
{
    if (trimmedLabel.isEmpty())
        return Layer::kNoDrawing;
    for (int i = 0; i < layer.drawings.size(); ++i)
        if (layer.drawingLabel(i) == trimmedLabel)
            return i;
    return int(layer.drawings.size());
}

}
