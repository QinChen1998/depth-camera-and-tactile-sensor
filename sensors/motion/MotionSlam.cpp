#include "MotionSlam.h"
#include "MotionCameraBody.h"
#include "MotionPlayer.h"
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QFileDialog>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QProcess>
#include <QPushButton>
#include <QStandardPaths>
#include <QSettings>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace Motion {
namespace {
enum View { Route, Cloud, Overlay };
const QColor Text("#edf6ff"), Muted("#a2bace"), Accent("#5fe6c4"), Amber("#ffc075");
QColor color(const QString &mode) {
    if (mode=="hybrid") return Accent;
    if (mode=="vio") return QColor("#7eb5ff");
    if (mode=="gyro_depth") return QColor("#c7a0ff");
    return Amber;
}
QString modeName(const QString &mode) {
    if (mode=="hybrid") return "RGB + IMU + ToF";
    if (mode=="vio") return "RGB + IMU";
    if (mode=="gyro_depth") return SlamPanel::tr("RGB-D + gyro");
    return "RGB-D";
}
QString sourceName(const QString &s) {
    if (s=="vio") return "RGB + IMU";
    if (s=="gyro_depth") return modeName(s);
    if (s=="tof_scale") return SlamPanel::tr("ToF scale");
    if (s=="depth_seed") return SlamPanel::tr("Depth anchor");
    return "RGB-D";
}
QString scriptPath() {
#ifndef DCTS_INSTALLER_BUILD
    const QDir root(QCoreApplication::applicationDirPath()+"/../..");
    if (root.exists("Depth Camera and Tactile Sensor.sln") && root.exists("tools/motion_lab/slam.py"))
        return root.absoluteFilePath("tools/motion_lab/slam.py");
#endif
    return {};
}
QLabel *label(QWidget *parent) {
    auto *out=new QLabel(parent);
    out->setWordWrap(true);
    out->setTextFormat(Qt::PlainText);
    out->setTextInteractionFlags(Qt::TextSelectableByMouse);
    out->setSizePolicy(QSizePolicy::Ignored,QSizePolicy::Preferred);
    return out;
}
void text(QPainter &p,QRectF box,const QString &s,QColor ink,int size=12,bool bold=false,
          Qt::Alignment alignment=Qt::AlignLeft|Qt::AlignVCenter) {
    auto f=p.font(); f.setPixelSize(size); f.setWeight(bold?QFont::DemiBold:QFont::Normal);
    p.setFont(f); p.setPen(ink);
    p.drawText(box,alignment,p.fontMetrics().elidedText(s,Qt::ElideRight,int(box.width())));
}
}

class SlamCanvas final : public QWidget {
public:
    SlamCanvas(const SlamResult &result,QComboBox *selector,QWidget *parent)
        :QWidget(parent),m_result(result),m_selector(selector) {
        setMinimumSize(280,165);
        setObjectName("motionSlamCanvas");
        setCursor(Qt::OpenHandCursor);
    }
    void select(int method,int view) {
        m_method=method; m_view=view; reset();
    }
    void showPosition(int index) { m_index=index; update(); }
    void showInput(const QImage &frame,const QString &prompt) {
        if (frame.cacheKey()==m_input.cacheKey() && m_prompt==prompt) return;
        m_input=frame; m_prompt=prompt; update();
    }
    void reset() { m_yaw=26; m_pitch=27; m_zoom=1.; update(); }
protected:
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button()!=Qt::LeftButton) return;
        if (sidebar() && e->position().x()>=width()-sidebar()) {
            if (e->position().y()>=35 && !m_result.paths.isEmpty()) {
                const int i=int((e->position().y()-35)/rowHeight());
                if (i<m_result.paths.size()) m_selector->setCurrentIndex(i);
            }
            return;
        }
        m_dragging=true; m_last=e->position(); setCursor(Qt::ClosedHandCursor);
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        if (!m_dragging || !(e->buttons()&Qt::LeftButton)) return;
        const auto d=e->position()-m_last;
        m_yaw-=d.x()*.45; m_pitch=std::clamp(m_pitch+d.y()*.38,-88.,88.);
        m_last=e->position(); update();
    }
    void mouseReleaseEvent(QMouseEvent *) override {m_dragging=false;setCursor(Qt::OpenHandCursor);}
    void mouseDoubleClickEvent(QMouseEvent *) override {reset();}
    void wheelEvent(QWheelEvent *e) override {
        m_zoom=std::clamp(m_zoom*std::pow(1.12,e->angleDelta().y()/120.),.25,18.);
        e->accept(); update();
    }
    void paintEvent(QPaintEvent *) override;
