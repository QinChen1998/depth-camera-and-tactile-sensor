#include "MotionCalibrationDialog.h"
#include "MotionInstrument.h"
#include "MotionSession.h"

#include <QLabel>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QVBoxLayout>
#include <QtMath>
#include <algorithm>
#include <cmath>

namespace Motion {

// Front view for upright/side placements. For the first two, show the
// illuminated edge in profile and the clearance under the optical windows.
class PlacementView final : public QWidget {
public:
    explicit PlacementView(QWidget *parent):QWidget(parent) { setFixedSize(156,128); }
    void setPosition(int value) {
        if (m_position!=value) { m_position=value; update(); }
    }
protected:
    void paintEvent(QPaintEvent *) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor("#122132"));
        p.drawRoundedRect(rect(),10,10);
        const QColor frame("#94adc8"),glass("#51e1c6"),body("#293d54");
        const int n=m_position;
        p.translate(78,64);
        const int floor=n==0?24:n==1?37:n==4?45:n==5?57:30;
        p.setPen(QPen(QColor("#58728a"),1.5));
        if (n==5) {
            p.drawLine(-60,floor,-14,floor); p.drawLine(14,floor,60,floor);
        } else p.drawLine(-60,floor,60,floor);
        p.setBrush(QColor("#58728a"));
        if (n==1) for(int x:{-41,33}) p.drawRect(x,24,8,12);
        if (n==5) for(int x:{-29,19}) p.drawRect(x,45,10,11);
        p.rotate(n==3?180:n==4?90:n==5?-90:0);
        const int h=n<2?24:30;
        p.setPen(QPen(frame,2));
        p.drawLine(-64,0,-46,0);
        p.setBrush(frame);
        p.drawRoundedRect(-54,-5,9,10,2,2);
        p.setBrush(body);
        p.drawRoundedRect(-45,-h,90,2*h,6,6);
        p.setPen(QPen(glass,2)); p.setBrush(QColor("#143e4b"));
        if (n<2) {
            const int sign=n==0?-1:1;
            p.drawLine(-27,sign*h,-3,sign*h);
            p.drawLine(10,sign*h,29,sign*h);
            p.drawLine(0,sign*31,0,sign*51);
            for (int x:{-6,6}) p.drawLine(x,sign*45,0,sign*51);
        } else {
            p.drawEllipse(QPointF(-17,0),12,12);
            p.drawRoundedRect(8,-5,20,10,2,2);
            p.setBrush(glass); p.drawEllipse(QPointF(-20,-3),2,2);
        }
    }
private:
    int m_position=0;
};

void CalibrationDialog::showFor(Session *session,QWidget *parent) {
    if (session->source()!=Session::Source::Camera || session->recorder().open()) return;
    auto *dialog=new CalibrationDialog(session,parent);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->open();
}

