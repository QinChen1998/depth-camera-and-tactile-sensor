#pragma once
#include "MotionAnalysis.h"
#include "../shared/ContactTimeline.h"
#include "MotionPlayer.h"
#include <QWidget>

class QCheckBox;
class QComboBox;
class QLabel;
class QProcess;
class QPushButton;
class QSpinBox;
class QStackedWidget;
class QTableWidget;
class RvPointCloudCanvas;

namespace Motion {
class Preview;
class Review final : public QWidget {
    Q_OBJECT
public:
    Review(Player *player,QWidget *parent,std::unique_ptr<Workbench::ContactTimeline> contact);
    ~Review() override;
    bool load(const QString &path);
    void refresh();
    bool running() const;
signals:
    void processingChanged();
protected:
    void showEvent(QShowEvent *) override;
    void changeEvent(QEvent *) override;
private:
    void translateUi();
    void launch();
    void updateContact();
    void render(int index);
    void showTable(const QJsonObject &row);
    void feedback(const QString &text);
    Player *m_player;
    Analysis m_analysis;
    std::unique_ptr<Workbench::ContactTimeline> m_contact;
    QProcess *m_process;
    QString m_source, m_output, m_runningSource;
    QByteArray m_sessionHash;
    int m_index=-2;
    QJsonObject m_row;
    QPushButton *m_run,*m_load,*m_glove=nullptr;
    QLabel *m_banner,*m_hint,*m_info,*m_contactInfo=nullptr;
    QSpinBox *m_offset=nullptr,*m_threshold=nullptr,*m_marker;
    QCheckBox *m_detect;
    QComboBox *m_selector;
    Preview *m_preview;
    QTableWidget *m_table;
    QStackedWidget *m_stack;
    RvPointCloudCanvas *m_canvas;
    SceneInstanceBuffer *m_buffer;
    bool m_cancel=false, m_mapLoaded=false;
};
} // namespace Motion