private:
    int sidebar() const { return width()>=600 ? 207 : 0; }
    double rowHeight() const { return std::min(86.,(height()-39.)/m_result.paths.size()); }
    void legend(QPainter &,QRectF) const;
    const SlamResult &m_result;
    QComboBox *m_selector;
    QImage m_input;
    QString m_prompt;
    CameraBody m_body;
    int m_method=-1,m_view=0,m_index=-1;
    double m_yaw=26,m_pitch=27,m_zoom=1.;
    QPointF m_last;
    bool m_dragging=false;
};

void SlamCanvas::legend(QPainter &p,QRectF area) const {
    p.fillRect(area,QColor("#172738"));
    const bool wide=area.height()>=305;
    const auto x=area.left()+14, w=area.width()-28;
    text(p,{x,10,w,20},SlamPanel::tr("Offline comparison"),Text,13,true);
    const double dy=rowHeight();
    for (int i=0;i<m_result.paths.size();++i) {
        const auto &path=m_result.paths[i];
        const double y=35+i*dy;
        if (i==m_method) {
            p.fillRect(QRectF(area.left(),y,area.width(),dy-1),QColor("#22394f"));
            p.fillRect(QRectF(area.left(),y,3,dy-1),color(path.mode));
        }
        text(p,{x,y+1,w-49,19},modeName(path.mode),color(path.mode),12,true);
        text(p,{x,y+1,w,19},QString("%1%").arg(100.*path.located/path.poses.size(),0,'f',1),
             Text,12,false,Qt::AlignRight|Qt::AlignVCenter);
        if (dy>39)
            text(p,{x,y+19,w,18},SlamPanel::tr("%1 loops · %2 recoveries").arg(path.loops).arg(path.recovered),Muted);
        if (wide)
            text(p,{x,y+37,w,19},SlamPanel::tr("%1 m · %2 maps").arg(path.distanceM,0,'f',3).arg(path.components),Muted);
        if (dy>=75) {
            // Same time scale for every method. A missing pose is a gap even
            // when a subsequent match brought both segments into one map.
            const auto end=std::max(qint64(1),path.poses.last().elapsedNs);
            auto at=[&](int k) {return x+w*double(path.poses[k].elapsedNs)/end;};
            const double top=y+62.;
            p.fillRect(QRectF(x,top,w,3),QColor("#4b5c6f"));
            for (int k=0;k<path.poses.size();) {
                if (!path.poses[k].valid()) {++k;continue;}
                const int from=k++;
                while (k<path.poses.size() && path.poses[k].segment==path.poses[from].segment) ++k;
                p.fillRect(QRectF(at(from),top,std::max(1.,at(k-1)-at(from)),3),color(path.mode));
            }
            for (int k=0;k<path.poses.size();++k) {
                const auto &state=path.poses[k].state;
                if (state=="loop" || state=="relocalization")
                    p.fillRect(QRectF(at(k)-1,top-2,2,7),state=="loop"?Amber:QColor("#ff908d"));
            }
            if (m_index>=0 && m_index<path.poses.size())
                p.fillRect(QRectF(at(m_index)-1,top-4,2,11),Text);
        }
    }
}

