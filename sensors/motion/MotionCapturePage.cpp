#include "MotionWindow.h"
#include "../DepthSdkClient.h"
#include "../RvSessionController.h"
#include <QCheckBox>
#include <QDir>
#include <QFileDialog>
#include <QGridLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QSettings>
#include <QStyle>
#include <QTabWidget>
#include <QVBoxLayout>
#include <cstring>

namespace Motion {
namespace {
constexpr auto FolderKey="motion/recordingParent";
QLabel *caption(QWidget *parent,const char *name,bool wrap=false) {
    auto *out=new QLabel(parent);
    out->setObjectName(name);
    out->setTextFormat(Qt::PlainText);
    out->setWordWrap(wrap);
    out->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    return out;
}

QString resolution(const QSize &size) {
    return QStringLiteral("%1 × %2").arg(size.width()).arg(size.height());
}
}

// Draw the actual full RGB packet, without using the spatial overlay or any
// cached camera-dock fallback. Releasing a stale packet also clears the view.
class CapturePreview final : public QWidget {
public:
    explicit CapturePreview(QWidget *parent):QWidget(parent) {
        setObjectName("motionCapturePreview");
        setMinimumSize(180,115);
        setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Expanding);
    }
    void present(const QImage &frame,const QString &badge,const QString &empty,QColor color) {
        if (m_frame.cacheKey()==frame.cacheKey() && m_badge==badge && m_empty==empty && m_color==color) return;
        if (m_frame.isNull()!=frame.isNull()) setProperty("hasFrame",!frame.isNull());
        m_frame=frame; m_badge=badge; m_empty=empty; m_color=color;
        update();
    }
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.fillRect(rect(),QColor("#101c2b"));
        if (!m_frame.isNull()) {
            QRect box(QPoint(),m_frame.size().scaled(size(),Qt::KeepAspectRatio));
            box.moveCenter(rect().center());
            p.drawImage(box,m_frame);
        } else {
            p.setPen(QColor("#d9e6f1"));
            p.drawText(rect().adjusted(18,26,-18,-10),Qt::AlignCenter|Qt::TextWordWrap,m_empty);
        }
        auto f=font(); f.setWeight(QFont::DemiBold); p.setFont(f);
        const QRect badge(12,12,p.fontMetrics().horizontalAdvance(m_badge)+24,p.fontMetrics().height()+12);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(m_color);
        p.drawRoundedRect(badge,6,6);
        p.setPen(Qt::white);
        p.drawText(badge,Qt::AlignCenter,m_badge);
    }
private:
    QImage m_frame;
    QString m_badge,m_empty;
    QColor m_color;
};

// The SDK can deliver a full mask even when many distances are zero.
// Show native range coverage without applying any RGB extrinsics or interpolation.
class DepthCoverage final : public QWidget {
public:
    explicit DepthCoverage(QWidget *parent):QWidget(parent) {
        setObjectName("motionDepthCoverage");
        setSizePolicy(QSizePolicy::Expanding,QSizePolicy::Ignored);
    }
    int present(const Packet *packet) {
        if (!packet) {
            if (!m_grid.isNull()) { m_grid={}; update(); }
            return 0;
        }
        const int n=packet->grid.width()*packet->grid.height();
        if (n<=0 || packet->mask.size()!=n || packet->radial.size()!=n*4) {
            return present(nullptr);
        }
        if (m_grid.size()!=packet->grid) m_grid=QImage(packet->grid,QImage::Format_RGB32);
        int count=0;
        for (int y=0;y<m_grid.height();++y) {
            auto *row=reinterpret_cast<QRgb *>(m_grid.scanLine(y));
            for (int x=0;x<m_grid.width();++x) {
                const int i=y*m_grid.width()+x;
                float distance;
                std::memcpy(&distance,packet->radial.constData()+4*i,4);
                const bool measured=packet->mask.at(i)==1 && distance>0 && distance<=16.384f;
                row[x]=measured?qRgb(41,205,178):qRgb(29,48,65);
                count+=measured;
            }
        }
        update();
        return count;
    }
protected:
    void paintEvent(QPaintEvent *) override {
        if (m_grid.isNull() || height()<24) return;
        QRect box(QPoint(),m_grid.size().scaled(size(),Qt::KeepAspectRatio));
        box.moveCenter(rect().center());
        QPainter(this).drawImage(box,m_grid);
    }
private:
    QImage m_grid;
};

