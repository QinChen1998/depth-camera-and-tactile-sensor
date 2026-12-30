#include "MotionReview.h"
#include "../RvPointCloudCanvas.h"
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QHeaderView>
#include <QJsonArray>
#include <QLabel>
#include <QPainter>
#include <QProcess>
#include <QPushButton>
#include <QSpinBox>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QTableWidget>
#include <QVBoxLayout>
#include <cmath>
#include <utility>

namespace Motion {
namespace {
enum Mode { Compare, Targets, Map, Dense };
QString scriptPath() {
#ifndef DCTS_INSTALLER_BUILD
    const auto root=QDir(QCoreApplication::applicationDirPath()+"/../..");
    if (root.exists("Depth Camera and Tactile Sensor.sln") && root.exists("tools/motion_lab/run.py"))
        return root.absoluteFilePath("tools/motion_lab/run.py");
#endif
    return {};
}
QString xyz(const QJsonValue &value) {
    const auto a=value.toArray();
    if (a.size()!=3) return "—";
    return QString("(%1, %2, %3)").arg(a[0].toDouble()*1000,0,'f',0)
        .arg(a[1].toDouble()*1000,0,'f',0).arg(a[2].toDouble()*1000,0,'f',0);
}
QLabel *line(QWidget *owner) {
    auto *label=new QLabel(owner);
    label->setWordWrap(true); label->setTextFormat(Qt::PlainText);
    label->setTextInteractionFlags(Qt::TextSelectableByMouse);
    label->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    return label;
}
}

class Preview final : public QWidget {
public:
    explicit Preview(QWidget *parent):QWidget(parent) {setMinimumSize(240,130);}
    void setFrame(QImage frame) {m_image=std::move(frame); update();}
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.fillRect(rect(),QColor("#131d2b"));
        if (m_image.isNull()) return;
        auto area=QRect(QPoint(),m_image.size().scaled(size(),Qt::KeepAspectRatio));
        area.moveCenter(rect().center());
        p.setRenderHint(QPainter::SmoothPixmapTransform);
        p.drawImage(area,m_image);
    }
private:
    QImage m_image;
};

