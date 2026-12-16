#include "../SensorMainWindow.h"
#include "../tools/rv_capture/StatusPolicy.h"
#include "../sensors/RvSessionController.h"
#include "../sensors/DepthMapWidget.h"
#include "../sensors/RvDepthView.h"
#include "../sensors/DepthSdkClient.h"
#include <QApplication>
#include <QComboBox>
#include <QDockWidget>
#include <QFile>
#include <QLabel>
#include <QPushButton>
#include <QThread>
#include <cmath>
#include <cstring>

// Invoked only under the live-test gate in main.cpp, with isolated preferences.
int runBenefitPreviewValidation(SensorMainWindow &window,const QString &path)
{
    QFile report(path);
    if (!report.open(QIODevice::WriteOnly|QIODevice::Text)) return 3;
    const int seconds=qEnvironmentVariableIsSet("DCTS_BENEFIT_TEST_SECONDS")
        ? qEnvironmentVariableIntValue("DCTS_BENEFIT_TEST_SECONDS") : 30;
    if (seconds<30 || seconds>1800 || seconds%10!=0) return 3;
    const int durationMs=seconds*1000;
    auto *s=window.session();
    auto *w=window.depth();
    auto *dock=window.findChild<QDockWidget*>("depthMapDock");
    auto *m=w->findChild<QComboBox*>("rvDepthModel");
    auto *start=w->findChild<QPushButton*>("rvDepthStart");
    auto *mono=w->findChild<QPushButton*>("depthMonocularOnly");
    auto *reset=w->findChild<QPushButton*>("tofOffsetReset");
    auto *canvas=static_cast<RvDepthView*>(w->findChild<QWidget*>("rvAssistDepthCanvas"));
    if (!s || !m || !start || !reset || !mono || !canvas || !dock) return 4;
    // This live test explicitly measures Qt paint events, so expose the depth dock.
    window.hide();
    window.showNormal();
    dock->show(); dock->raise();
    QApplication::processEvents();
    auto note=[&](const QString &text){report.write(text.toUtf8()+"\n");report.flush();};
    auto wait=[](auto ready,int ms){
        QElapsedTimer t;t.start();
        while (!ready() && t.elapsed()<ms) {
            QApplication::processEvents(QEventLoop::AllEvents,10);
            QThread::msleep(1);
        }
        return ready();
    };
    const auto select=[&](const char *id){
        const int i=m->findData(QLatin1String(id));
        if (i<0 || !m->isEnabled()) return false;
        m->setCurrentIndex(i);
        emit m->activated(i);
        return true;
    };
    const auto old=s->tofProjectionOffset();
    int delivered=0,drawn=0,second=0,applied=0,changed=0;
    qint64 last=0,painted=0,derived=0;
    bool valid=true,measuring=false;
    QElapsedTimer watch;
    QList<int> bins(seconds/10,0);
    int warnings=0;
    auto describe=[&]{
        note(QString("input=%1 paint=%2 visible=%3 window=%4 frame=%5 drawable=%6 mono=%7 state=%8")
            .arg(last).arg(painted).arg(canvas->isVisible()).arg(window.isVisible())
            .arg(canvas->hasFrame()).arg(canvas->hasRenderableFrame()).arg(mono->isEnabled()).arg(s->assistDepthInfoText()));
    };
    const auto conn=QObject::connect(s,&RvSessionController::assistDepthSnapshotReady,w,
        [&](const QByteArray &z,const QJsonObject &meta,const QImage &rgb,const RvTofFrame &,const QByteArray &prior){
            const auto frame=meta["frame_id"].toInteger();
            const int flags=meta["tof_warning_flags"].toInt(-1);
            valid &= RvCaptureStatus::accept(unsigned(meta["tof_frame_status"].toInt(-1)),unsigned(flags));
            valid &= frame>last && rgb.size()==QSize(640,480) && z.size()==640*480*4 && prior.size()==z.size()
                && meta["assist_experiment"]=="Benefit" && meta["dtof_returns"]==2
                && meta["depth_unit"]=="camera-Z_m_float32" && s->depthSdk()->userStopped();
            last=frame;
            if (frame==1 || frame==25 || frame%200==0) describe();
            if (!valid || !measuring || watch.elapsed()>=durationMs) return;
            const auto fit=meta["assist_fusion"].toObject();
            const int direct=fit["accepted_pixels"].toInt(-1), extra=fit["derived_pixels"].toInt(-1);
            valid &= fit["surface_policy"]=="surface_v1" && fit["surface_sha256"].toString().size()==64
                && direct>=0 && extra>=0 && direct+extra<=640*480
                && fit["second_pixels"].toInt(-1)>=0 && fit["second_pixels"].toInt()<=direct
                && fit["dtof_corrected"].toBool()==(direct+extra>0);
            derived+=extra;
            ++delivered;
            if (flags) ++warnings;
            if (fit["second_pixels"].toInt()>0) ++second;
            if (fit["accepted_pixels"].toInt()>0) ++applied;
            if (z!=prior) ++changed;
        });
    canvas->performanceFramePainted=[&](const QJsonObject &meta){
        const auto frame=meta["frame_id"].toInteger();
        if (frame<=painted) return;
        painted=frame;
        const auto elapsed=measuring ? watch.elapsed() : -1;
        if (elapsed>=0 && elapsed<durationMs) { ++drawn; ++bins[int(elapsed/10000)]; }
    };
    const auto fail=QObject::connect(s,&RvSessionController::hostInferenceUnavailable,w,
        [&](const QString &what,const QString &why){note(what+" "+why);valid=false;});
    const bool handoff=qEnvironmentVariable("DCTS_ALLOW_SAVED_TOF_SWITCH")=="1";
    qint64 boardFrames=0;
#if !defined(DCTS_CUSTOMER_BUILD)
    const auto board=QObject::connect(s,&RvSessionController::depthFrameReady,w,[&]{++boardFrames;});
    if (handoff) {
        if (s->deviceProfile().serial!=qEnvironmentVariable("DCTS_LIVE_SERIAL")
            || !wait([&]{return !s->busy() && m->isEnabled();},5000)
            || !select(RvSessionController::Native48ExtendedIntegrationScheme)) return 5;
        s->start();
        if (!wait([&]{return boardFrames>=3 && m->isEnabled() && !s->busy();},35000)) {
            note("SDK start failed "+s->detailText());
            s->stop();
            wait([&]{return s->userStopped()&&!s->busy();},30000);
            QObject::disconnect(conn);
            QObject::disconnect(fail);
            QObject::disconnect(board);
            canvas->performanceFramePainted={};
            return 6;
        }
        note("SDK native stream ready");
    }
#endif
    bool ok=wait([&]{return !s->busy() && m->isEnabled();},5000)
        && select(RvSessionController::BenefitScheme) && s->benefitSelected()
        && !reset->parentWidget()->isEnabled() && s->tofProjectionOffset().isNull();
    s->setTofProjectionOffset({4,7});
    ok &= s->tofProjectionOffset().isNull();
    note(QString("selected=%1 start=%2").arg(ok).arg(start->isEnabled()));
    if (ok && s->userStopped()) start->click();
    ok = ok && wait([&]{return !valid || last>110 || (painted>0 && mono->isEnabled());},100000) && valid && painted>0 && mono->isEnabled();
    describe();
    if (ok) {
        mono->click();
        const auto beforeMono=painted;
        ok=s->monocularDisplay() && wait([&]{return painted>beforeMono+3 && canvas->hasRenderableFrame();},2500);
        mono->click();
        ok &= !s->monocularDisplay();
        const auto warm=painted;
        ok &= wait([&]{return painted>warm+15;},4500);
    }
    if (ok) {
        note("measuring");
        watch.start();measuring=true;
        wait([&]{return watch.elapsed()>=durationMs || !valid;},durationMs+1000);
        measuring=false;
        // Render one matching pair from the actual Qt canvas, on the same colour scale.
        const auto id=last;
        canvas->setDynamicColoring(false);
        const auto image=canvas->presentationImage();
        s->setMonocularDisplay(true);
        const auto before=canvas->presentationImage();
        s->setMonocularDisplay(false);
        ok &= last==id && !image.isNull() && !before.isNull() && image.size()==before.size()
            && image.save(path+".depth.png") && before.save(path+".mono.png");
        note(QString("comparison=%1 scale_m=%2..%3").arg(id).arg(canvas->displayMinimum()).arg(canvas->displayMaximum()));
        QStringList windows;
        for (int count : bins) windows << QString::number(count);
        note(QString("duration_s=%1 warnings=%2").arg(seconds).arg(warnings));
        note(QString("frames=%1 painted=%2 windows=%3 applied=%4 second=%5 changed=%6")
            .arg(delivered).arg(drawn).arg(windows.join(',')).arg(applied).arg(second).arg(changed));
        note(QString("surface_v1 derived_pixels=%1").arg(derived));
        ok &= applied>=15*seconds && changed>0 && drawn>=15*seconds;
    }
    describe();
    QObject::disconnect(conn);
    canvas->performanceFramePainted={};
#if !defined(DCTS_CUSTOMER_BUILD)
    if (handoff && ok && valid) {
        const auto previous=boardFrames;
        ok=select(RvSessionController::Native48ExtendedIntegrationScheme)
            && wait([&]{return !s->benefitSelected() && boardFrames>=previous+3;},50000);
        note(ok ? "SDK native stream resumed" : "SDK restart failed "+s->detailText());
    }
    QObject::disconnect(board);
#endif
    s->stop();
    ok &= wait([&]{return !s->benefitActive() && !s->busy();},60000);
    ok &= s->userStopped() && !canvas->hasFrame() && (s->benefitSelected() || s->tofProjectionOffset()==old);
    if (s->benefitSelected() && !s->benefitActive()) {
        ok &= select(RvSessionController::Native48ExtendedIntegrationScheme)
            && !s->benefitSelected() && s->tofProjectionOffset()==old;
    }
    QObject::disconnect(fail);
    note(ok && valid ? "PASS" : "FAIL "+s->assistDepthInfoText());
    return ok && valid ? 0 : 1;
}
