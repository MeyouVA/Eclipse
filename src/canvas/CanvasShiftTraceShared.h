// Eclipse - internal Shift and Trace guard for automatic drawing conversion.
#pragma once

class Canvas;
class Scene;

namespace canvas_shift_trace {

// False only when conversion cannot leave any possible Shift and Trace source.
bool mayHaveReferenceAfterMorph(Canvas const& canvas, Scene const& scene);

}  // namespace canvas_shift_trace
