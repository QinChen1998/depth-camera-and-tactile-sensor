#include "WorkspaceModule.h"
#ifndef DCTS_CUSTOMER_BUILD
#include "TactileGloveModule.h"
#endif

namespace Workbench {
ContactFactory contactFactoryFor(Devices devices)
{
#ifndef DCTS_CUSTOMER_BUILD
    if (supports(devices) && devices.testFlag(Device::DepthCamera) && devices.testFlag(Device::TactileGlove))
        return &TactileGloveModule::createContactReader;
#else
    Q_UNUSED(devices)
#endif
    return nullptr;
}
} // namespace Workbench