QWidget *Window::createCapturePage() {
    auto *page=new QWidget;
    page->setObjectName("motionCapturePage");
    auto *box=new QVBoxLayout(page);
    box->setContentsMargins(12,12,12,12);
    box->setSpacing(10);
    auto *body=new QHBoxLayout;
    body->setSpacing(14);
    m_preview=new CapturePreview(page);
    body->addWidget(m_preview,1);
    auto *panel=new QWidget(page);
    panel->setFixedWidth(237);
    auto *side=new QVBoxLayout(panel);
    side->setContentsMargins(0,4,0,4);
    side->setSpacing(10);
    m_recordHint=caption(panel,"motionReadiness",true);
    auto emphasis=m_recordHint->font();
    emphasis.setWeight(QFont::DemiBold);
    emphasis.setPointSizeF(11.5);
    m_recordHint->setFont(emphasis);
    side->addWidget(m_recordHint);
    auto *lines=new QGridLayout;
    auto addStream=[&](const char *name,const QString &title) {
        const int row=lines->rowCount();
        auto *key=new QLabel(title,panel);
        key->setStyleSheet("color:#627183;font-weight:600");
        lines->addWidget(key,row,0);
        auto *value=caption(panel,name);
        value->setAlignment(Qt::AlignVCenter|Qt::AlignRight);
        lines->addWidget(value,row,1);
        return value;
    };
    lines->setColumnStretch(1,1);
    lines->setVerticalSpacing(11);
    m_rgbStatus=addStream("motionRgbStatus","RGB");
    m_tofStatus=addStream("motionTofStatus","ToF");
    m_imuStatus=addStream("motionImuStatus","IMU");
    side->addLayout(lines);
    m_counts=caption(panel,"motionCounts",true);
    m_counts->setStyleSheet("color:#526880");
    side->addWidget(m_counts);
    m_coverageCount=caption(panel,"motionDepthCount",true);
    m_coverage=new DepthCoverage(panel);
    side->addWidget(m_coverageCount);
    side->addWidget(m_coverage,1);
    m_lossless=new QCheckBox(panel);
    m_lossless->setObjectName("motionLossless");
    m_lossless->setVisible(m_controller!=nullptr);
    m_storage=caption(panel,"motionStorage",true);
    m_storage->setStyleSheet("color:#526880");
    side->addWidget(m_lossless);
    side->addWidget(m_storage);
    body->addWidget(panel);
    box->addLayout(body,1);
    auto *row=new QHBoxLayout;
    m_destination=new QLabel(page);
    m_folder=new QLineEdit(page);
    m_folder->setReadOnly(true);
    m_folder->setObjectName("motionPath");
    m_browse=new QPushButton(page);
    m_browse->setObjectName("motionBrowse");
    m_browse->setVisible(m_controller!=nullptr);
    row->addWidget(m_destination); row->addWidget(m_folder,1); row->addWidget(m_browse);
    box->addLayout(row);
    m_target=QSettings().value(FolderKey).toString();
    if (m_controller) {
        m_folder->setText(QDir::toNativeSeparators(m_target));
        connect(m_browse,&QPushButton::clicked,this,&Window::chooseDestination);
        m_startTimeout.setSingleShot(true);
        connect(&m_startTimeout,&QTimer::timeout,this,[this]{
            m_result->setText(tr("Recording did not start. Check the three streams and retry."));
            m_result->show();
            refresh();
        });
        connect(m_session,&Session::updated,this,&Window::tryStartRecording);
    }
    return page;
}