CalibrationDialog::CalibrationDialog(Session *session,QWidget *parent)
    : QDialog(parent),m_session(session),m_serial(session->captureSerial()),m_reference(savedLevelReference()) {
    setObjectName("motionFacesDialog");
    setWindowTitle(tr("IMU multi-position calibration"));
    resize(570,338);
    auto *layout=new QVBoxLayout(this);
    layout->setContentsMargins(22,20,22,18);
    layout->setSpacing(12);
    auto label=[&](QVBoxLayout *parentLayout,const char *id) {
        auto *item=new QLabel(this);
        item->setObjectName(id);
        item->setWordWrap(true);
        item->setTextFormat(Qt::PlainText);
        parentLayout->addWidget(item);
        return item;
    };
    auto *placement=new QHBoxLayout;
    placement->setSpacing(18);
    m_placement=new PlacementView(this);
    placement->addWidget(m_placement);
    auto *copy=new QVBoxLayout;
    placement->addLayout(copy,1);
    layout->addLayout(placement);
    copy->addStretch();
    m_title=label(copy,"faceTitle");
    auto font=m_title->font();
    font.setPointSize(14); font.setBold(true);
    m_title->setFont(font);
    m_instruction=label(copy,"faceInstruction");
    // Reserve the longest instruction before switching faces. The dialog can
    // otherwise retain the previous one-line height until the next relayout.
    m_instruction->setMinimumHeight(4*m_instruction->fontMetrics().lineSpacing());
    m_instruction->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    copy->addStretch();
    layout->addStretch();
    m_progress=new QProgressBar(this);
    m_progress->setTextVisible(false);
    m_progress->setFixedHeight(7);
    layout->addWidget(m_progress);
    m_status=label(layout,"faceStatus");
    m_reading=label(layout,"faceReading");
    m_reading->setMinimumHeight(39);
    auto *buttons=new QHBoxLayout;
    layout->addLayout(buttons);
    auto button=[&](const char *name,const QString &text) {
        auto *b=new QPushButton(text,this);
        b->setObjectName(name);
        b->setAutoDefault(false);
        buttons->addWidget(b);
        return b;
    };
    m_back=button("faceBack",tr("Back"));
    m_restart=button("faceRestart",tr("Start over"));
    buttons->addStretch();
    m_five=button("faceFive",tr("Use five positions"));
    m_close=button("faceCancel",tr("Cancel"));
    m_capture=button("faceCapture",tr("Capture position"));
    connect(m_back,&QPushButton::clicked,this,[this]{
        if (!m_faces.isEmpty() && !(m_fit && m_faces.size()==5)) m_faces.removeLast();
        m_rest.clear(); m_fit.reset(); m_failed=false; refresh();
    });
    connect(m_five,&QPushButton::clicked,this,[this]{
        if (m_faces.size()!=5 || !current()) return;
        m_fit=solveFaces(m_faces);
        m_rest.clear();
        refresh();
    });
    connect(m_restart,&QPushButton::clicked,this,&CalibrationDialog::restart);
    connect(m_close,&QPushButton::clicked,this,&QDialog::reject);
    connect(m_capture,&QPushButton::clicked,this,&CalibrationDialog::capture);
    connect(session,&Session::updated,this,&CalibrationDialog::refresh);
    connect(session,&Session::imuBatchAccepted,this,[this](const Packet &p) {
        if (current() && !m_saved) m_rest.push(p);
    });
    refresh();
}