Review::Review(Player *player,QWidget *parent,std::unique_ptr<Workbench::ContactTimeline> timeline)
    : QWidget(parent),m_player(player),m_contact(std::move(timeline)),m_process(new QProcess(this)) {
    auto *layout=new QVBoxLayout(this);
    auto *bar=new QHBoxLayout;
    m_selector=new QComboBox(this);
    m_selector->setObjectName("motionReviewMode");
    for (int i=0;i<4;++i) m_selector->addItem(QString());
    m_selector->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_run=new QPushButton(this); m_run->setObjectName("motionRun");
    m_load=new QPushButton(this); m_load->setObjectName("motionLoadAnalysis");
    m_detect=new QCheckBox(this);
    m_marker=new QSpinBox(this); m_marker->setRange(0,2000); m_marker->setSuffix(" mm");
    bar->addWidget(m_selector); bar->addStretch(); bar->addWidget(m_detect);
    bar->addWidget(m_marker); bar->addWidget(m_run); bar->addWidget(m_load);
    layout->addLayout(bar);
    m_banner=line(this); m_banner->setObjectName("motionAnalysisState"); layout->addWidget(m_banner);
    m_hint=line(this); layout->addWidget(m_hint);
    m_stack=new QStackedWidget(this); layout->addWidget(m_stack,1);
    m_preview=new Preview(m_stack);
    m_table=new QTableWidget(m_stack);
    m_table->setColumnCount(5);
    m_table->verticalHeader()->hide();
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setStretchLastSection(true);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setAlternatingRowColors(true);
    m_buffer=new SceneInstanceBuffer(this);
    m_canvas=new RvPointCloudCanvas(m_buffer,new SceneInstanceBuffer(this),m_stack);
    m_canvas->setObjectName("motionLabMap");
    m_stack->addWidget(m_preview); m_stack->addWidget(m_table); m_stack->addWidget(m_canvas);
    m_info=line(this); layout->addWidget(m_info);
    if (m_contact) {
        auto *contact=new QHBoxLayout;
        m_glove=new QPushButton(this); m_glove->setObjectName("motionGloveLink");
        m_offset=new QSpinBox(this); m_offset->setRange(-3600000,3600000); m_offset->setSuffix(" ms");
        m_threshold=new QSpinBox(this); m_threshold->setRange(1,65535); m_threshold->setValue(50);
        m_contactInfo=line(this);
        contact->addWidget(m_glove); contact->addWidget(m_offset); contact->addWidget(m_threshold);
        contact->addWidget(m_contactInfo,1);
        layout->addLayout(contact);
        connect(m_glove,&QPushButton::clicked,this,[this]{
            if (m_contact->isOpen()) m_contact->close();
            else {
                auto path=QFileDialog::getOpenFileName(this,tr("Link a glove recording"),{},tr("Glove recording (capture.tglv)"),
                    nullptr,QFileDialog::DontUseNativeDialog);
                if (path.isEmpty()) return;
                QString error;
                if (!m_contact->open(path,error)) { feedback(error); return; }
                m_offset->setValue(0);
            }
            refresh();
        });
        connect(m_offset,&QSpinBox::valueChanged,this,&Review::updateContact);
        connect(m_threshold,&QSpinBox::valueChanged,this,&Review::updateContact);
    }
    connect(m_selector,&QComboBox::currentIndexChanged,this,[this]{ m_index=-2; refresh(); });
    connect(m_load,&QPushButton::clicked,this,[this]{
        const auto path=QFileDialog::getOpenFileName(this,tr("Open analysis"),{},tr("Analysis (analysis.json)"),
            nullptr,QFileDialog::DontUseNativeDialog);
        if (!path.isEmpty()) load(path);
    });
    connect(m_run,&QPushButton::clicked,this,&Review::launch);
    connect(m_process,&QProcess::stateChanged,this,&Review::processingChanged);
    connect(m_process,&QProcess::readyReadStandardOutput,this,[this]{
        while (m_process->canReadLine()) {
            const auto line=QString::fromUtf8(m_process->readLine()).trimmed();
            if (line.startsWith("folder ")) m_output=line.mid(7);
            const auto p=line.split(' ');
            if (p.size()==3 && (p[0]=="tracking" || p[0]=="render"))
                feedback((p[0]=="tracking"?tr("Tracking"):tr("Analysing"))+QString("  %1 / %2").arg(p[1],p[2]));
        }
    });
    connect(m_process,&QProcess::errorOccurred,this,[this](QProcess::ProcessError error){
        if (error==QProcess::FailedToStart) {feedback(m_process->errorString());refresh();}
    });
    connect(m_process,&QProcess::finished,this,[this](int code,QProcess::ExitStatus state){
        if (m_cancel) feedback(tr("Analysis stopped. Partial results are not loaded."));
        else if (code || state!=QProcess::NormalExit || m_output.isEmpty()) {
            const auto detail=QString::fromUtf8(m_process->readAllStandardError()).trimmed().right(240);
            feedback(tr("Analysis failed. %1").arg(detail));
        } else if (m_player->sourceFile()==m_runningSource) load(QDir(m_output).filePath("analysis.json"));
        else feedback(tr("Results saved in %1").arg(QDir::toNativeSeparators(m_output)));
        refresh();
    });
    translateUi();
}