void Window::translateCapturePage() {
    m_tabs->setTabText(2,m_controller?tr("Record camera"):tr("Recording preview"));
    m_lossless->setText(tr("Uncompressed RGB8"));
    const auto key=tr("Native ToF grid · green cells have a non-zero range. SLAM applies additional quality and projection checks.");
    m_coverage->setToolTip(key); m_coverageCount->setToolTip(key);
    m_destination->setText(m_controller?tr("Save in"):tr("Recording"));
    m_browse->setText(tr("Change folder…"));
    m_folder->setPlaceholderText(m_controller?tr("Choose a folder before the first recording"):tr("Open a session.json to play a recording"));
    m_replay->setText(tr("Play recording"));
    m_analyse->setText(tr("Offline analysis"));
    m_trajectory->setText(tr("SLAM trajectory"));
}

bool Window::cameraReady() const {
    return m_controller && m_session->source()==Session::Source::Camera && !m_session->info().simulated
        && m_controller->depthSdk()->motionToolsAvailable() && m_session->tripleReady()
        && !m_controller->userStopped() && !m_controller->depthSdk()->recovering()
        && !m_ahead && !m_closing && !m_session->recorder().open();
}

void Window::chooseDestination() {
    if (!m_controller || m_session->recorder().open()) return;
    // Native modal dialogs can starve the SDK's owner-thread timers on Windows.
    const auto folder=QFileDialog::getExistingDirectory(this,tr("Choose the parent folder for a new recording"),
        m_target,QFileDialog::ShowDirsOnly|QFileDialog::DontUseNativeDialog);
    if (folder.isEmpty()) return;
    m_target=folder;
    m_showSavedPath=false;
    QSettings().setValue(FolderKey,folder);
    m_folder->setText(QDir::toNativeSeparators(folder));
    refresh();
}

void Window::toggleRecording() {
    if (!m_controller || m_session->source()!=Session::Source::Camera || m_session->info().simulated) return;
    if (m_session->recorder().open()) { m_session->stopRecording(); refresh(); return; }
    if (m_startTimeout.isActive()) { m_startTimeout.stop(); refresh(); return; }
    if (m_tabs->currentIndex()!=2) {showPage(2); return;}
    const auto serial=m_session->captureSerial();
    if (m_target.isEmpty()) chooseDestination();
    if (m_target.isEmpty()) return;
    if (serial!=m_session->captureSerial() || !isVisible() || !m_controller->depthSdk()->motionToolsAvailable()) {
        m_result->setText(tr("The camera stream changed. Check the live preview and start again."));
        m_result->show();
        return;
    }
    // A folder picker or a slow paint may have aged the displayed frames.
    // Accept only a fresh set from exactly the same live capture after the click.
    m_waitSerial=serial;
    m_waitRgb=m_session->video().sequence;
    m_waitTof=m_session->depth().sequence;
    m_waitSamples=m_session->samplesReceived();
    m_completed.clear();
    m_showSavedPath=false;
    m_result->clear(); m_result->setToolTip({}); m_result->hide();
    m_startTimeout.start(3000);
    refresh();
}

void Window::tryStartRecording() {
    if (!m_startTimeout.isActive()) return;
    QString error;
    if (m_waitSerial!=m_session->captureSerial() || !isVisible() || !m_controller->depthSdk()->motionToolsAvailable()
        || m_controller->depthSdk()->recovering() || m_controller->userStopped()) {
        error=tr("The camera stream changed. Check the live preview and start again.");
    } else {
        if (!cameraReady() || m_session->video().sequence<=m_waitRgb || m_session->depth().sequence<=m_waitTof
            || m_session->samplesReceived()<=m_waitSamples) return;
        m_session->startRecording(m_target,m_lossless->isChecked(),error);
    }
    m_startTimeout.stop();
    if (!error.isEmpty()) { m_result->setText(error); m_result->show(); }
    refresh();
}

