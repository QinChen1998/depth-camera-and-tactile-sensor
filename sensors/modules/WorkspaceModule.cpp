#include "WorkspaceModule.h"
#if DCTS_HAS_GLOVE && DCTS_HAS_CAMERA
#include "TactileGloveModule.h"
#endif

namespace Workbench {
ContactFactory contactFactoryFor(Devices devices)
{
#if DCTS_HAS_GLOVE && DCTS_HAS_CAMERA
    if (supports(devices) && devices.testFlag(Device::DepthCamera) && devices.testFlag(Device::TactileGlove))
        return &TactileGloveModule::createContactReader;
#else
    Q_UNUSED(devices)
#endif
    return nullptr;
}
} // namespace Workbench