Review::~Review() {
    if (running()) {
        m_process->disconnect(this);
        m_process->kill(); m_process->waitForFinished(3000);
    }
}
bool Review::running() const { return m_process->state()!=QProcess::NotRunning; }
void Review::showEvent(QShowEvent *event) { QWidget::showEvent(event); refresh(); }
void Review::changeEvent(QEvent *event) {
    QWidget::changeEvent(event);
    if (event->type()==QEvent::LanguageChange) translateUi();
}
void Review::translateUi() {
    m_selector->setItemText(Compare,tr("Detection / stabilisation"));
    m_selector->setItemText(Targets,tr("Targets and grasp"));
    m_selector->setItemText(Map,tr("3D scan"));
    m_selector->setItemText(Dense,tr("Depth completion"));
    m_load->setText(tr("Open results…"));
    m_detect->setText(tr("Hands and objects"));
    m_detect->setToolTip(tr("Requires the three locally verified OpenCV Zoo models."));
    m_marker->setSpecialValueText(tr("Tag off"));
    m_marker->setPrefix("36h11 ");
    m_marker->setToolTip(tr("Enter the measured edge length of the black AprilTag square. Zero disables tags."));
    if (m_contact) {
        m_offset->setPrefix(tr("Offset "));
        m_offset->setToolTip(tr("Time on the camera timeline corresponding to the first glove frame."));
        m_threshold->setPrefix(tr("Threshold "));
        m_threshold->setToolTip(tr("Minimum absolute change of thumb and index normal counts relative to recorded zero."));
    }
    m_table->setHorizontalHeaderLabels({tr("Track"),tr("Class"),tr("Cells"),tr("Centre (mm)"),tr("Observation")});
    m_index=-2;
    refresh();
}
void Review::feedback(const QString &message) {
    m_banner->setText(message);
    m_banner->setVisible(!message.isEmpty());
}
void Review::launch() {
    if (running()) {
        m_cancel=true; m_process->kill(); return;
    }
    const auto script=scriptPath();
    if (m_source.isEmpty() || script.isEmpty() || !m_player->recording()
        || !m_player->recording()->info().referenceProjectionAllowed()) return;
    QString python=qEnvironmentVariable("DCTS_MOTION_PYTHON");
    if (python.isEmpty()) python=QStandardPaths::findExecutable("python.exe");
    if (!QFileInfo(python).isFile()) {
        python=QFileDialog::getOpenFileName(this,tr("Choose Python with NumPy and OpenCV"),{},tr("Python (python.exe)"),
            nullptr,QFileDialog::DontUseNativeDialog);
        if (python.isEmpty()) return;
    }
    auto parent=QFileInfo(m_source).absoluteDir();
    parent.cdUp();
    const auto output=QFileDialog::getExistingDirectory(this,tr("Choose the parent folder for new results"),
        parent.absolutePath(),QFileDialog::ShowDirsOnly|QFileDialog::DontUseNativeDialog);
    if (output.isEmpty()) return;
    m_player->pause(true);
    QStringList args={"-B","-E","-s","-X","utf8",script,m_source,"--output",output};
    if (m_detect->isChecked()) args<<"--hands"<<"--objects";
    if (m_marker->value()) args<<"--tag-mm"<<QString::number(m_marker->value());
    m_runningSource=m_source; m_cancel=false; m_output.clear();
    m_process->setWorkingDirectory(QFileInfo(script).absolutePath());
    auto env=QProcessEnvironment::systemEnvironment();
    env.insert("RV_TEST_OFFLINE_ONLY","1");
    env.insert("DCTS_LIVE_ENABLE","0");
    m_process->setProcessEnvironment(env);
    feedback(tr("Starting offline analysis…"));
    m_process->start(python,args);
    refresh();
}

