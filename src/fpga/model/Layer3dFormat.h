// Layer3dFormat - разрядность полей 3D-вида, масштабы и преобразования в формат ПЛИС.

#pragma once

#include "BitParser.h"
#include <QRegularExpression>
#include <QtGlobal>
#include <cmath>

// docs/Схема параметров 3Д вид.jpg. Бит 0 передаётся в младшем бите первого байта.
namespace Layer3dFormat {
constexpr int enableOffset = 0;
constexpr int sideOffset = 1; // 0 — слева, 1 — справа
constexpr int xOffset = 2;
constexpr int yOffset = 21;
constexpr int courseOffset = 40;
constexpr int heightOffset = 59;
constexpr int coordinateBits = 19;
constexpr int courseBits = 19;
constexpr int heightBits = 17;
constexpr int screenYOffset = 76;
constexpr int screenYBits = 10;
constexpr int paddingOffset = 86;
constexpr int paddingBits = 66;
constexpr int payloadBytes = 19;
constexpr int hexLength = payloadBytes * 2;
constexpr int coordinateFractionBits = 6;
constexpr int coordinateUnitsPerPoint = 1 << coordinateFractionBits;
constexpr double metersPerPoint = 32.0;
constexpr int minPosition = 0;
constexpr int maxPosition = 8191; // предел рабочей области, включая дробное перемещение
constexpr int maxCoordinateRaw = (1 << coordinateBits) - 1;
constexpr int minScreenY = 0;
constexpr int maxScreenY = (1 << screenYBits) - 1;
constexpr int defaultScreenY = 1023;
constexpr double defaultHeight = 16000.0;
constexpr double defaultCourse = 45.0;
constexpr int courseTurn = 1 << courseBits;
constexpr double courseScale = courseTurn / 360.0;
constexpr int heightUnitsPerMeter = 4;
constexpr int minHeightRaw = -(1 << (heightBits - 1));
constexpr int maxHeightRaw = (1 << (heightBits - 1)) - 1;
constexpr double minHeight = minHeightRaw / double(heightUnitsPerMeter);
constexpr double maxHeight = maxHeightRaw / double(heightUnitsPerMeter);
constexpr double heightStep = 1.0 / heightUnitsPerMeter;

inline bool isValidInit(const QString &hex)
{
    static const QRegularExpression pattern(QStringLiteral("^[0-9A-Fa-f]{38}$"));
    if (hex.size() != hexLength || !pattern.match(hex).hasMatch()) return false;
    for (int bit = paddingOffset; bit < payloadBytes * 8; bit += 32)
        if (BitParser::extract(hex, bit, qMin(32, payloadBytes * 8 - bit))) return false;
    return true;
}

// Сохраняем исходную точность пяти полей старого init, отбрасываем весь старый резерв.
inline QString upgradeLegacyInit(const QString &old, bool left)
{
    static const QRegularExpression pattern(QStringLiteral("^[0-3][0-9A-Fa-f]{37}$"));
    if (old.size() != hexLength || !pattern.match(old).hasMatch()) return {};
    QString hex(hexLength, '0');
    BitParser::inject(hex, enableOffset, 1, 1);
    BitParser::inject(hex, sideOffset, 1, !left);
    for (int bit = xOffset; bit < paddingOffset; bit += 32) {
        const int size = qMin(32, paddingOffset - bit);
        BitParser::inject(hex, bit, size, BitParser::extract(old, bit - xOffset, size));
    }
    return hex;
}

// Как Python round(): ровная половина округляется к четному независимо от режима процессора.
inline qint64 roundRaw(double value)
{
    const double lower = std::floor(value);
    const double fraction = value - lower;
    return qint64(lower + (fraction > 0.5 || (fraction == 0.5 && std::fmod(lower, 2.0) != 0.0)));
}
inline double normalizedCourse(double degrees)
{
    double result = std::fmod(degrees, 360.0);
    return result < 0 ? result + 360.0 : result;
}
inline quint32 courseToRaw(double degrees)
{
    if (!qIsFinite(degrees)) return 0;
    if (std::abs(degrees) > 1e12) degrees = normalizedCourse(degrees);
    return quint32(roundRaw(degrees * courseScale)) & (courseTurn - 1);
}
inline quint32 heightToRaw(double meters)
{
    if (!qIsFinite(meters)) return 0;
    return quint32(roundRaw(qBound(minHeight, meters, maxHeight) * heightUnitsPerMeter)) & ((1 << heightBits) - 1);
}
inline quint32 positionToRaw(double points)
{
    if (!qIsFinite(points)) return 0;
    return quint32(roundRaw(qBound(double(minPosition), points, double(maxPosition)) * coordinateUnitsPerPoint));
}
inline double movementInPoints(double speedKmh, double seconds)
{
    return speedKmh / 3.6 * seconds / metersPerPoint;
}
// Переход через край рабочей области сохраняет дробный остаток перемещения.
// Ручной ввод и XML по-прежнему ограничены диапазоном 0…8191.
inline double wrappedPosition(double points)
{
    if (!qIsFinite(points)) return minPosition;
    if (points >= minPosition && points <= maxPosition) return points;
    double result = std::fmod(points, double(maxPosition - minPosition));
    return result < 0 ? result + maxPosition : result;
}
static_assert(enableOffset + 1 == sideOffset && sideOffset + 1 == xOffset);
static_assert(xOffset + coordinateBits == yOffset);
static_assert(yOffset + coordinateBits == courseOffset);
static_assert(courseOffset + courseBits == heightOffset);
static_assert(heightOffset + heightBits == screenYOffset);
static_assert(screenYOffset + screenYBits == paddingOffset);
static_assert(paddingOffset + paddingBits == payloadBytes * 8);
}