bool CalibrationDialog::current() const {
    return m_session->captureSerial()==m_serial && m_session->imuFresh()
        && m_session->hasImu(m_session->info().mode) && !m_session->recorder().open();
}
void CalibrationDialog::restart() {
    m_rest.clear(); m_faces.clear(); m_fit.reset(); m_failed=false; m_saved=false;
    refresh();
}
void CalibrationDialog::capture() {
    const auto s=m_rest.sample();
    if (!current() || !s || m_saved || m_failed) return;
    if (m_fit) {
        if (!verifyUpright(*m_fit,*s)) return;
        m_saved=m_session->setFaceCalibration(*m_fit,*s);
        if (m_saved) m_serial=m_session->captureSerial();
        m_failed=!m_saved;
    } else {
        if (!fitsNextFace(m_faces,*s)) return;
        m_faces.append(*s);
        if (m_faces.size()==6) m_fit=solveFaces(m_faces);
    }
    m_rest.clear();
    refresh();
}
void CalibrationDialog::refresh() {
    if (m_session->captureSerial()!=m_serial || m_session->recorder().open()) {
        reject();
        return;
    }
    const bool fresh=current();
    if (!fresh) m_rest.clear();
    const auto s=m_rest.sample();
    const int n=int(m_faces.size());
    const bool rejected=n==6 && !m_fit;
    const bool portrait=m_reference==LevelReference::UsbUp;
    m_placement->setPosition(m_saved && portrait ? 4 : (n>=6 || m_fit ? 2 : n));
    m_five->setVisible(n==5 && !m_fit);
    m_five->setEnabled(n==5 && fresh && !m_fit && solveFaces(m_faces).has_value());
    const bool ready=fresh && s && !m_failed && !rejected && !m_saved
        && (m_fit?verifyUpright(*m_fit,*s):fitsNextFace(m_faces,*s));
    m_capture->setVisible(!m_saved);
    m_capture->setEnabled(ready);
    m_back->setEnabled(n>0 && !m_saved);
    m_restart->setEnabled(n>0);
    m_progress->setValue(m_saved?100:m_rest.progress());
    m_close->setText(m_saved?tr("Done"):tr("Cancel"));
    m_capture->setText(m_fit?tr("Check and save"):tr("Capture position"));
    const auto &pose=m_session->pose();
    const auto angles=LevelReading::fromPose(pose,m_reference);
    if (m_saved) {
        m_title->setText(tr("Calibration saved for this camera"));
        m_instruction->setText(portrait?tr("Check the level with USB facing up and the round window above the rectangular window."):
            tr("Check the level with the windows side by side and USB on your left."));
        m_status->setText(tr("%1 positions · maximum direction residual %2°").arg(n).arg(m_fit->maxAngle,0,'f',2));
        m_reading->setText(fresh && pose.valid ?
            tr("Roll %1°   Pitch %2°   Corrected force %3 m/s²").arg(angles.roll,0,'f',2)
                .arg(angles.pitch,0,'f',2).arg(pose.acceleration.length(),0,'f',3):
            tr("Waiting for the corrected pose…"));
        return;
    }
    m_title->setText(rejected?tr("Check the positions"):m_fit?tr("Check · Landscape again"):tr("Position %1 of 6").arg(n+1));
    QString instruction;
    switch (m_fit?2:n) {
    case 0: instruction=tr("Lay the camera on its back with both optical windows facing the ceiling."); break;
    case 1: instruction=tr("Face both windows down. Support the case on two equal spacers so the windows stay clear."); break;
    case 3: instruction=tr("Turn the camera upside down. Face the windows towards you with the round window on your right."); break;
    case 4: instruction=tr("Stand the camera on its side with USB facing up. The round window is above the rectangular window."); break;
    case 5: instruction=tr("Turn USB down and support the case without pressing on the plug. If unstable, use five positions to keep the nominal scale on the unpaired axis."); break;
    default: instruction=tr("Place the camera in landscape. Face the windows towards you with USB and the round window on your left."); break;
    }
    m_instruction->setText(instruction);

    QString state;
    if (m_failed) state=tr("Could not save the calibration. Check local settings and retry.");
    else if (rejected) state=tr("The six readings disagree. Check the supports and retake the affected positions.");
    else if (!fresh) state=tr("Waiting for live IMU data. Enable IMU and restart imaging if needed.");
    else if (!s) state=tr("Let go and hold still for one second. Motion restarts the timer.");
    else if (!ready) state=tr("Check the direction and support. This reading does not match the requested position.");
    else state=tr("Stable · ready to capture");
    m_status->setText(state);
    QString reading;
    if (s && m_fit) {
        const auto force=m_fit->mount.rotatedVector(m_fit->correction.apply(s->force));
        reading=tr("Corrected force %1 m/s²   Landscape tilt %2°")
            .arg(force.length(),0,'f',3).arg(qRadiansToDegrees(std::acos(std::clamp(-force.normalized().y(),-1.f,1.f))),0,'f',2);
    } else if (s) reading=tr("Raw force %1 m/s²").arg(s->force.length(),0,'f',3);
    if (!m_fit && m_session->info().correction && fresh && pose.valid)
        reading+=(portrait?tr("   USB up · Roll %1°   Pitch %2°"):tr("   USB left · Roll %1°   Pitch %2°"))
                      .arg(angles.roll,0,'f',2).arg(angles.pitch,0,'f',2);
    m_reading->setText(reading.isEmpty()?tr("Settings stay unchanged until the final upright check passes."):reading);
}
} // namespace Motion