void Window::recordingEnded(const QString &path,const QString &error) {
    if (!m_controller) return;
    m_completed.clear();
    // Only link an actual camera manifest after the writer drained and committed
    // all streams. An interrupted attempt must never reopen an older take.
    QFile file(QDir(path).filePath("session.json"));
    QJsonObject meta;
    if (error.isEmpty() && file.open(QIODevice::ReadOnly) && file.size()<=1024*1024)
        meta=QJsonDocument::fromJson(file.readAll()).object();
    if (meta["simulated"].isBool() && !meta["simulated"].toBool()
        && (meta["status"]=="complete" || meta["status"]=="gaps")
        && meta["rgb_count"].toInteger()>0 && meta["tof_count"].toInteger()>0 && meta["imu_count"].toInteger()>0) {
        m_completed=file.fileName();
        m_showSavedPath=true;
        const auto summary=tr("Saved · %1 s · RGB %2 · ToF %3 · IMU %4")
            .arg(meta["elapsed_ns"].toDouble()/1.e9,0,'f',1).arg(meta["rgb_count"].toInteger())
            .arg(meta["tof_count"].toInteger()).arg(meta["imu_count"].toInteger());
        const auto invalid=meta["imu_invalid_times"].toInteger();
        m_result->setText(summary+(meta["status"]=="gaps"?tr(" · The recording has gaps."):QString())
            +(invalid?tr(" · %1 invalid IMU timestamps in file").arg(invalid):QString()));
        m_result->setToolTip(QDir::toNativeSeparators(m_completed));
    } else {
        m_result->setText(tr("Recording incomplete. %1").arg(error.isEmpty()?tr("No complete camera recording was found."):error));
        m_result->setToolTip(QDir::toNativeSeparators(path));
    }
    m_result->show();
    if (m_closing) QTimer::singleShot(0,this,&QWidget::close);
    refresh();
}

