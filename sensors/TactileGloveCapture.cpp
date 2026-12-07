#include "TactileGloveWidget.h"
#include <QComboBox>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QtConcurrentRun>

namespace {
QByteArray probe(const QString &program, const QStringList &arguments)
{
    QProcess process;
    process.setProcessChannelMode(QProcess::MergedChannels);
    process.start(program, arguments, QIODevice::ReadOnly);
    if (!process.waitForFinished(3500)) {
        process.kill();
        process.waitForFinished(1000);
        return {};
    }
    return process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0
        ? process.readAllStandardOutput().trimmed() : QByteArray{};
}

QString systemPython()
{
    QStringList candidates;
    const auto aliases = QDir(QDir::fromNativeSeparators(qEnvironmentVariable("LOCALAPPDATA"))).filePath("Microsoft/WindowsApps");
    const auto add = [&](QString path) {
        path = QDir::cleanPath(QDir::fromNativeSeparators(path.remove('"')));
        const QFileInfo file(path);
        // The generic WindowsApps python.exe may open the Store on a PC with no Python.
        if (file.isAbsolute() && file.isFile() && file.absolutePath().compare(aliases, Qt::CaseInsensitive) != 0
            && !candidates.contains(path, Qt::CaseInsensitive)) candidates.append(path);
    };
    for (QString entry : qEnvironmentVariable("PATH").split(QDir::listSeparator(), Qt::SkipEmptyParts)) {
        const QDir dir(entry.remove('"'));
        if (!dir.isAbsolute()) continue;
        add(dir.filePath("python.exe"));
        add(dir.filePath("python3.exe"));
    }
    // PEP 514 registrations also cover installations which are absent from Explorer's PATH.
    for (auto root : {"HKEY_CURRENT_USER", "HKEY_LOCAL_MACHINE"}) {
        for (auto format : {QSettings::Registry64Format, QSettings::Registry32Format}) {
            QSettings registry(QString::fromLatin1(root) + "/Software/Python", format);
            for (const auto &vendor : registry.childGroups()) {
                registry.beginGroup(vendor);
                for (const auto &tag : registry.childGroups()) {
                    const auto key = tag + "/InstallPath/";
                    add(registry.value(key + "ExecutablePath").toString());
                    const auto dir = registry.value(key + "Default").toString();
                    if (!dir.isEmpty()) add(QDir(dir).filePath("python.exe"));
                }
                registry.endGroup();
            }
        }
    }
    const auto valid = [](const QString &path) {
        return probe(path, {"-I", "-S", "-B", "-c",
            "import ctypes,socket,sys; print(int(sys.version_info.major == 3 and sys.version_info[:2] >= (3,7)))"}) == "1";
    };
    for (const auto &path : candidates)
        if (valid(path)) return path;

    // The launcher can know about additional installations. Listing them never requests an install.
    const auto launcher = QStandardPaths::findExecutable("py.exe");
    if (!launcher.isEmpty()) {
        const auto previous = candidates.size();
        const auto listing = QString::fromLocal8Bit(probe(launcher, {"-0p"}));
        const QRegularExpression executable(R"rx(((?:[a-zA-Z]:[/\\]|\\\\)[^"\r\n]*?\.exe)"?\s*\*?\s*$)rx");
        for (const auto &line : listing.split('\n')) {
            const auto match = executable.match(line);
            if (match.hasMatch()) add(match.captured(1));
        }
        for (auto i = previous; i < candidates.size(); ++i)
            if (valid(candidates[i])) return candidates[i];
    }
    return {};
}
}

TactileGloveWidget::~TactileGloveWidget()
{
    m_captureRetry.stop();
    m_capture.disconnect(this);
    if (m_capture.state() != QProcess::NotRunning) {
        m_capture.closeWriteChannel();
        if (!m_capture.waitForFinished(1200)) {
            m_capture.kill();
            m_capture.waitForFinished(1000);
        }
    }
}

