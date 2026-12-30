#include "MotionWindow.h"
#include "../../AppEdition.h"
#include "MotionInstrument.h"
#include "MotionCalibrationDialog.h"
#ifndef DCTS_CUSTOMER_BUILD
#include "MotionReview.h"
#include "MotionSlam.h"
#endif
#include "MotionSpatialView.h"
#include "../DepthSdkClient.h"
#include "../RvSessionController.h"
#include "../RvTunerController.h"
#include <QAction>
#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QDir>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTabWidget>
#include <QSlider>
#include <cmath>

namespace Motion {
namespace {
#ifndef DCTS_CUSTOMER_BUILD
QString clockText(qint64 ns) {
    const qint64 t=ns/100000000;
    return QString("%1:%2.%3").arg(t/600,2,10,QChar('0')).arg(t/10%60,2,10,QChar('0')).arg(t%10);
}
#endif
QString triple(QVector3D v) {
    return QString("(%1, %2, %3)").arg(v.x(),0,'f',3).arg(v.y(),0,'f',3).arg(v.z(),0,'f',3);
}
QLabel *label(QWidget *parent,bool wrap=true) {
    auto *out=new QLabel(parent);
    out->setTextFormat(Qt::PlainText);
    out->setWordWrap(wrap);
    out->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    out->setTextInteractionFlags(Qt::TextSelectableByMouse);
    return out;
}
QPushButton *button(const char *id,QWidget *parent) {
    auto *out=new QPushButton(parent); out->setObjectName(id); return out;
}
}
Window::Window(RvSessionController *controller,QWidget *parent,Workbench::ContactFactory contacts)
    : QWidget(parent,Qt::Window),m_controller(controller),m_contacts(contacts),
      m_session(controller?controller->depthSdk()->motion():new Session(Session::Source::Simulation,this)) {
    setObjectName(controller?"motionWindow":"motionOfflineWindow");
    resize(1010,710); setMinimumSize(740,525);
    auto *layout=new QVBoxLayout(this);
    layout->setContentsMargins(14,12,14,12); layout->setSpacing(8);
    m_state=label(this); m_state->setObjectName("motionState");
    connect(m_session,&Session::updated,this,&Window::refresh);
    m_tabs=new QTabWidget(this); m_tabs->setObjectName("motionTabs");
    m_reference=new QComboBox(m_tabs);
    m_reference->setObjectName("motionLevelReference");
    m_reference->addItem(QString(),int(LevelReference::UsbUp));
    m_reference->addItem(QString(),int(LevelReference::Landscape));
    const auto reference=savedLevelReference();
    m_reference->setCurrentIndex(m_reference->findData(int(reference)));
    m_tabs->setCornerWidget(m_reference);
    m_tabs->addTab(createLevelPanel(),QString());
    m_spatial=new SpatialView(m_session,m_tabs);
    m_spatial->setLevelReference(reference);
    m_tabs->addTab(m_spatial,QString());
    connect(m_reference,&QComboBox::currentIndexChanged,this,[this] {
        const auto reference=LevelReference(m_reference->currentData().toInt());
        if (m_controller) saveLevelReference(reference);
        m_spatial->setLevelReference(reference);
        refresh();
    });
    connect(m_tabs,&QTabWidget::currentChanged,this,[this](int page) {
        m_reference->setVisible(page==0 || page==1);
        refresh();
    });
    if (AppEdition::Customer && controller) {
        // Both live panels use the shared camera. Recording, analysis,
        // playback and stream controls stay in the normal edition.
        layout->addWidget(m_state);
        layout->addWidget(m_tabs,1);
        retranslate();
        return;
    }
#ifndef DCTS_CUSTOMER_BUILD
    auto *controls=new QHBoxLayout;
    m_source=label(this,false); m_source->setObjectName("motionSource");
    auto font=m_source->font(); font.setWeight(QFont::DemiBold); m_source->setFont(font);
    controls->addWidget(m_source,1);
    m_request=new QCheckBox(this); m_request->setObjectName("motionRequested");
    m_capture=button(controller?"motionCapture":"motionReturnToCamera",this); m_pause=button("motionPause",this);
    m_restart=button("motionRestart",this); m_demo=controller?nullptr:button("motionDemo",this);
    m_open=button("motionOpen",this);
    if (controller) {
        auto *options=new QHBoxLayout;
        m_syncProfile=new QComboBox(this);
        m_syncProfile->setObjectName("motionSyncProfile");
        for (int hz:{0,15,30}) m_syncProfile->addItem(QString(),hz);
        options->addWidget(m_request);
        options->addWidget(m_syncProfile,1);
        controls->addLayout(options);
    }
    for (auto *b:{m_capture,m_pause,m_restart,m_demo,m_open}) if (b) controls->addWidget(b);
    m_capture->setVisible(controller!=nullptr); m_request->setVisible(controller!=nullptr);
    m_pause->setVisible(controller==nullptr); m_restart->setVisible(controller==nullptr);
    layout->addLayout(controls);
    m_seekBar=new QWidget(this);
    auto *seekLayout=new QHBoxLayout(m_seekBar);
    seekLayout->setContentsMargins(0,0,0,0);
    m_back=button("motionPreviousFrame",m_seekBar);
    m_next=button("motionNextFrame",m_seekBar);
    m_timeline=new QSlider(Qt::Horizontal,m_seekBar);
    m_timeline->setRange(0,1000000);
    m_timeline->setObjectName("motionTimeline");
    seekLayout->addWidget(m_back); seekLayout->addWidget(m_timeline,1); seekLayout->addWidget(m_next);
    layout->addWidget(m_seekBar);
    m_seekBar->hide();
    layout->addWidget(m_state);
    layout->addWidget(m_tabs,1);
    m_tabs->addTab(createCapturePage(),QString());
    m_result=label(this); m_result->setObjectName("motionResult"); m_result->hide();
    auto *saved=new QHBoxLayout;
    m_replay=button("motionReplaySaved",this);
    m_analyse=button("motionAnalyseSaved",this);
    m_trajectory=button("motionSlamSaved",this);
    saved->addWidget(m_result,1);
    for (auto *b:{m_replay,m_analyse,m_trajectory}) {
        b->hide();
        saved->addWidget(b);
    }
    layout->addLayout(saved);
    const auto go=[this](int page){
        if (m_player) {
            if (m_player->recording()) m_tabs->setCurrentIndex(page);
        } else if (!m_completed.isEmpty() && !m_session->recorder().open()) {
            emit playbackRequested(m_completed,page);
        }
    };
    connect(m_replay,&QPushButton::clicked,this,[go]{go(2);});
    connect(m_analyse,&QPushButton::clicked,this,[go]{go(3);});
    connect(m_trajectory,&QPushButton::clicked,this,[go]{go(4);});
    auto *bottom=new QHBoxLayout;
    m_stats=label(this); m_stats->setObjectName("motionStats");
    m_record=button("motionRecord",this); bottom->addWidget(m_stats,1); bottom->addWidget(m_record);
    layout->addLayout(bottom);
    m_record->setVisible(controller!=nullptr);
    m_record->setEnabled(false);
    m_record->setMinimumHeight(34);
    m_record->setStyleSheet("QPushButton{border:0;border-radius:6px;padding:5px 20px;font-weight:600;"
                            "background:#056858;color:white} QPushButton:hover{background:#045348}"
                            "QPushButton[recording=true]{background:#b42330}"
                            "QPushButton:disabled{background:#dce3e8;color:#536476}");
    if (controller) {
        auto *sdk=controller->depthSdk();
        connect(m_request,&QCheckBox::clicked,this,[this,sdk](bool enabled){
            sdk->setMotionRequested(enabled); refresh();
        });
        connect(m_syncProfile,&QComboBox::activated,this,[this,sdk](int index){
            sdk->setRequestedSyncHz(m_syncProfile->itemData(index).toInt()); refresh();
        });
        connect(m_capture,&QPushButton::clicked,this,[this]{
            if (m_controller->userStopped()) m_controller->start();
            else m_controller->stop();
            refresh();
        });
        connect(controller,&RvSessionController::stateChanged,this,&Window::refresh);
    } else {
        m_player=new Player(m_session,this);
        m_review=new Review(m_player,m_tabs,m_contacts ? m_contacts() : nullptr);
        m_tabs->addTab(m_review,QString());
        m_slam=new SlamPanel(m_player,m_tabs);
        m_tabs->addTab(m_slam,QString());
        connect(m_slam,&SlamPanel::openRecordingRequested,this,&Window::openRecording);
        connect(m_slam,&SlamPanel::processingChanged,this,&Window::refresh);
        connect(m_review,&Review::processingChanged,this,&Window::refresh);
        connect(m_player,&Player::changed,this,&Window::refresh);
        connect(m_player,&Player::failed,this,[this](const QString &error){
            m_result->setText(error); m_result->show();
        });
        connect(m_pause,&QPushButton::clicked,this,[this]{ m_player->pause(!m_player->paused()); });
        connect(m_restart,&QPushButton::clicked,m_player,&Player::restart);
        connect(m_back,&QPushButton::clicked,this,[this]{m_player->stepDepth(-1);});
        connect(m_next,&QPushButton::clicked,this,[this]{m_player->stepDepth(1);});
        connect(m_timeline,&QSlider::sliderReleased,this,[this]{
            m_player->seek(qRound64(double(m_timeline->value())/m_timeline->maximum()*m_player->durationNs()));
        });
        connect(m_timeline,&QSlider::actionTriggered,this,[this](int action){
            if (action==QAbstractSlider::SliderMove || m_timeline->isSliderDown()) return;
            m_player->seek(qRound64(double(m_timeline->sliderPosition())/m_timeline->maximum()*m_player->durationNs()));
        });
        // No preview generator runs until the user explicitly asks for a simulation.
        m_player->demo();
        m_player->pause(true);
        connect(m_demo,&QPushButton::clicked,this,[this]{
            if (processing()) return;
            m_result->hide(); m_folder->clear();
            m_player->demo();
            showPage(2);
        });
    }
    connect(m_open,&QPushButton::clicked,this,&Window::openRecording);
    connect(m_record,&QPushButton::clicked,this,&Window::toggleRecording);
    connect(m_lossless,&QCheckBox::toggled,this,&Window::refresh);
    connect(m_session,&Session::recordingFinished,this,&Window::recordingEnded);
    retranslate();
#endif
}
QWidget *Window::createLevelPanel() {
    auto *panel=new QWidget(this);
    auto *orientation=new QVBoxLayout(panel);
    m_instrument=new Instrument(panel); orientation->addWidget(m_instrument,1);
    m_axes=label(panel); m_axes->setObjectName("motionAxes"); orientation->addWidget(m_axes);
    auto *tools=new QHBoxLayout;
    m_hint=label(panel); tools->addWidget(m_hint,1);
    m_zero=button("motionZero",panel);
    tools->addWidget(m_zero);
    connect(m_zero,&QPushButton::clicked,m_session,&Session::zeroHeading);
    if (!AppEdition::Customer || !m_controller) {
        m_calibrate=button("motionCalibrate",panel);
        m_cancel=button("motionCancel",panel);
        m_calibrate->setVisible(m_controller!=nullptr);
        tools->addWidget(m_calibrate); tools->addWidget(m_cancel);
        connect(m_calibrate,&QPushButton::clicked,this,&Window::calibrate);
        connect(m_cancel,&QPushButton::clicked,this,[this]{m_ahead.reset(); refresh();});
    }
    m_faces=button("motionFaces",panel);
    m_faces->setVisible(m_controller!=nullptr);
    tools->addWidget(m_faces);
    connect(m_faces,&QPushButton::clicked,this,[this]{
        m_ahead.reset();
        if (m_result) m_result->hide();
        CalibrationDialog::showFor(m_session,this);
        refresh();
    });
    orientation->addLayout(tools);
    return panel;
}
bool Window::processing() const {
#ifndef DCTS_CUSTOMER_BUILD
    return (m_slam && m_slam->running()) || (m_review && m_review->running());
#else
    return false;
#endif
}
void Window::showPage(int page) {
    m_tabs->setCurrentIndex(page);
    show(); raise(); activateWindow(); refresh();
}
void Window::detachCamera() {
    if (!m_controller) return;
    m_startTimeout.stop();
    // Hide immediately even if the file writer still has queued packets.
    m_ahead.reset();
    if (m_session->recorder().writing()) m_session->clearCapture();
    for (auto *dialog:findChildren<QFileDialog *>(QString(),Qt::FindDirectChildrenOnly))
        dialog->reject();
    hide();
}
void Window::showEvent(QShowEvent *event) { QWidget::showEvent(event); refresh(); }
void Window::changeEvent(QEvent *e) {
    QWidget::changeEvent(e);
    if (e->type()==QEvent::LanguageChange) retranslate();
}
void Window::closeEvent(QCloseEvent *event) {
    m_startTimeout.stop();
    if (m_session->recorder().open()) {
        m_closing=true; m_session->stopRecording(); event->ignore(); refresh(); return;
    }
    m_closing=false;
    m_ahead.reset();
#ifndef DCTS_CUSTOMER_BUILD
    if (m_slam) m_slam->stop();
#endif
    if (m_player) m_player->pause(true);
    QWidget::closeEvent(event);
}
void Window::openRecording() {
    if (processing() || m_session->recorder().open()) return;
    const auto directory=m_player && !m_player->sourceFile().isEmpty()
        ?QFileInfo(m_player->sourceFile()).absolutePath():m_target;
    const auto path=QFileDialog::getOpenFileName(this,tr("Open three-stream recording"),directory,
        tr("Recording (session.json)"),nullptr,QFileDialog::DontUseNativeDialog);
    if (path.isEmpty()) return;
    if (m_controller) emit playbackRequested(path,2);
    else if (play(path)) showPage(m_tabs->currentIndex()>=3?m_tabs->currentIndex():2);
}
#ifndef DCTS_CUSTOMER_BUILD
void Window::setCameraAction(QAction *action) {
    if (!m_player || !action) return;
    // Only the main window supplies this action. Standalone playback stays isolated.
    auto sync=[this,action] {
        m_capture->setVisible(action->isVisible() && action->isEnabled());
        m_capture->setToolTip(action->text());
    };
    connect(action,&QAction::changed,this,sync);
    connect(m_capture,&QPushButton::clicked,action,[this,action] {
        m_player->pause(true);
        action->trigger();
    });
    sync();
}
bool Window::openSlam(const QString &manifest) {
    if (!m_slam || !m_player || !m_player->recording()) return false;
    m_tabs->setCurrentWidget(m_slam);
    return m_slam->load(manifest);
}
#endif
bool Window::play(const QString &path) {
    if (!m_player || processing()) return false;
    QString error;
    if (!m_player->open(path,error)) {
        m_result->setText(error); m_result->show(); return false;
    }
    m_folder->setText(QDir::toNativeSeparators(path));
    m_result->hide(); refresh();
    return true;
}
void Window::calibrate() {
    const auto &pose=m_session->pose();
    if (!m_session->imuFresh() || !pose.stationary || m_session->recorder().open()) return;
    if (!m_ahead) {
        m_ahead=pose.rawGravity;
        m_result->hide();
    } else {
        const auto rotation=solveMount(*m_ahead,pose.rawGravity);
        if (!rotation) m_result->setText(tr("The two poses must be stationary and 90° apart. Point the lens up and retry."));
        else if (!m_session->setCalibration(*rotation)) m_result->setText(tr("Cannot save the device calibration."));
        else {
            m_ahead.reset();
            m_result->setText(tr("Camera axes saved. Hold still again to initialise the pose."));
        }
        m_result->show();
    }
    refresh();
}
QString Window::sensorState() const {
    using Link=Session::Link;
    if (m_controller && m_controller->benefitSelected()) return tr("Select a single camera scheme to use the IMU.");
    if (m_player && m_player->ended()) return tr("Playback complete.");
    switch (m_session->link()) {
    case Link::Idle: return tr("Start shared imaging to receive the sensor streams.");
    case Link::Checking: return tr("Checking IMU support for this camera and mode…");
    case Link::Disabled: return tr("IMU is off. Enable it and restart imaging.");
    case Link::Unsupported: return tr("This mode or camera service does not provide IMU. RGB and ToF remain available.");
    case Link::Failed: return tr("IMU unavailable. Check the camera service or restart imaging with IMU off.");
    case Link::Starting: return tr("Waiting for IMU samples…");
    case Link::Receiving: break;
    }
    if (!m_session->imuFresh()) return tr("No recent IMU samples. Pose and levelling suspended.");
    const auto &pose=m_session->pose();
    if (pose.saturated) return tr("Sensor saturated. Hold still to recover.");
    if (!pose.boardNs) return tr("Waiting for valid IMU timestamps…");
    if (!pose.valid) return tr("Hold the device still for at least 0.4 seconds.");
    if (!m_session->info().calibrated)
        return m_player?tr("No camera calibration in this file. Displaying chip readings only."):
            tr("Use multi-position calibration to enable the level.");
    return pose.stationary?tr("Stationary · gravity reference available"):tr("Moving · relative yaw can drift");
}
void Window::retranslate() {
    m_reference->setAccessibleName(tr("Level and spatial measurement reference"));
    m_reference->setToolTip(tr("Set the level and point cloud reference. Calibration, RGB and measurements stay unchanged."));
    m_reference->setItemText(0,tr("Portrait · USB up"));
    m_reference->setItemText(1,tr("Landscape · USB left"));
    m_zero->setText(tr("Zero yaw"));
    m_faces->setText(tr("Multi-position calibration"));
    setWindowTitle(m_player?tr("IMU and RGB-D · Offline"):tr("IMU and RGB-D"));
    m_tabs->setTabText(0,tr("Orientation and level"));
    m_tabs->setTabText(1,tr("Spatial measurements"));
    if (AppEdition::Customer && m_controller) {
        refresh();
        return;
    }
#ifndef DCTS_CUSTOMER_BUILD
    translateCapturePage();
    if (m_review) m_tabs->setTabText(3,tr("Analysis lab"));
    if (m_slam) m_tabs->setTabText(4,tr("Visual-inertial SLAM"));
    m_request->setText(tr("Enable IMU on next start"));
    if (m_syncProfile) {
        m_syncProfile->setItemText(0,tr("Independent streams"));
        m_syncProfile->setItemText(1,tr("Sync · RGB 15 Hz"));
        m_syncProfile->setItemText(2,tr("Sync · RGB 30 Hz"));
        m_syncProfile->setToolTip(tr("Applies at the next start of native depth, Fusion640 or DEPTHOR. Sync requires a 66 ms ranging period and compatible camera firmware. DEPTHOR uses only paired RGB frames."));
    }
    if (m_demo) m_demo->setText(tr("Simulate"));
    if (m_player) m_capture->setText(tr("Back to camera"));
    m_open->setText(tr("Open recording…"));
    if (m_player) for (auto *b:{m_demo,m_open})
        b->setFixedWidth(std::max(80,b->fontMetrics().horizontalAdvance(b->text())+24));
    m_restart->setText(tr("Restart"));
    m_cancel->setText(tr("Cancel"));
    m_back->setText(tr("Previous ToF")); m_next->setText(tr("Next ToF"));
    refresh();
    // Language changes arrive after a resize can have laid out the former
    // button captions. Reflow the top row before the next paint.
    if (isVisible() && m_player) {
        layout()->invalidate();
        layout()->activate();
    }
#endif
}
void Window::refresh() {
    if (!isVisible() && !m_closing) return;
    if (AppEdition::Customer && m_controller) {
        m_state->setText(sensorState());
        if (m_tabs->currentIndex()==0) refreshLevel();
        else m_spatial->refresh();
        return;
    }
#ifndef DCTS_CUSTOMER_BUILD
    const auto &rec=m_session->recorder();
    const bool locked=rec.open() || m_startTimeout.isActive(), replay=m_session->source()==Session::Source::Playback;
    const bool fresh=m_session->imuFresh();
    const auto &pose=m_session->pose();
    if (m_serial!=m_session->captureSerial()) { m_ahead.reset(); m_serial=m_session->captureSerial(); }
    if (m_player) {
        m_seekBar->setVisible(replay);
        m_seekBar->setEnabled(!m_player->seeking());
        if (replay && !m_timeline->isSliderDown())
            m_timeline->setValue(qRound(double(m_player->positionNs())/std::max(qint64(1),m_player->durationNs())*m_timeline->maximum()));
        const bool idle=!replay && !m_player->positionNs() && m_player->paused();
        const bool synthetic=m_session->info().simulated;
        QString source=replay?(synthetic?tr("Simulated file"):tr("Camera file")):
                       idle?tr("Offline · open a recording"):tr("Simulation · no camera");
        if (!idle) source+="   "+clockText(m_player->positionNs());
        if (replay) source+=" / "+clockText(m_player->durationNs());
        m_source->setText(source);
        auto palette=m_source->palette();
        palette.setColor(QPalette::WindowText,synthetic && !idle?QColor("#a34c06"):QColor("#12577a"));
        m_source->setPalette(palette);
        m_pause->setVisible(!idle); m_restart->setVisible(!idle);
        m_pause->setText(m_player->ended()?tr("Replay"):m_player->paused()?tr("Play"):tr("Pause"));
        m_restart->setEnabled(!locked); m_pause->setEnabled(!locked && !m_player->seeking());
        m_demo->setEnabled(!locked && !processing()); m_open->setEnabled(!locked && !processing());
    } else {
        auto *sdk=m_controller->depthSdk();
        const bool stopped=m_controller->userStopped();
        const bool canStart=!m_controller->benefitSelected() && !m_controller->tuner()->shutdownPending()
            && !m_controller->busy() && sdk->available() && qEnvironmentVariable("RV_TEST_OFFLINE_ONLY")!="1";
        const auto status=sdk->captureStatusText().trimmed();
        m_source->setText(rec.writing()?tr("Recording camera · %1").arg(clockText(rec.elapsedNs())):
                          m_startTimeout.isActive()?tr("Checking new frames…"):locked?tr("Saving camera recording…"):
                          status.isEmpty()?tr("Live camera"):tr("Live camera · %1").arg(status));
        m_open->setEnabled(!locked);
        m_capture->setText(stopped?tr("Start imaging"):tr("Stop imaging"));
        m_capture->setEnabled(!locked && (stopped?canStart:!sdk->stopping() && !m_controller->benefitSelected()));
        m_request->setEnabled(!locked && sdk->motionToolsAvailable() && !sdk->busy());
        m_request->setChecked(sdk->motionRequested());
        m_syncProfile->setEnabled(m_request->isEnabled() && sdk->motionRequested());
        m_syncProfile->setCurrentIndex(m_syncProfile->findData(sdk->requestedSyncHz()));
    }
    QString state=m_player && m_player->seeking()?tr("Rebuilding the pose at this time…"):sensorState();
    if (m_ahead && fresh) state=tr("Point the lens straight up and hold still, then capture the second pose.");
    if (m_controller && fresh && pose.boardNs && !pose.stationary && !pose.saturated
        && !m_session->info().correction && std::abs(pose.acceleration.length()-9.80665f)>=.30f)
        state=tr("If the camera is still, use multi-position calibration to correct the IMU offset.");
    if (m_controller && m_tabs->currentIndex()==2 && m_session->tripleReady() && !m_ahead) {
        if (rec.writing()) state=tr("Recording live sensor data. Press Stop recording to save and review.");
        else if (!locked) state=tr("Check the scene before recording. All three streams come from this camera.");
    }
    const auto syncHz=m_controller?m_controller->depthSdk()->activeSyncHz():m_session->info().syncRgbHz;
    if (syncHz) {
        const auto &group=m_session->depth().sync;
        state+=group.isEmpty()?tr(" · Waiting for sync lock…"):
            tr(" · Sync %1 Hz · span %2 ms · bound %3 ms · warning %4").arg(syncHz)
                .arg(group["span_ns"].toDouble()/1.e6,0,'f',2).arg(group["bound_ns"].toDouble()/1.e6,0,'f',2)
                .arg(group["warning"].toInteger());
    }
    if (m_controller && m_controller->depthSdk()->syncUnavailable())
        state+=tr(" · Sync unavailable. Using independent streams.");
    if (m_controller && m_controller->hostHdAssist() && !m_controller->fusion640Selected()
        && m_controller->depthSdk()->requestedSyncHz())
        state+=tr(" · Host-assisted depth uses independent streams.");
    if (replay && m_session->info().gaps) state+=tr(" · The recording has gaps.");
    if (m_player && !replay) state=parentWidget()?tr("Preview only. Use the camera panel in the main window to record a real scene."):
        tr("Offline playback only. Start START_RELEASE.cmd and choose Record camera in the camera panel to capture live data.");
    else if (m_player && m_session->info().simulated) state=tr("Simulated RGB, ToF and IMU. The trajectory does not represent your movements.");
    if (replay && m_player && m_player->recording() && m_player->recording()->invalidImuTimes())
        state+=tr(" · %1 invalid IMU timestamps in file").arg(m_player->recording()->invalidImuTimes());
    m_state->setText(state);
    m_calibrate->setEnabled(!locked && fresh && pose.stationary);
    m_calibrate->setText(m_ahead?tr("2 · Lens up"):tr("1 · Landscape"));
    m_cancel->setVisible(m_ahead.has_value());
    if (m_tabs->currentIndex()==0) refreshLevel();
    else if (m_tabs->currentIndex()==1) m_spatial->refresh();
    else if (m_tabs->currentIndex()==3 && m_review) m_review->refresh();
    else if (m_tabs->currentIndex()==4 && m_slam) m_slam->refresh();
    refreshCapturePage();
    const QString counts=tr("RGB %1 · ToF %2 · IMU %3").arg(rec.count(Stream::Rgb)).arg(rec.count(Stream::Tof)).arg(rec.count(Stream::Imu));
    QString stats=tr("%1 Hz · missing %2 · invalid times %3 · pose resets %4").arg(fresh?QString::number(m_session->rate(),'f',1):"—")
        .arg(m_session->missingSamples()).arg(m_session->attitude().invalidTimes()).arg(m_session->attitude().resets());
    if (rec.open()) stats=tr("Recording %1 · %2").arg(clockText(rec.elapsedNs()),counts);
    else if (m_controller && m_tabs->currentIndex()==2) stats=tr("Since camera start · %1").arg(stats);
    else if (m_player && !replay && m_player->paused() && !m_player->positionNs()) stats.clear();
    m_stats->setText(stats);
#endif
}

void Window::refreshLevel() {
    const bool fresh=m_session->imuFresh(),locked=m_session->recorder().open();
    const auto &info=m_session->info();
    const auto &pose=m_session->pose();
    m_zero->setEnabled(!locked && info.calibrated && fresh && pose.valid && std::abs(pose.pitch())<88);
    m_faces->setEnabled(!locked && fresh && m_controller && m_controller->depthSdk()->motionToolsAvailable());
    m_hint->setText(m_ahead?tr("Keep the camera still before saving."):
        info.correction?tr("%1 positions · IMU correction active").arg(info.correction->positions):
        !info.calibrated && m_controller?tr("Calibration required"):tr("Yaw is relative."));
    m_instrument->present(fresh?pose:Pose{},info.calibrated,LevelReference(m_reference->currentData().toInt()));
    m_axes->setText(fresh && pose.boardNs?tr("%1 · specific force %2 m/s² · angular rate %3 rad/s")
        .arg(info.calibrated?tr("Camera"):tr("Chip"),triple(pose.acceleration),triple(pose.angularRate)):
        tr("Waiting for valid measurements."));
}
} // namespace Motion