void SlamCanvas::paintEvent(QPaintEvent *) {
    QPainter p(this);
    p.fillRect(rect(),QColor("#101c2b"));
    p.setRenderHint(QPainter::Antialiasing);
    if (m_method<0 || m_method>=m_result.paths.size()) {
        if (!m_input.isNull()) {
            QRect box(QPoint(),m_input.size().scaled(size(),Qt::KeepAspectRatio));
            box.moveCenter(rect().center());
            p.drawImage(box,m_input);
            p.fillRect(rect(),QColor(10,22,36,155));
        }
        text(p,rect().translated(0,-29),m_prompt,Text,15,true,Qt::AlignCenter);
        return;
    }
    const int side=sidebar();
    const QRectF area(0,0,width()-side,height());
    if (side) legend(p,{area.width(),0,double(side),double(height())});
    const auto &path=m_result.paths[m_method];
    const auto *now=m_index>=0 && m_index<path.poses.size()?&path.poses[m_index]:nullptr;
    if (!path.located) {
        text(p,area,SlamPanel::tr("No reliable metric trajectory"),Amber,14,true,Qt::AlignCenter);
        return;
    }
    const int active=now && now->valid()?now->component:path.component;
    const bool cloud=m_view==Cloud && active==path.component && !path.points.isEmpty();
    const auto tone=color(path.mode);
    const float yaw=float(m_yaw*.01745329252),pitch=float(m_pitch*.01745329252);
    QMatrix4x4 view;
    view.lookAt(95.f*QVector3D(std::sin(yaw)*std::cos(pitch),-std::sin(pitch),
                               std::cos(yaw)*std::cos(pitch)),{0,0,0},{0,-1,0});
    auto project=[&](QVector3D world) {
        const auto v=view.mapVector(world);
        return QPointF(v.x(),-v.y());
    };
    QVector3D lo(1.e6f,1.e6f,1.e6f),hi=-lo;
    QPointF left(1.e9,1.e9), right=-left;
    auto include=[&](QVector3D v) {
        for (int k=0;k<3;++k) {lo[k]=std::min(lo[k],v[k]);hi[k]=std::max(hi[k],v[k]);}
        const auto q=project(v);
        left.setX(std::min(left.x(),q.x())); left.setY(std::min(left.y(),q.y()));
        right.setX(std::max(right.x(),q.x())); right.setY(std::max(right.y(),q.y()));
    };
    int first=-1;
    for (int i=0;i<path.poses.size();++i) {
        if (path.poses[i].component!=active) continue;
        if (first<0) first=i;
        include(path.poses[i].centreMm);
    }
    // Frame all comparable paths so selecting a different method in overlay
    // view does not change the visible scale or cut off the other trajectory.
    auto shared=[&](const SlamPath &route) {
        if (first<0 || !route.poses[first].valid()) return 0;
        const int component=route.poses[first].component;
        for (int i=0;i<first;++i) if (route.poses[i].component==component) return 0;
        return component;
    };
    if (m_view==Overlay) for (const auto &route:m_result.paths) {
        const int component=shared(route);
        if (component) for (const auto &f:route.poses)
            if (f.component==component) include(f.centreMm);
    }
    if (cloud) for (const auto &point:path.points) include(point.position);
    const auto centre=.5f*(hi+lo);
    const double range=std::max(18.,double((hi-lo).length()));
    const double scale=std::min((area.width()-114.)/std::max(32.,right.x()-left.x()),
                                (area.height()-110.)/std::max(32.,right.y()-left.y()))*m_zoom;
    auto xy=[&](QVector3D v){return area.center()+(project(v)-.5*(left+right))*scale;};
    p.save(); p.setClipRect(area.adjusted(0,26,0,-26));
    const double step=std::pow(10.,std::floor(std::log10(75./scale)));
    const double grid=step*(step*scale<16?5:step*scale<32?2:1);
    const float ground=hi.y()+float(.04*range);
    const float gx=float(std::round(centre.x()/grid)*grid), gz=float(std::round(centre.z()/grid)*grid);
    for (int i=-24;i<=24;++i) {
        const float q=float(grid*i), span=float(24.*grid);
        p.setPen(QPen(QColor(i%5?"#203144":"#30485c"),.8));
        p.drawLine(xy({gx+q,ground,gz-span}),xy({gx+q,ground,gz+span}));
        p.drawLine(xy({gx-span,ground,gz+q}),xy({gx+span,ground,gz+q}));
    }
    if (cloud) {
        p.setRenderHint(QPainter::Antialiasing,false);
        const int pen=path.mapKind=="native"?2:4;
        for (const auto &pt:path.points) {
            const auto c=pt.color;
            p.setPen(QPen(QColor::fromRgbF(.13f+.85f*c.x(),.13f+.85f*c.y(),.13f+.85f*c.z(),.87f),pen));
            p.drawPoint(xy(pt.position));
        }
        p.setRenderHint(QPainter::Antialiasing);
    }
    auto draw=[&](const SlamPath &route,bool primary) {
        const auto component=shared(route);
        if (!component) return;
        const auto tint=color(route.mode);
        QPainterPath visited,remaining;
        for (int i=0;i<route.poses.size();++i) {
            const auto &frame=route.poses[i];
            if (frame.component!=component) continue;
            const auto pt=xy(frame.centreMm);
            auto &poly=i<=m_index?visited:remaining;
            if (i==0 || route.poses[i-1].segment!=frame.segment)
                poly.moveTo(pt);
            else {
                if (i==m_index+1) poly.moveTo(xy(route.poses[i-1].centreMm));
                poly.lineTo(pt);
            }
        }
        p.setBrush(Qt::NoBrush);
        auto light=tint;
        light.setAlpha(primary?120:100);
        p.setPen(QPen(light,primary?2.:1.5,Qt::DashLine)); p.drawPath(remaining);
        p.setPen(QPen(tint,primary?2.6:1.7,Qt::SolidLine,Qt::RoundCap,Qt::RoundJoin)); p.drawPath(visited);
        if (!primary) return;
        for (const auto &f:route.poses) {
            if (f.component!=component || (f.state!="loop" && f.state!="relocalization")) continue;
            p.setBrush(QColor("#142a3a"));
            p.setPen(QPen(f.state=="loop"?Amber:QColor("#ff908d"),1.7));
            p.drawEllipse(xy(f.centreMm),4.5,4.5);
        }
        p.setBrush(Text); p.setPen(Qt::NoPen);
        p.drawEllipse(xy(route.poses[first].centreMm),3.6,3.6);
    };
    if (m_view==Overlay)
        for (int i=0;i<m_result.paths.size();++i) if (i!=m_method) draw(m_result.paths[i],false);
    draw(path,true);
    if (now && now->valid()) {
        const auto at=xy(now->centreMm);
        const auto axis=project(now->rotation.rotatedVector({0,0,1}));
        p.setPen(QPen(tone,2.)); p.drawLine(at,at+axis*39.);
        p.setPen(QPen(tone,1.)); p.setBrush(Qt::NoBrush);
        p.drawEllipse(at,17.,17.);
        view.rotate(now->rotation);
        m_body.paint(p,at,.97,view);
    }
    p.restore();
    const auto w=area.width();
    text(p,{12,2,w-25,23},modeName(path.mode)+"    /    "+
         SlamPanel::tr("Map %1").arg(active),tone,13,true);
    text(p,{12,2,w-24,23},SlamPanel::tr("Grid %1 mm").arg(grid,0,'g',3),Muted,11,false,
         Qt::AlignRight|Qt::AlignVCenter);
    const QString caption=m_view==Cloud?(cloud?
        (path.mapKind=="native"?SlamPanel::tr("%1 measured voxels"):SlamPanel::tr("%1 estimated landmarks")).arg(path.vertices):
        SlamPanel::tr("No point map for this component")):
        m_view==Overlay?SlamPanel::tr("Overlaid paths share a start frame"):
        SlamPanel::tr("White start · Gold loop · Coral recovery");
    text(p,{12,area.height()-24,w-25,20},caption,Muted,11);
}

