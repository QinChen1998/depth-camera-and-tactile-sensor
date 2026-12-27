#pragma once

#include <QString>

namespace AppSettings {
QString configurationDirectory();
void configureSettings(const QString &directory, bool seedDefaults, bool importOriginal = false);
} // namespace AppSettings
