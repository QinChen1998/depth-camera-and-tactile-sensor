#pragma once
#include <QString>
#include <functional>
class SensorMainWindow;
class LanguageManager;
void runMotionTests(SensorMainWindow &,LanguageManager &,const QString &,
                    const std::function<void(const QString &,bool)> &);