SlamPanel::SlamPanel(Player *player,QWidget *parent)
    :QWidget(parent),m_player(player),m_worker(new QProcess(this)) {
    auto *box=new QVBoxLayout(this);
    auto *bar=new QHBoxLayout;
    m_method=new QComboBox(this); m_method->setObjectName("motionSlamMode");
    m_method->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    m_view=new QComboBox(this); m_view->setObjectName("motionSlamView");
    for (int i=0;i<3;++i) m_view->addItem(QString());
    m_reset=new QPushButton(this); m_reset->setObjectName("motionSlamReset");
    m_rig=new QPushButton(this); m_rig->setObjectName("motionSlamRig");
    m_run=new QPushButton(this); m_run->setObjectName("motionSlamRun");
    m_open=new QPushButton(this); m_open->setObjectName("motionSlamLoad");
    bar->addWidget(m_method); bar->addWidget(m_view); bar->addWidget(m_reset); bar->addStretch();
    bar->addWidget(m_rig); bar->addWidget(m_run); bar->addWidget(m_open);
    box->addLayout(bar);
    m_message=label(this); m_message->setObjectName("motionSlamMessage");
    m_clock=new QCheckBox(this); m_clock->setObjectName("motionSlamClock");
    auto *notice=new QHBoxLayout;
    notice->addWidget(m_message,1); notice->addWidget(m_clock);
    m_detail=label(this); m_detail->setObjectName("motionSlamDetails");
    m_canvas=new SlamCanvas(m_result,m_method,this);
    auto *actions=new QVBoxLayout(m_canvas);
    m_quick=new QPushButton(m_canvas);
    m_quick->setObjectName("motionSlamBegin");
    m_quick->setMinimumHeight(36);
    m_quick->setStyleSheet("QPushButton{border:0;border-radius:7px;padding:4px 22px;font-weight:600;"
        "background:#73edd1;color:#102c36} QPushButton:hover{background:#acffe9}"
        "QPushButton:disabled{background:#455669;color:white}");
    actions->addStretch(); actions->addSpacing(38);
    actions->addWidget(m_quick,0,Qt::AlignHCenter); actions->addStretch();
    connect(m_quick,&QPushButton::clicked,this,[this]{
        if (m_source.isEmpty()) emit openRecordingRequested();
        else launch(true);
    });
    auto *footer=new QHBoxLayout;
    m_events=new QComboBox(this); m_events->setObjectName("motionSlamEvents");
    m_events->setFixedWidth(195);
    footer->addWidget(m_detail,1); footer->addWidget(m_events);
    box->addLayout(notice); box->addWidget(m_canvas,1); box->addLayout(footer);
    connect(m_events,&QComboBox::activated,this,[this](int index) {
        if (index<0 || index>=m_events->count()) return;
        const auto time=m_events->itemData(index).toLongLong();
        m_events->setCurrentIndex(-1);
        if (m_player->seeking() || m_player->sessionHash()!=m_session || running()) return;
        m_player->pause(true);
        m_player->seek(time);
    });
    connect(m_method,&QComboBox::currentIndexChanged,this,&SlamPanel::updateSelection);
    connect(m_view,&QComboBox::currentIndexChanged,this,&SlamPanel::updateSelection);
    connect(m_reset,&QPushButton::clicked,m_canvas,&SlamCanvas::reset);
    connect(m_rig,&QPushButton::clicked,this,[this]{
        if (m_calibration.isEmpty())
            m_calibration=QFileDialog::getOpenFileName(this,tr("Measured camera and IMU calibration"),{},tr("Rig calibration (*.json)"),
                nullptr,QFileDialog::DontUseNativeDialog);
        else m_calibration.clear();
        translateUi();
    });
    connect(m_open,&QPushButton::clicked,this,[this]{
        const auto path=QFileDialog::getOpenFileName(this,tr("Open SLAM results"),{},tr("SLAM results (slam.json)"),
            nullptr,QFileDialog::DontUseNativeDialog);
        if (!path.isEmpty()) load(path);
    });
    connect(m_run,&QPushButton::clicked,this,[this]{launch();});
    connect(m_worker,&QProcess::stateChanged,this,&SlamPanel::processingChanged);
    connect(m_worker,&QProcess::readyReadStandardOutput,this,[this]{
        while (m_worker->canReadLine()) {
            const auto s=QString::fromUtf8(m_worker->readLine()).trimmed();
            if (s.startsWith("folder ")) m_output=s.mid(7);
            const auto fields=s.split(' ');
            if (fields.size()==3 && (fields[0]=="tracking" || fields[0]=="mapping" ||
                                     fields[0]=="initializing" || fields[0]=="timing")) {
                const auto step=fields[0]=="timing"?tr("Checking camera and IMU timing"):
                                fields[0]=="initializing"?tr("Estimating gyro bias from motion"):
                                fields[0]=="tracking"?tr("Tracking RGB frames"):tr("Building maps");
                message(step+QString("  %1 / %2").arg(fields[1],fields[2]));
            }
        }
    });
    connect(m_worker,&QProcess::errorOccurred,this,[this](QProcess::ProcessError e){
        if (e==QProcess::FailedToStart) {message(m_worker->errorString()); refresh();}
    });
    connect(m_worker,&QProcess::finished,this,[this](int code,QProcess::ExitStatus state){
        if (m_cancel) message(tr("SLAM stopped. No partial results were loaded."));
        else if (code || state!=QProcess::NormalExit || m_output.isEmpty())
            message(tr("SLAM failed. %1").arg(QString::fromUtf8(m_worker->readAllStandardError()).trimmed().right(280)));
        else if (m_player->sessionHash()==m_started) load(QDir(m_output).filePath("slam.json"));
        else message(tr("Results saved in %1").arg(QDir::toNativeSeparators(m_output)));
        refresh();
    });
    translateUi();
}

