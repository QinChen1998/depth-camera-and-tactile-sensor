#include "MotionWindow.h"
#include "MotionInstrument.h"
#ifndef DCTS_CUSTOMER_BUILD
#include "MotionReview.h"
#include "MotionSlam.h"
#endif
#include "MotionSpatialView.h"
#include "../DepthSdkClient.h"
#include "../RvSessionController.h"
#include "../RvTunerController.h"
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
QString clockText(qint64 ns) {
    const qint64 t=ns/100000000;
    return QString("%1:%2.%3").arg(t/600,2,10,QChar('0')).arg(t/10%60,2,10,QChar('0')).arg(t%10);
}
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
    auto *controls=new QHBoxLayout;
    m_source=label(this,false); m_source->setObjectName("motionSource");
    auto font=m_source->font(); font.setWeight(QFont::DemiBold); m_source->setFont(font);
    controls->addWidget(m_source,1);
    m_request=new QCheckBox(this); m_request->setObjectName("motionRequested");
    m_capture=button("motionCapture",this); m_pause=button("motionPause",this);
    m_restart=button("motionRestart",this); m_demo=button("motionDemo",this); m_open=button("motionOpen",this);
    if (controller) {
        auto *options=new QHBoxLayout;
        m_syncProfile=new QComboBox(this);
        m_syncProfile->setObjectName("motionSyncProfile");
        for (int hz:{0,15,30}) m_syncProfile->addItem(QString(),hz);
        options->addWidget(m_request);
        options->addWidget(m_syncProfile,1);
        controls->addLayout(options);
    }
    for (auto *b:{m_capture,m_pause,m_restart,m_demo,m_open}) controls->addWidget(b);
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
    m_state=label(this); m_state->setObjectName("motionState"); layout->addWidget(m_state);
    m_tabs=new QTabWidget(this); m_tabs->setObjectName("motionTabs"); layout->addWidget(m_tabs,1);
    auto *panel=new QWidget;
    auto *orientation=new QVBoxLayout(panel);
    m_instrument=new Instrument(panel); orientation->addWidget(m_instrument,1);
    m_axes=label(panel); m_axes->setObjectName("motionAxes"); orientation->addWidget(m_axes);
    auto *tools=new QHBoxLayout;
    m_zero=button("motionZero",panel); m_calibrate=button("motionCalibrate",panel); m_cancel=button("motionCancel",panel);
    m_hint=label(panel); tools->addWidget(m_hint,1);
    for (auto *b:{m_zero,m_calibrate,m_cancel}) tools->addWidget(b);
    orientation->addLayout(tools);
    m_tabs->addTab(panel,QString());
    m_spatial=new SpatialView(m_session,m_tabs);
    m_tabs->addTab(m_spatial,QString());
    auto *files=new QWidget;
    auto *recording=new QVBoxLayout(files);
    recording->setContentsMargins(24,20,24,20); recording->setSpacing(14);
    m_recordHint=label(files); m_recordHint->setFont(font);
    m_lossless=new QCheckBox(files); m_lossless->setObjectName("motionLossless");
    m_storage=label(files); m_counts=label(files); m_counts->setFont(font);
    m_folder=new QLineEdit(files); m_folder->setReadOnly(true); m_folder->setObjectName("motionPath");
    recording->addWidget(m_recordHint); recording->addWidget(m_lossless);
    recording->addWidget(m_storage); recording->addWidget(m_folder);
    recording->addWidget(m_counts); recording->addStretch();
    m_tabs->addTab(files,QString());
    m_result=label(this); m_result->setObjectName("motionResult"); m_result->hide();
    layout->addWidget(m_result);
    auto *bottom=new QHBoxLayout;
    m_stats=label(this); m_stats->setObjectName("motionStats");
    m_record=button("motionRecord",this); bottom->addWidget(m_stats,1); bottom->addWidget(m_record);
    layout->addLayout(bottom);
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
#ifndef DCTS_CUSTOMER_BUILD
        m_review=new Review(m_player,m_tabs,m_contacts ? m_contacts() : nullptr);
        m_tabs->addTab(m_review,QString());
        m_slam=new SlamPanel(m_player,m_tabs);
        m_tabs->addTab(m_slam,QString());
