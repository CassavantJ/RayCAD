// The operation types src/cam ships (cam.h registerBuiltinOperationTypes, task T-035). Each new type in src/cam/ops
// adds its line here (docs/operation_types.md).
#include "contour2d.h"
#include "drill.h"
#include "engrave.h" // T-056
#include "face.h"
#include "helicalbore.h" // feature gap 10
#include "threadmill.h"  // T-056
// T-055: slot and chamfer2d
#include "adaptive2d/op.h" // T-061
#include "adaptive3d/op.h" // gap B3
#include "chamfer2d.h"
#include "flatarea3d/op.h" // gap B3: 3D finishing
#include "parallel3d/op.h" // gap B3: 3D finishing
#include "pencil3d/op.h"   // gap B3: 3D finishing
#include "pocket2d.h"
#include "scallop3d/op.h" // gap B3: 3D finishing
#include "slot.h"
#include "waterline3d/op.h" // gap B3: 3D finishing

namespace ray::cam {

void registerBuiltinOperationTypes(OperationRegistry& registry)
{
    registry.add(ops::makeDrillOperationType());
    registry.add(ops::makeEngraveOperationType());     // T-056
    registry.add(ops::makeThreadmillOperationType());  // T-056
    registry.add(ops::makeHelicalBoreOperationType()); // feature gap 10: "Bore (helical)"
    registry.add(ops::makeFaceOperationType());        // T-052
    registry.add(ops::makeContour2dOperationType());   // "contour2d" (T-053)
    // T-055: slot and chamfer2d
    registry.add(ops::makeSlotOperationType());
    registry.add(ops::makeChamfer2dOperationType());
    registry.add(ops::makePocket2dOperationType());    // T-054
    registry.add(ops::makeAdaptive2dOperationType());  // T-061
    registry.add(ops::makeAdaptive3dOperationType());  // gap B3: 3D adaptive roughing
    registry.add(ops::makeParallel3dOperationType());  // gap B3: 3D parallel finishing
    registry.add(ops::makeWaterline3dOperationType()); // gap B3: 3D waterline finishing
    registry.add(ops::makeScallop3dOperationType());   // gap B3: 3D scallop finishing
    registry.add(ops::makePencil3dOperationType());    // gap B3: 3D pencil finishing
    registry.add(ops::makeFlatarea3dOperationType());  // gap B3: 3D flat-area finishing
}

} // namespace ray::cam