void TactileGloveWidget::enableLiveCapture()
{
    if (m_manageCapture || m_device->count() <= int(Source::Udp) || qEnvironmentVariable("RV_TEST_OFFLINE_ONLY") == "1")
        return;
    m_manageCapture = true;
    m_autoListen = true;
    QSettings settings;
    m_port->setValue(settings.value("tactileGlove/live/port", 45454).toInt());
    m_binding->setCurrentIndex(settings.value("tactileGlove/live/hand", 1).toInt() == 2 ? 2 : 1);
    m_device->setCurrentIndex(int(Source::Udp));
    m_capture.setProcessChannelMode(QProcess::MergedChannels);
    m_captureRetry.setSingleShot(true);
    connect(&m_pythonLookup, &QFutureWatcher<QString>::finished, this, [this] {
        if (!m_pythonLookup.isFinished() || m_socket.state() != QAbstractSocket::BoundState
            || m_capture.state() != QProcess::NotRunning) return;
        const auto python = m_pythonLookup.result();
        if (python.isEmpty()) {
            stopInput();
            displayInputError(tr("Python 3.7 or later was not found. Install Python 3, then click Listen."));
            return;
        }
        const QDir scripts(QCoreApplication::applicationDirPath() + "/TouchGloveRuntime");
        m_capture.setWorkingDirectory(scripts.path());
        m_capture.start(python, {"-I", "-S", "-B", "-u", scripts.filePath("capture.py"), QString::number(m_socket.localPort())});
    });
    connect(&m_captureRetry, &QTimer::timeout, this, &TactileGloveWidget::startCapture);
    connect(&m_capture, &QProcess::readyReadStandardOutput, this, &TactileGloveWidget::readCaptureStatus);
    connect(&m_capture, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            m_stoppingCapture = false;
            if (m_socket.state() == QAbstractSocket::BoundState) {
                m_captureStatus = tr("Cannot start glove capture: %1").arg(m_capture.errorString());
                updateStatus();
            }
        }
    });
    connect(&m_capture, &QProcess::finished, this, [this](int code, QProcess::ExitStatus) {
        const bool requestedStop = m_stoppingCapture;
        m_stoppingCapture = false;
        if (m_socket.state() != QAbstractSocket::BoundState) return;
        if (!requestedStop) {
            m_captureStatus = tr("Glove capture exited (%1). Retrying…").arg(code);
            updateStatus();
        }
        // A reconnect on a new port may arrive while the old reader is releasing its handles.
        m_captureRetry.start(requestedStop ? 0 : 3000);
    });
}

void TactileGloveWidget::closeLivePanel()
{
    if (!m_manageCapture) return;
    m_autoListen = true;
    if (source() == Source::Udp) stopInput();
}

void TactileGloveWidget::startCapture()
{
    if (!m_manageCapture || m_socket.state() != QAbstractSocket::BoundState
        || m_capture.state() != QProcess::NotRunning || m_pythonLookup.isRunning())
        return;
    const QDir runtime(QCoreApplication::applicationDirPath() + "/TouchGloveRuntime");
    if (!runtime.exists("capture.py") || !runtime.exists("touchglove_udp.py") || !runtime.exists("serial/serialwin32.py")) {
        stopInput();
        displayInputError(tr("Glove capture scripts are missing from %1.").arg(QDir::toNativeSeparators(runtime.path())));
        return;
    }
    m_captureStatus = tr("Starting glove capture…");
    m_pythonLookup.setFuture(QtConcurrent::run(systemPython));
}

void TactileGloveWidget::readCaptureStatus()
{
    while (m_capture.canReadLine()) {
        const auto line = QString::fromUtf8(m_capture.readLine()).trimmed();
        if (m_stoppingCapture || m_socket.state() != QAbstractSocket::BoundState) continue;
        if (line.startsWith("MISSING "))
            m_captureStatus = tr("Waiting for glove USB channels %1.").arg(line.mid(8));
        else if (line.startsWith("DUPLICATE "))
            m_captureStatus = tr("More than one glove reports USB channel %1.").arg(line.mid(10));
        else if (line.startsWith("SERIAL "))
            m_captureStatus = tr("Waiting for glove serial ports: %1").arg(line.mid(7));
        else if (line == "DISCONNECTED")
            m_captureStatus = tr("Glove disconnected. Waiting for reconnection…");
        else if (line == "READY")
            m_captureStatus.clear();
    }
    if (!m_stoppingCapture && m_socket.state() == QAbstractSocket::BoundState) updateStatus();
}
