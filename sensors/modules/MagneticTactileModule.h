#pragma once

#include "WorkspaceModule.h"

class TactileDockWidget;

namespace Workbench {
class MagneticTactileModule final : public WorkspaceModule {
public:
    explicit MagneticTactileModule(QMainWindow &window);
    ~MagneticTactileModule() override;
    QList<Panel> panels() const override;
    void retranslate() override;
    static bool appendEditionInfo(QJsonObject &info);
    void start() override;
    void stop() override;
    void handlePortEvent(const QByteArray &eventType, void *message);
    TactileDockWidget *dock() const { return m_dock; }

private:
    TactileDockWidget *m_dock;
};
} // namespace Workbench
