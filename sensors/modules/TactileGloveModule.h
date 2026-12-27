#pragma once

#include "WorkspaceModule.h"
#include "../shared/ContactTimeline.h"

class QApplication;

namespace Workbench {
class TactileGloveModule final : public WorkspaceModule {
public:
    explicit TactileGloveModule(QMainWindow &window);
    ~TactileGloveModule() override;
    QList<Panel> panels() const override;
    void retranslate() override;
    static bool appendEditionInfo(QJsonObject &info);
    static int runStandalone(QApplication &app, bool offline, const QStringList &arguments);
    static std::unique_ptr<ContactTimeline> createContactReader();

private:
    QDockWidget *m_dock;
};
} // namespace Workbench
