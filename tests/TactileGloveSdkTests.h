#pragma once
#include <QByteArray>
#include <QString>
#include <functional>
void checkGloveRecordings(const std::function<void(const QString &, bool)> &check, const QByteArray &fixture);
void checkTactileGloveSdk(const std::function<void(const QString &, bool)> &check, const QString &report);
