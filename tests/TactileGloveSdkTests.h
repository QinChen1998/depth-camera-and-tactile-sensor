#pragma once
#include <QString>
#include <functional>
void checkTactileGloveSdk(const std::function<void(const QString &, bool)> &check, const QString &report);
