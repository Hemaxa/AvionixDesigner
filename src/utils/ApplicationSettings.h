// ApplicationSettings - единое хранилище настроек и отдельный профиль для проверок.

#pragma once

#include <QSettings>

namespace ApplicationSettings {
inline constexpr int defaultFpgaParameterArraySize = 200;
inline constexpr int maximumFpgaParameterArraySize = 65536;

inline QSettings create()
{
    // По умолчанию сохраняется штатное хранилище приложения. Явный путь нужен
    // автоматическим проверкам и экспорту без окна, чтобы не читать профиль пользователя.
    const QString path = qEnvironmentVariable("AVIONIX_SETTINGS_FILE");
    if (path.isEmpty()) return QSettings(QStringLiteral("Avionix"), QStringLiteral("Designer"));
    return QSettings(path, QSettings::IniFormat);
}

inline int fastMoveStep()
{
    return qBound(1, create().value("editor/fastMoveStep", 10).toInt(), 10000);
}

// Возможности целевой ПЛИС. Значения общие для всех проектов; адрес маски
// в текущем протоколе имеет 16 бит независимо от настроенной ёмкости банка.
inline int fpgaParameterArraySize()
{
    return qBound(1, create().value("fpga/parameterArraySize", defaultFpgaParameterArraySize).toInt(),
                  maximumFpgaParameterArraySize);
}

inline int staticGroupPixels()
{
    return qBound(1, create().value("fpga/staticGroupPixels", 65536).toInt(), 65536);
}

inline int staticGroupElements()
{
    return qBound(1, create().value("fpga/staticGroupElements", 8).toInt(), 65536);
}

inline int symbolPixels()
{
    return qBound(1, create().value("fpga/symbolPixels", 65536).toInt(), 65536);
}
}