#endif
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
        m_player->demo();
    }
    m_calibrate->setVisible(controller!=nullptr);
    connect(m_tabs,&QTabWidget::currentChanged,this,&Window::refresh);
    connect(m_demo,&QPushButton::clicked,this,[this]{openOffline({});});
    connect(m_open,&QPushButton::clicked,this,[this]{
        auto file=QFileDialog::getOpenFileName(this,tr("Open three-stream recording"),{},tr("Recording (session.json)"));
        if (!file.isEmpty()) openOffline(file);
    });
    connect(m_record,&QPushButton::clicked,this,&Window::toggleRecording);
    connect(m_lossless,&QCheckBox::toggled,this,&Window::refresh);
    connect(m_zero,&QPushButton::clicked,m_session,&Session::zeroHeading);
    connect(m_calibrate,&QPushButton::clicked,this,&Window::calibrate);
    connect(m_cancel,&QPushButton::clicked,this,[this]{m_ahead.reset(); refresh();});
    connect(m_session,&Session::updated,this,&Window::refresh);
    connect(m_session,&Session::recordingFinished,this,[this](const QString &path,const QString &error){
        m_result->setText(error.isEmpty()?tr("Recording saved in %1").arg(QDir::toNativeSeparators(path)):
                                          tr("Recording incomplete. %1").arg(error));
        m_result->show();
        if (m_closing) QTimer::singleShot(0,this,&QWidget::close);
        refresh();
    });
    retranslate();
}
void Window::showPage(int page) {
    m_tabs->setCurrentIndex(page); show(); raise(); activateWindow(); refresh();
}
void Window::detachCamera() {
    if (!m_controller) return;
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
void Window::openOffline(const QString &path) {
    Window *window=this;
    if (!m_player) {
        if (!m_offline) {
            m_offline=new Window(nullptr,this,m_contacts);
            m_offline->setAttribute(Qt::WA_DeleteOnClose);
        }
        window=m_offline;
        window->showPage(0);
    }
    if (!path.isEmpty()) window->play(path);
    else if (!window->session()->recorder().open()) {
        window->m_result->hide(); window->m_folder->clear(); window->player()->demo();
    }
}
#ifndef DCTS_CUSTOMER_BUILD
bool Window::openSlam(const QString &manifest) {
    if (!m_slam || !m_player || !m_player->recording()) return false;
    m_tabs->setCurrentWidget(m_slam);
    return m_slam->load(manifest);
}
#endif
bool Window::play(const QString &path) {
    if (!m_player) return false;
    QString error;
    if (!m_player->open(path,error)) {
        m_result->setText(error); m_result->show(); return false;
    }
    m_folder->setText(QDir::toNativeSeparators(path));
    m_result->hide(); refresh();
    return true;
}
void Window::toggleRecording() {
    if (m_session->recorder().open()) { m_session->stopRecording(); refresh(); return; }
    // Keep the SDK owner thread's timers running while choosing a destination.
    const auto serial=m_session->captureSerial();
    const auto folder=QFileDialog::getExistingDirectory(this,tr("Choose the parent folder for a new recording"),
        {},QFileDialog::ShowDirsOnly|QFileDialog::DontUseNativeDialog);
    if (folder.isEmpty() || serial!=m_session->captureSerial()
        || (m_controller && !m_controller->depthSdk()->motionToolsAvailable())) return;
    QString error;
    if (m_session->startRecording(folder,m_lossless->isChecked(),error)) {
        m_folder->setText(QDir::toNativeSeparators(m_session->recorder().directory()));
        m_result->hide();
    } else { m_result->setText(error); m_result->show(); }
    refresh();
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
            tr("Hold the camera upright with the lens horizontal, then capture the first pose.");
    return pose.stationary?tr("Stationary · gravity reference available"):tr("Moving · relative yaw can drift");
}
void Window::retranslate() {
    setWindowTitle(m_player?tr("IMU and RGB-D · Offline"):tr("IMU and RGB-D"));
    m_tabs->setTabText(0,tr("Orientation and level"));
    m_tabs->setTabText(1,tr("Spatial measurements"));
    m_tabs->setTabText(2,tr("Three-stream recording"));
    if (m_review) m_tabs->setTabText(3,tr("Analysis lab"));
#ifndef DCTS_CUSTOMER_BUILD
    if (m_slam) m_tabs->setTabText(4,tr("Visual-inertial SLAM"));
#endif
    m_request->setText(tr("Enable IMU on next start"));
    if (m_syncProfile) {
        m_syncProfile->setItemText(0,tr("Independent streams"));
        m_syncProfile->setItemText(1,tr("Sync · RGB 15 Hz"));
        m_syncProfile->setItemText(2,tr("Sync · RGB 30 Hz"));
        m_syncProfile->setToolTip(tr("Applies at the next start of native depth. Sync requires a 66 ms ranging period and compatible camera firmware."));
    }
    m_demo->setText(tr("Offline demo")); m_open->setText(tr("Open recording…"));
    if (m_player) for (auto *b:{m_demo,m_open})
        b->setFixedWidth(std::max(80,b->fontMetrics().horizontalAdvance(b->text())+24));
    m_zero->setText(tr("Zero yaw")); m_restart->setText(tr("Restart"));
    m_cancel->setText(tr("Cancel"));
    m_back->setText(tr("Previous ToF")); m_next->setText(tr("Next ToF"));
    m_recordHint->setText(tr("Each recording has a new folder. It contains RGB frames, native ToF range, SNR, validity, XYZ and raw six-axis samples. Open session.json for offline replay."));
    m_lossless->setText(tr("Store RGB8 without compression"));
    m_folder->setPlaceholderText(tr("The recording folder will appear here."));
    refresh();
    // Language changes arrive after a resize can have laid out the former
    // button captions. Reflow the top row before the next paint.
    if (isVisible() && m_player) {
        layout()->invalidate();
        layout()->activate();
    }
}
void Window::refresh() {
    if (!isVisible() && !m_closing) return;
    const auto &rec=m_session->recorder();
    const bool locked=rec.open(), replay=m_session->source()==Session::Source::Playback;
    const bool fresh=m_session->imuFresh();
    const auto &pose=m_session->pose();
    if (m_serial!=m_session->captureSerial()) { m_ahead.reset(); m_serial=m_session->captureSerial(); }
    if (m_player) {
        m_seekBar->setVisible(replay);
        m_seekBar->setEnabled(!m_player->seeking());
        if (replay && !m_timeline->isSliderDown())
            m_timeline->setValue(qRound(double(m_player->positionNs())/std::max(qint64(1),m_player->durationNs())*m_timeline->maximum()));
        QString source=replay?(m_session->info().simulated?tr("Simulated replay"):tr("File replay")):tr("Offline simulation");
        source+="   "+clockText(m_player->positionNs());
        if (replay) source+=" / "+clockText(m_player->durationNs());
        m_source->setText(source);
        m_pause->setText(m_player->ended()?tr("Replay"):m_player->paused()?tr("Play"):tr("Pause"));
        m_restart->setEnabled(!locked); m_pause->setEnabled(!locked && !m_player->seeking());
        m_demo->setEnabled(!locked); m_open->setEnabled(!locked);
    } else {
        auto *sdk=m_controller->depthSdk();
        const bool stopped=m_controller->userStopped();
        const bool canStart=!m_controller->benefitSelected() && !m_controller->tuner()->shutdownPending()
            && !m_controller->busy() && sdk->available() && qEnvironmentVariable("RV_TEST_OFFLINE_ONLY")!="1";
        m_source->setText(tr("Shared camera · %1").arg(sdk->captureStatusText()));
        m_capture->setText(stopped?tr("Start imaging"):tr("Stop imaging"));
        m_capture->setEnabled(stopped?canStart:!sdk->stopping() && !m_controller->benefitSelected());
        m_request->setEnabled(sdk->motionToolsAvailable() && !sdk->busy());
        m_request->setChecked(sdk->motionRequested());
        m_syncProfile->setEnabled(m_request->isEnabled() && sdk->motionRequested());
        m_syncProfile->setCurrentIndex(m_syncProfile->findData(sdk->requestedSyncHz()));
    }
    const bool calibrated=m_session->info().calibrated;
    QString state=m_player && m_player->seeking()?tr("Rebuilding the pose at this time…"):sensorState();
    if (m_ahead) state=tr("Point the lens straight up and hold still, then capture the second pose.");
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
    if (m_controller && m_controller->hostHdAssist() && m_controller->depthSdk()->requestedSyncHz())
        state+=tr(" · Host-assisted depth uses independent streams.");
    if (replay && m_session->info().gaps) state+=tr(" · The recording has gaps.");
    m_state->setText(state);
    m_zero->setEnabled(!locked && calibrated && fresh && pose.valid && std::abs(pose.pitch())<88);
    m_calibrate->setEnabled(!locked && fresh && pose.stationary);
    m_calibrate->setText(m_ahead?tr("2 · Lens up"):tr("1 · Lens level"));
    m_cancel->setVisible(m_ahead.has_value());
    m_hint->setText(m_ahead?tr("Keep the camera still before saving."):
        m_controller?tr("For calibration, start upright with a horizontal lens. The second pose points up."):
                     tr("Six axes · yaw is relative. No compass reference."));
    if (m_tabs->currentIndex()==0) {
        m_instrument->present(fresh?pose:Pose{},calibrated);
        m_axes->setText(fresh && pose.boardNs?tr("%1 · specific force %2 m/s² · angular rate %3 rad/s")
            .arg(calibrated?tr("Camera"):tr("Chip"),triple(pose.acceleration),triple(pose.angularRate)):
            tr("Waiting for valid measurements."));
    } else if (m_tabs->currentIndex()==1) m_spatial->refresh();
#ifndef DCTS_CUSTOMER_BUILD
    else if (m_tabs->currentIndex()==3 && m_review) m_review->refresh();
    else if (m_tabs->currentIndex()==4 && m_slam) m_slam->refresh();
#endif
    m_lossless->setEnabled(!locked && !replay);
    m_storage->setText((syncHz?tr("SYN1 uses board timestamps. Only explicitly paired RGB frames share a ToF frame and IMU sample."):
        tr("RGB timestamps are host decode times. ToF and IMU use board time. Streams are recorded independently."))+
        (replay?QString():m_lossless->isChecked()?tr(" RGB8 needs about 269 MB/s at 2304 × 1296 and 30 fps."):
             tr(" JPEG quality 95 saves space. ToF and IMU are lossless.")));
    const QString counts=tr("RGB %1 · ToF %2 · IMU %3").arg(rec.count(Stream::Rgb)).arg(rec.count(Stream::Tof)).arg(rec.count(Stream::Imu));
    m_counts->setText(locked || (!replay && rec.finished())?counts:
        tr("Received · RGB #%1 · ToF #%2 · IMU %3").arg(m_session->video().sequence).arg(m_session->depth().sequence).arg(m_session->samplesReceived()));
    m_record->setEnabled(rec.writing() || (!locked && m_session->tripleReady() && !m_ahead
        && (!m_player || !m_player->paused())));
    m_record->setText(locked?(rec.writing()?tr("Stop recording"):tr("Finishing…")):tr("Record RGB + ToF + IMU…"));
    m_record->setToolTip(tr("Requires all three streams from the same capture."));
    m_stats->setText(locked?tr("Recording %1 · %2").arg(clockText(rec.elapsedNs()),counts):
        tr("%1 Hz · missing %2 · invalid times %3 · pose resets %4").arg(fresh?QString::number(m_session->rate(),'f',1):"—")
            .arg(m_session->missingSamples()).arg(m_session->attitude().invalidTimes()).arg(m_session->attitude().resets()));
}
} // namespace Motion