bool Review::load(const QString &path) {
    if (!m_player->recording() || !m_player->recording()->info().referenceProjectionAllowed()
        || !m_analysis.open(m_player->sourceFile(),path,m_player->sessionHash())) {
        feedback(tr("These results are invalid or belong to a different recording."));
        return false;
    }
    m_source=m_player->sourceFile();
    m_sessionHash=m_player->sessionHash();
    m_index=-2; m_buffer->setEntries({}); m_mapLoaded=false;
    m_canvas->resetView();
    const auto &summary=m_analysis.summary();
    const auto fit=summary["calibration"].toObject();
    const auto offset=fit["used_for_fusion"].toBool()?
        tr("Visual + gyro · estimated offset %1 ms").arg(fit["offset_ms"].toInt()):
        tr("Visual tracking only · no reliable IMU alignment");
    feedback(tr("%1 · %2 tracked intervals · %3 segments · %4")
             .arg(offset).arg(summary["tracked_edges"].toInt()).arg(summary["segments"].toInt())
             .arg(summary["closure"].isObject()?tr("One return constraint"):tr("Open trajectory")));
    refresh();
    return true;
}
void Review::refresh() {
    if (!isVisible()) return;
    if (m_source!=m_player->sourceFile() || m_sessionHash!=m_player->sessionHash()) {
        m_source=m_player->sourceFile();
        m_sessionHash=m_player->sessionHash();
        if (m_contact) m_contact->close();
        m_analysis={}; m_buffer->setEntries({});
        m_mapLoaded=false; m_index=-2; m_row={};
        if (!running()) feedback({});
    }
    const bool hasFile=!m_source.isEmpty() && m_player->recording();
    const bool grid=hasFile && m_player->recording()->info().mode<=2;
    const bool available=grid && m_player->recording()->info().referenceProjectionAllowed(), busy=running();
    m_run->setText(busy?tr("Cancel analysis"):tr("Analyse…"));
    m_run->setEnabled(busy || (available && !m_player->seeking() && !scriptPath().isEmpty()));
    m_load->setEnabled(available && !busy);
    if (m_glove) m_glove->setEnabled(hasFile);
    m_detect->setEnabled(available && !busy); m_marker->setEnabled(available && !busy);
    m_selector->setEnabled(m_analysis.loaded());
    if (!m_analysis.loaded()) {
        m_stack->setCurrentWidget(m_preview);
        m_preview->setFrame(m_player->previewFrame());
        m_hint->setText(!hasFile?tr("Open a camera recording to analyse the scene."):
            !grid?tr("Replay only. Analysis requires a 48 × 32 recording."):
            available && scriptPath().isEmpty()?tr("This build can display saved results only.") :
            !available?tr("No matching ToF calibration. Use RGB + IMU in the SLAM tab.") :
            tr("Recording loaded. Select Analyse or open its analysis.json."));
        m_info->setText(tr("Experimental · camera coordinates only. Verify alignment and object identity before interpreting the results."));
    } else {
        const auto index=m_player->seeking()?-1:m_analysis.nearest(m_player->positionNs());
        if (index!=m_index) render(index);
    }
    updateContact();
}
void Review::render(int index) {
    m_index=index;
    m_row=m_analysis.row(index);
    const auto mode=m_selector->currentIndex();
    const auto &summary=m_analysis.summary();
    m_info->clear();
    m_stack->setCurrentWidget(mode==Map?static_cast<QWidget *>(m_canvas):mode==Targets?static_cast<QWidget *>(m_table):m_preview);
    if (mode==Map) {
        if (!m_mapLoaded) {
            m_buffer->setEntries(m_analysis.map());
            m_mapLoaded=true;
        }
        const auto map=summary["mapping"].toObject();
        m_hint->setText(tr("%1 native scan points · segment %2 · drag to rotate, scroll to zoom")
                        .arg(m_buffer->count()).arg(map["segment"].toInt()));
        if (!m_buffer->count()) m_info->setText(tr("No valid scan points."));
        else if (map["clipped"].toBool()) m_info->setText(tr("Map capacity reached. Some cells are omitted."));
        else m_info->setText(tr("Static scene assumption. The scan excludes interpolated depth."));
        return;
    }
    if (m_row.isEmpty()) {
        m_preview->setFrame({}); m_table->setRowCount(0);
        m_hint->setText(tr("No matching analysis frame."));
        return;
    }
    const auto seq=m_row["tof_seq"].toInteger();
    if (mode==Targets) {
        showTable(m_row);
        m_hint->setText(tr("Surface centres are geometric estimates. Grasp arrows are for inspection only."));
    } else if (mode==Dense) {
        const int key=m_row["depth_keyframe"].toInt();
        auto depth=m_analysis.depth(key);
        m_hint->setText(depth.isNull()?tr("Depth keyframe missing."):
            tr("Keyframe %1 · white measured · colour interpolated · dark unknown").arg(key));
        m_preview->setFrame(std::move(depth));
        const auto test=summary["completion"].toObject();
        if (test["estimated"].toInt()>0)
            m_info->setText(tr("Held-out cells · coverage %1% · median error %2 mm · P95 %3 mm")
                            .arg(test["coverage"].toDouble()*100.,0,'f',1)
                            .arg(test["median_abs_error_mm"].toDouble(),0,'f',2)
                            .arg(test["p95_abs_error_mm"].toDouble(),0,'f',2));
        return;
    } else {
        auto image=m_analysis.comparison(index);
        m_hint->setText(image.isNull()?tr("Comparison image missing."):
            tr("Left · unmirrored RGB and estimates     Right · rotational stabilisation, crop ×%1")
            .arg(summary["stabilization"].toObject()["zoom"].toDouble(1),0,'f',2));
        m_preview->setFrame(std::move(image));
    }
    m_info->setText(tr("ToF #%1 · segment %2 · camera %3 mm · %4 inliers · %5 raised regions")
        .arg(seq).arg(m_row["segment"].toInt()).arg(xyz(m_row["xyz_m"])).arg(m_row["inliers"].toInt())
        .arg(m_row["regions"].toArray().size()));
}
void Review::showTable(const QJsonObject &row) {
    m_table->setRowCount(0);
    auto add=[&](const QJsonObject &item,bool region) {
        const int i=m_table->rowCount(); m_table->insertRow(i);
        const auto kind=item["kind"].toString();
        auto label=region?tr("Raised surface"):item["label"].toString();
        QString info;
        if (region) {
            const auto grasp=item["grasp"].toObject();
            info=tr("Height %1 mm").arg(qRound(item["height_m"].toDouble()*1000));
            if (!grasp.isEmpty()) {
                const auto a=grasp["approach"].toArray();
                if (a.size()==3) info+=tr(" · approach (%1, %2, %3)")
                    .arg(a[0].toDouble(),0,'f',2).arg(a[1].toDouble(),0,'f',2).arg(a[2].toDouble(),0,'f',2);
            }
        } else if (kind=="tag") info=tr("Tag pose · RMS %1 px").arg(item["rms_px"].toDouble(),0,'f',2);
        else if (kind=="hand") {
            label=tr("Hand");
            info=tr("21 keypoints · pinch ratio %1").arg(item["pinch_ratio"].toDouble(),0,'f',2);
        } else info=tr("Confidence %1%").arg(item["score"].toDouble()*100.,0,'f',1);
        const auto position=kind=="tag"?item["tag_xyz_m"]:item["tof_xyz_m"];
        const QStringList text={QString::number(item["track_id"].toInt()),label,
                                QString::number(item["support"].toInt()),xyz(position),info};
        for (int j=0;j<text.size();++j) m_table->setItem(i,j,new QTableWidgetItem(text[j]));
    };
    for (const auto &d:row["regions"].toArray()) add(d.toObject(),true);
    for (const auto &d:row["detections"].toArray()) add(d.toObject(),false);
}

