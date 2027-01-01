// Eclipse - the ids of other layers a layer keeps, renumbered when layers are copied.
#include "model/scene/LayerReferences.h"

void LayerReferences::renumber(Layer& layer, QHash<int, int> const& ids, Outside outside)
{
    each(layer, [&](Kind kind, int& id) {
        // A matte or an anchor left behind may still be there, in the scene the copy came from.
        bool const droppable = kind == Parent || kind == DriverSource || kind == PublishedLayer || kind == ReactionSource;
        if (auto const now = ids.constFind(id); now != ids.cend())
            id = *now;
        else if (outside == DropOutside && droppable)
            id = 0;
    });
    if (layer.parent == 0)
        layer.parentBone = -1;
}

bool LayerReferences::follows(Layer const& layer, int id)
{
    bool found = false;
    each(layer, [&](Kind kind, int source) { found = found || ((kind == DriverSource || kind == ReactionSource) && source == id); });
    return found;
}