void Window::refreshCapturePage() {
    const auto &rec=m_session->recorder();
    const bool live=m_controller!=nullptr, locked=rec.open(), writing=rec.writing();
    const bool file=m_player && m_player->recording();
    const bool idle=m_player && !file && !m_player->positionNs() && m_player->paused();
    const bool simulated=m_session->info().simulated;
    const bool ready=cameraReady();
    const bool waiting=m_startTimeout.isActive();
    const bool saved=live && !locked && !waiting && !m_completed.isEmpty();
    const bool preview=m_tabs->currentIndex()==2;
    m_record->setEnabled(live && (waiting || writing || ready || (!preview && !locked && !m_ahead)));
    m_record->setText(waiting?tr("Cancel start"):locked?(writing?tr("Stop recording"):tr("Finishing…")):
                      !preview?tr("Go to recording"):m_target.isEmpty()?tr("Choose folder and record…"):saved?tr("Record another take"):tr("Start recording"));
    if (m_record->property("recording").toBool()!=writing) {
        m_record->setProperty("recording",writing);
        m_record->style()->unpolish(m_record);
        m_record->style()->polish(m_record);
    }
    m_record->setToolTip(tr("Records RGB, ToF and IMU from the live camera only."));
    m_browse->setToolTip(QDir::toNativeSeparators(m_target));
    m_lossless->setEnabled(live && !locked && !waiting);
    m_browse->setEnabled(live && !locked && !waiting);
    m_replay->setVisible(saved);
    m_analyse->setVisible(saved || (file && preview));
    m_trajectory->setVisible(saved || (file && preview));
    if (!preview) return;
    const auto &video=m_session->video();
    const auto &tof=m_session->depth();
    const bool rgb=m_session->rgbFresh() && !video.rgb.isNull(), depth=m_session->tofFresh(), imu=m_session->imuFresh();
    const QColor accent=live?(writing?QColor("#b42330"):QColor("#006b5b")):
                        idle || !simulated?QColor("#155887"):QColor("#995014");
    const QString badge=live?(writing?tr("Recording now"):tr("Live camera")):
        idle?tr("Offline"):!simulated?tr("Camera file"):file?tr("Simulated file"):tr("Simulation · no camera");
    m_preview->present(rgb?video.rgb:QImage(),badge,idle?tr("Open a recording to see the RGB video."):
                       tr("Waiting for an RGB frame…"),accent);
    const auto status=[&](QLabel *label,bool fresh,const QString &value) {
        auto pal=label->palette();
        pal.setColor(QPalette::WindowText,fresh?accent:QColor("#865b20"));
        label->setPalette(pal);
        label->setText(idle?QStringLiteral("—"):fresh?value:tr("Waiting"));
    };
    status(m_rgbStatus,rgb,resolution(video.rgb.size()));
    status(m_tofStatus,depth,resolution(tof.grid));
    const int measured=m_coverage->present(depth?&tof:nullptr);
    const auto cells=tof.mask.size();
    // This warning is informational. Sparse depth is still worth recording.
    const bool sparse=depth && measured*10<cells;
    m_coverageCount->setVisible(depth);
    if (depth) {
        auto palette=m_coverageCount->palette();
        palette.setColor(QPalette::WindowText,sparse?QColor("#a34c06"):QColor("#24566a"));
        m_coverageCount->setPalette(palette);
        auto text=tr("ToF ranges · %1 / %2").arg(measured).arg(cells);
        if (sparse) text+=tr("\nUnder 10% coverage. The map may be sparse.");
        m_coverageCount->setText(text);
    }
    status(m_imuStatus,imu,m_session->rate()>0?tr("%1 Hz").arg(m_session->rate(),0,'f',1):tr("Receiving"));
    if (live) {
        m_recordHint->setText(waiting?tr("Checking new frames…"):writing?tr("Recording three streams"):locked?tr("Finishing…"):
            ready?tr("Ready to record"):m_ahead?tr("Complete or cancel calibration"):
            !rgb || !depth || !imu?tr("Waiting for camera data"):tr("Waiting for a matched capture"));
        QString tip=m_lossless->isChecked()?tr("Raw RGB8 needs up to 269 MB/s. ToF and IMU are lossless."):
                      tr("JPEG quality 95. Raw depth and IMU samples are saved without compression.");
        if (depth && tof.grid!=QSize(48,32)) tip=tr("For SLAM, switch to a 48 × 32 depth mode before recording.");
        else if (writing && rec.count(Stream::Rgb)>5400) tip=tr("Over 5,400 RGB frames. SLAM will need a shorter clip.");
        else if (depth && !m_session->info().referenceProjectionAllowed())
            tip=tr("All streams will be saved. SLAM can only use RGB + IMU with this ToF mounting.");
        m_storage->setText(tip);
        const bool showFile=saved && m_showSavedPath;
        m_destination->setText(locked?tr("Recording"):showFile?tr("Saved file"):tr("Save in"));
        const auto folder=QDir::toNativeSeparators(locked?rec.directory():showFile?m_completed:m_target);
        if (m_folder->text()!=folder) m_folder->setText(folder);
    } else {
        m_recordHint->setText(idle?tr("Playback and analysis"):simulated?tr("Simulated data only"):tr("Recorded camera data"));
        m_storage->setText(idle?tr("Choose session.json. To capture the scene, use Record camera in the main window."):
            !file?tr("This is a generated scene. No camera is connected to this preview."):
            m_session->info().mode>2?tr("Replay only. SLAM and analysis require a 48 × 32 recording."):
            tr("Choose SLAM for a trajectory, or Offline analysis for the recorded scene."));
    }
    m_counts->setText(idle?QString():locked?
        tr("Written · %1 RGB frames, %2 depth frames, %3 IMU samples")
            .arg(rec.count(Stream::Rgb)).arg(rec.count(Stream::Tof)).arg(rec.count(Stream::Imu)):
        tr("RGB #%1 · ToF #%2\n%3 IMU samples").arg(video.sequence).arg(tof.sequence).arg(m_session->samplesReceived()));
}
} // namespace Motion