void Review::updateContact() {
    if (!m_contact) return;
    const bool linked=m_contact->isOpen();
    m_glove->setText(linked?tr("Unlink glove"):tr("Link glove…"));
    m_offset->setVisible(linked); m_threshold->setVisible(linked);
    if (!linked) {
        m_contactInfo->setText(tr("Link capture.tglv and set the relative start time to compare touch and vision."));
        return;
    }
    const auto c=m_player->seeking()?std::optional<Workbench::Contact>():
        m_contact->at(m_player->positionNs()/1000,qint64(m_offset->value())*1000);
    if (!c) { m_contactInfo->setText(tr("No matching glove sample.")); return; }
    const auto count=[](const std::optional<double> &value){return value?QString::number(*value,'f',0):QString("—");};
    const bool touch=c->pinch(m_threshold->value());
    bool near=false;
    for (const auto &d:m_row["detections"].toArray()) {
        const auto hand=d.toObject();
        near|=hand["kind"]=="hand" && hand["pinch_ratio"].toDouble(1.)<.4;
    }
    auto state=touch?(near?tr("Pinch and touch candidate"):tr("Both tips over threshold")):tr("No two-tip confirmation");
    m_contactInfo->setText(tr("%1 · thumb / index |ΔZ| %2 / %3 counts · %4")
        .arg(c->right?tr("Right"):tr("Left"),count(c->thumb),count(c->finger),state));
}
} // namespace Motion
