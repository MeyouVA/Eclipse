// Eclipse - the ids of other layers a layer keeps: the one list of them, for whatever copies, renumbers or checks layers.
#pragma once

#include "model/scene/Layer.h"

#include <QHash>

namespace LayerReferences {

enum Kind { Parent, EffectLayer, DriverSource, ConstraintAnchor, PublishedLayer, ReactionSource };

// Every reference `layer` holds, one after the other (0: to none); `visit(kind, id)` may change the id.
template <typename LayerType, typename Visit>
void each(LayerType& layer, Visit&& visit)
{
    visit(Parent, layer.parent);
    for (auto& effect : layer.effects)
        visit(EffectLayer, effect.matte);
    for (auto& driver : layer.drivers)
        visit(DriverSource, driver.source);
    for (auto& anchor : layer.constraint.anchors)
        visit(ConstraintAnchor, anchor);
    for (auto& published : layer.published)
        visit(PublishedLayer, published.layer);
    for (auto& reaction : layer.reactions)
        visit(ReactionSource, reaction.source);
}

// Whether the pose of `layer` is read from that other layer's.
ECLIPSE_MODEL_API bool follows(Layer const& layer, int id);

// What a reference to a layer that did not come along becomes.
enum Outside { KeepOutside, DropOutside };
// Layers copied under other numbers: the references among them follow (`ids`: the number each had -> the one it has).
ECLIPSE_MODEL_API void renumber(Layer& layer, QHash<int, int> const& ids, Outside outside);

}