SlamPanel::~SlamPanel() {
    m_worker->disconnect(this);
    if (running()) { stop(); m_worker->waitForFinished(3000); }
}
bool SlamPanel::running() const { return m_worker->state()!=QProcess::NotRunning; }
void SlamPanel::stop() {
    if (running()) { m_cancel=true; m_worker->kill(); }
}
void SlamPanel::showEvent(QShowEvent *e) { QWidget::showEvent(e); refresh(); }
void SlamPanel::changeEvent(QEvent *e) {
    QWidget::changeEvent(e);
    if (e->type()==QEvent::LanguageChange) translateUi();
}
void SlamPanel::translateUi() {
    m_method->setPlaceholderText(tr("Method"));
    int width=0;
    for (const auto mode:{"hybrid","vio","gyro_depth","rgbd"})
        width=std::max(width,m_method->fontMetrics().horizontalAdvance(modeName(mode)));
    m_method->setMinimumWidth(width+52);
    m_view->setItemText(Route,tr("Trajectory"));
    m_view->setItemText(Cloud,tr("3D map"));
    m_view->setItemText(Overlay,tr("Overlay paths"));
    m_reset->setText(tr("Reset view"));
    m_reset->setToolTip(tr("Drag to rotate, scroll to zoom, double-click to reset."));
    m_open->setText(tr("Load…"));
    m_open->setToolTip(tr("Open SLAM results"));
    m_rig->setText(m_calibration.isEmpty()?tr("Rig file…"):tr("Clear rig"));
    m_rig->setToolTip(m_calibration.isEmpty()?tr("Optional measured rotation, lever arm and timing for the next run."):
                       QDir::toNativeSeparators(m_calibration));
    m_clock->setText(tr("Refine timing"));
    m_clock->setToolTip(tr("For the next comparison, adjust IMU time only if separate video intervals agree. The rig file stays unchanged."));
    m_events->setPlaceholderText(tr("Jump to event…"));
    m_events->setToolTip(tr("Pause at a loss, a segment start, a loop or a verified recovery."));
    for (int i=0;i<m_result.paths.size();++i) m_method->setItemText(i,modeName(m_result.paths[i].mode));
    updateEvents();
    m_canvas->update(); m_index=-2;
    if (!running()) message({});
    refresh();
}
void SlamPanel::message(const QString &text) {
    m_message->setText(text);
}
void SlamPanel::launch(bool quick) {
    if (running()) {stop();return;}
    const auto script=scriptPath();
    if (m_source.isEmpty() || script.isEmpty()) return;
    auto python=qEnvironmentVariable("DCTS_MOTION_PYTHON");
    if (python.isEmpty()) python=QStandardPaths::findExecutable("python.exe");
    if (!QFileInfo(python).isFile())
        python=QFileDialog::getOpenFileName(this,tr("Choose Python with NumPy and OpenCV"),{},tr("Python (python.exe)"),
            nullptr,QFileDialog::DontUseNativeDialog);
    if (python.isEmpty()) return;
    auto folder=QFileInfo(m_source).absoluteDir();
    folder.cdUp();
    const auto output=quick && QFileInfo(folder.absolutePath()).isWritable()?folder.absolutePath():
        QFileDialog::getExistingDirectory(this,tr("Choose the parent folder for new results"),folder.absolutePath(),
            QFileDialog::ShowDirsOnly|QFileDialog::DontUseNativeDialog);
    if (!output.isEmpty() && !startComparison(python,output)) message(tr("Cannot start SLAM. Check the recording and output folder."));
}
bool SlamPanel::startComparison(const QString &python,const QString &output) {
    const auto script=scriptPath();
    if (running() || m_player->seeking() || !m_player->recording() || m_source.isEmpty()
        || m_player->recording()->info().mode>2 || m_player->recording()->rgbFrames()<3 || m_player->recording()->rgbFrames()>5400
        || m_player->sessionHash()!=m_session || m_source!=m_player->sourceFile() || script.isEmpty()
        || !QFileInfo(python).isFile() || !QFileInfo(output).isDir()) return false;
    QStringList args={"-B","-E","-s","-X","utf8",script,m_source,"--output",output};
    if (!m_player->recording()->info().referenceProjectionAllowed()) args<<"--mode"<<"vio";
    if (!m_calibration.isEmpty()) args<<"--calibration"<<m_calibration;
    if (m_clock->isChecked()) args<<"--refine-clock";
    m_player->pause(true);
    m_started=m_session; m_cancel=false; m_output.clear();
    m_worker->setWorkingDirectory(QFileInfo(script).absolutePath());
    auto env=QProcessEnvironment::systemEnvironment();
    env.insert("RV_TEST_OFFLINE_ONLY","1");
    env.insert("DCTS_LIVE_ENABLE","0");
    m_worker->setProcessEnvironment(env);
    message(tr("Starting offline SLAM…"));
    m_worker->start(python,args);
    refresh();
    return true;
}
void SlamPanel::resetSource() {
    m_source=m_player->sourceFile(); m_session=m_player->sessionHash();
    m_result={}; m_index=-2;
    m_calibration.clear();
    m_clock->setChecked(false);
    m_method->clear(); m_canvas->select(-1,Route);
    translateUi();
    if (!m_session.isEmpty() && !running()) {
        const auto last=QSettings().value("motion/slamResult/"+QString::fromLatin1(m_session)).toString();
        if (!last.isEmpty() && QFileInfo(last).isFile()) load(last);
    }
}
bool SlamPanel::load(const QString &manifest) {
    if (m_source!=m_player->sourceFile() || m_player->sessionHash()!=m_session) resetSource();
    if (!m_result.open(m_player->recording(),manifest)) {
        message(tr("Invalid SLAM results or a different recording. The current view is unchanged."));
        return false;
    }
    {
        const QSignalBlocker blocker(m_method);
        m_method->clear();
        for (const auto &path:m_result.paths) m_method->addItem(modeName(path.mode));
        m_method->setCurrentIndex(0);
    }
    QSettings().setValue("motion/slamResult/"+QString::fromLatin1(m_session),QFileInfo(manifest).absoluteFilePath());
    message({});
    updateSelection();
    return true;
}
void SlamPanel::updateSelection() {
    m_index=-2;
    if (!running()) message({});
    m_canvas->select(m_method->currentIndex(),m_view->currentIndex());
    updateEvents();
    refresh();
}
void SlamPanel::updateEvents() {
    m_events->clear();
    const int k=m_method->currentIndex();
    if (k<0 || k>=m_result.paths.size()) return;
    const auto &poses=m_result.paths[k].poses;
    for (int i=0;i<poses.size();++i) {
        const auto &frame=poses[i];
        QString event;
        if (frame.state=="start") event=tr("Start");
        else if (frame.state=="loop") event=tr("Loop");
        else if (frame.state=="relocalization") event=tr("Recovered");
        else if (!frame.valid() && (!i || poses[i-1].valid())) event=tr("Tracking lost");
        else continue;
        m_events->addItem(tr("%1 s · %2").arg(frame.elapsedNs*1.e-9,0,'f',2).arg(event),frame.elapsedNs);
    }
    m_events->setCurrentIndex(-1);
}
void SlamPanel::refresh() {
    if (!isVisible()) return;
    if (m_source!=m_player->sourceFile() || m_player->sessionHash()!=m_session) {
        resetSource(); return;
    }
    const bool available=!m_source.isEmpty(), busy=running();
    const auto *rec=m_player->recording();
    const bool grid=rec && rec->info().mode<=2;
    const bool duration=rec && rec->rgbFrames()>=3 && rec->rgbFrames()<=5400;
    const bool hasWorker=!scriptPath().isEmpty();
    const bool runnable=available && grid && duration && hasWorker && !m_player->seeking();
    m_run->setEnabled(busy || runnable);
    const bool rgbImuOnly=m_player->recording() && !m_player->recording()->info().referenceProjectionAllowed();
    m_run->setText(busy?tr("Cancel"):rgbImuOnly?tr("Run RGB + IMU…"):tr("Compare…"));
    m_run->setToolTip(rgbImuOnly?tr("No matching ToF calibration. This recording can use RGB and IMU only.")
        :tr("Compare RGB + IMU, ToF fusion, gyro-assisted RGB-D and RGB-D on the same recording."));
    m_open->setEnabled(available && !busy); m_rig->setEnabled(available && !busy);
    m_clock->setEnabled(available && !busy);
    const int k=m_method->currentIndex();
    const bool ready=k>=0 && k<m_result.paths.size();
    m_quick->setVisible(!ready && !busy && (!available || (grid && duration && hasWorker)));
    m_quick->setEnabled(!available || runnable);
    m_quick->setText(!available?tr("Open recording…"):rgbImuOnly?tr("Calculate RGB + IMU"):tr("Calculate four trajectories"));
    m_canvas->showInput(ready?QImage():m_player->previewFrame(),
        ready?QString():busy?tr("Computing trajectory…"):!available?tr("Choose a three-stream recording"):
        !grid?tr("SLAM requires 48 × 32 ToF"):!duration?tr("SLAM requires 3 to 5,400 RGB frames"):
        !hasWorker?tr("Load a matching slam.json to view results"):tr("Recording loaded · ready for SLAM"));
    m_method->setEnabled(ready); m_view->setEnabled(ready); m_reset->setEnabled(ready);
    m_events->setEnabled(ready && !busy && !m_player->seeking() && m_events->count());
    if (m_message->text().isEmpty()) {
        if (!available) message(tr("Open session.json from a camera recording. A live preview cannot be analysed."));
        else if (!ready && !grid) message(tr("Replay only. Record in a 48 × 32 depth mode for SLAM."));
        else if (!ready && !duration) message(tr("The recording is outside the supported length. Open a shorter clip or saved results."));
        else if (!ready && !hasWorker) message(tr("This build can display saved results only."));
        else if (!ready && rgbImuOnly) message(tr("No matching ToF calibration. This recording can use RGB and IMU only."));
        else if (!ready) message(tr("Calculate here to save a new folder beside the recording, or load an existing slam.json."));
        else {
            const auto reason=m_result.timing["imu"].toObject()["reason"].toString();
            const auto depthReason=m_result.timing["depth"].toObject()["reason"].toString();
            const auto foreground=m_result.timing["foreground"].toObject();
            const auto timing=m_result.timing["clock_refinement"].toObject();
            const auto &selected=m_result.paths[k];
            if (selected.mode=="hybrid" && selected.mapKind=="visual" && m_result.timing["conflicts"].toInt())
                message(tr("Scale conflict. Only visual landmarks are shown. Choose RGB-D to inspect the depth map."));
            else if (!depthReason.isEmpty() || reason=="unstable_clock" || reason=="no_clock_overlap")
                message(tr("Unstable timing or no overlap. Affected sensor streams were excluded."));
            else if (rgbImuOnly && !reason.isEmpty()) message(tr("Neither calibrated depth nor reliable inertial tracking is available."));
            else if (reason=="missing_mount") message(tr("No mounting rotation. RGB-D remains available, inertial tracking is off."));
            else if (!reason.isEmpty()) message(tr("No reliable IMU interval or bias. Only depth-based tracking is available."));
            else if (m_result.timing["conflicts"].toInt() || m_result.timing["excluded_frames"].toInt())
                message(tr("Depth scale disagrees with inertial motion. Conflicting depth windows are excluded."));
            else if (foreground["affected_frames"].toInt()>0)
                message(tr("Possible occlusion in %1 ToF frames. %2 were withheld from depth tracking.")
                        .arg(foreground["affected_frames"].toInt()).arg(foreground["withheld_frames"].toInt()));
            else if (m_result.timing["imu"].toObject()["bias_source"]=="visual_motion_candidate")
                message(tr("Gyro bias estimated from motion for this recording. Check against a stationary recording."));
            else if (!timing.isEmpty()) message(tr("Offline estimate · percentages show frame coverage."));
            else message(tr("Offline estimate · drag to rotate, scroll to zoom. Percentages show frame coverage, not accuracy."));
            if (!timing.isEmpty() && reason.isEmpty()) {
                const int delta=timing["applied_ms"].toInt();
                const auto note=delta?tr("IMU time adjusted by %1 ms for this result only.").arg(delta):
                                      tr("Timing check kept the original IMU offset.");
                message(note+"  "+m_message->text());
            }
        }
    }
    if (!ready) {
        m_detail->setText(available?QFileInfo(m_source).absoluteDir().dirName():tr("Record live data in the main camera window."));
        m_detail->setToolTip(m_source);
        return;
    }
    m_detail->setToolTip({});
    const int index=m_player->seeking()?-1:m_result.nearest(m_player->positionNs());
    if (index==m_index) return;
    m_canvas->showPosition(index); m_index=index;
    const auto &path=m_result.paths[k];
    if (!path.located) {
        m_detail->setText(tr("No metric solution. Check mounting, time coverage, parallax and acceleration."));
    } else if (index<0 || !path.poses[index].valid()) {
        m_detail->setText(tr("No reliable pose at this time. No position is extrapolated."));
    } else {
        const auto &frame=path.poses[index];
        const auto v=frame.centreMm;
        const auto state=frame.state=="loop"?tr("Loop"):frame.state=="relocalization"?tr("Recovered"):
                         frame.state=="start"?tr("Start"):tr("Tracking");
        m_detail->setText(tr("%1 · %2 · segment %3 · XYZ (%4, %5, %6) mm · %7 inliers")
            .arg(state,sourceName(frame.method)).arg(frame.segment)
            .arg(v.x(),0,'f',1).arg(v.y(),0,'f',1).arg(v.z(),0,'f',1).arg(frame.inliers));
    }
}
} // namespace Motion
