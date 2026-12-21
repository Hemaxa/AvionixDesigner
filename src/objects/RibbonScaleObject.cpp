// RibbonScaleObject - объект аппаратной ленточной шкалы.

#include "RibbonScaleObject.h"
#include "ProportionalResize.h"

#include "BitParser.h"
#include "fpga/model/SpeedScaleFormat.h"
#include "fpga/model/ScaleFormat.h"
#include <cmath>

RibbonScaleObject::RibbonScaleObject(QObject *parent) : BaseObject(parent)
{
    for (const auto &field : SpeedScaleFormat::fields()) speed.insert(field.key, field.initial);
}

namespace {
quint32 quantize(double value)
{
    // Python round(), также для полного unsigned Q16.16 (не помещается в int).
    const double lower = std::floor(value), fraction = value - lower;
    return quint32(lower + (fraction > .5 || (fraction == .5 && std::fmod(lower, 2.) != 0.)));
}
}

bool RibbonScaleObject::hasValidParameters() const
{
    if (!hardwareParameters) return true;
    for (const auto &f : SpeedScaleFormat::fields()) {
        const double value = f.key == "enable" ? double(enabled) : speed.value(f.key, f.initial);
        if (!std::isfinite(value) || value < f.minimum || value > f.maximum
            || (f.factor == 1 && value != std::floor(value))) return false;
    }
    return true;
}

QStringList RibbonScaleObject::propertyChoices(const QString &name)
{
    if (name == "Настройка шкалы") return {"Устаревшая геометрия", "По Python (450 бит)"};
    for (const auto &f : SpeedScaleFormat::fields()) if (f.title == name) return f.choices;
    return {};
}

QStringList RibbonScaleObject::serializeWords() const
{
    if (!hardwareParameters || !hasValidParameters()) return {};
    QString full(113, '0');
    const auto values = serializeParams();
    for (const auto &f : SpeedScaleFormat::fields()) BitParser::inject(full, f.offset, f.bits, values.value(f.key));
    QStringList words;
    for (int w = 0; w < 3; ++w) {
        QString word(38, '0');
        for (int bit = 0; bit < 150; ++bit) BitParser::inject(word, bit, 1, BitParser::extract(full, w * 150 + bit, 1));
        words.append(word);
    }
    return words;
}

bool RibbonScaleObject::parseWords(const QStringList &words)
{
    if (words.size() != 3) return false;
    QString full(113, '0');
    for (int w = 0; w < 3; ++w)
        for (int bit = 0; bit < 150; ++bit) BitParser::inject(full, w * 150 + bit, 1, BitParser::extract(words[w], bit, 1));
    auto candidate = QSharedPointer<RibbonScaleObject>::create();
    candidate->hardwareParameters = true;
    for (const auto &f : SpeedScaleFormat::fields()) candidate->speed[f.key] = BitParser::extract(full, f.offset, f.bits) / f.factor;
    candidate->enabled = candidate->speed.value("enable") != 0;
    if (!candidate->hasValidParameters()) return false;
    // Проверяем все резервные биты, в том числе разрыв между словами и поля меток.
    const auto canonical = candidate->serializeWords();
    for (int i = 0; i < 3; ++i) if (canonical[i].compare(words[i], Qt::CaseInsensitive) != 0) return false;
    speed = candidate->speed; enabled = candidate->enabled; hardwareParameters = true;
    return true;
}

void RibbonScaleObject::parse(const QString &hexInit, const ParamSchema &schema)
{
    hardwareParameters = false;
    if (schema.contains("enable"))
        enabled = BitParser::extract(hexInit, schema["enable"].offset, schema["enable"].size) != 0;
    if (schema.contains("color"))
        color = BitParser::parseColor(BitParser::extract(hexInit, schema["color"].offset, schema["color"].size));
    if (schema.contains("left"))
        left = BitParser::extract(hexInit, schema["left"].offset, schema["left"].size);
    if (schema.contains("right"))
        right = BitParser::extract(hexInit, schema["right"].offset, schema["right"].size);
    if (schema.contains("top"))
        top = BitParser::extract(hexInit, schema["top"].offset, schema["top"].size);
    if (schema.contains("bottom"))
        bottom = BitParser::extract(hexInit, schema["bottom"].offset, schema["bottom"].size);
    if (schema.contains("width"))
        lineWidth = static_cast<int>(BitParser::extract(hexInit, schema["width"].offset, schema["width"].size)) + 1;
    if (schema.contains("period"))
        period = qMax(1, static_cast<int>(BitParser::extract(hexInit, schema["period"].offset, schema["period"].size)));
    if (schema.contains("ystart"))
        yStart = BitParser::extract(hexInit, schema["ystart"].offset, schema["ystart"].size);
}

void RibbonScaleObject::draw(QPainter &painter)
{
    if (hardwareParameters) {
        if (!enabled || !hasValidParameters()) return;
        // RTL шкалы скорости не приложен: геометрия предпросмотра приближённая.
        painter.save();
        painter.translate(speed.value("x"), speed.value("y"));
        painter.setClipRect(QRectF(0, 0, 101, 463));
        painter.setOpacity(painter.opacity() * speed.value("alpha") / 255.);
        painter.fillRect(QRectF(0, 0, 70, 463), QColor(30, 35, 40));
        painter.setPen(QPen(QColor("#D3D3D3"), 1));
        QFont font("Arial"); font.setPixelSize(13); painter.setFont(font);
        const double current = quantize(speed.value("cur") * 16) / 16.;
        constexpr double pixelsPerUnit = 2.;
        for (int value = qMax(0, int(current - 120) / 10 * 10); value <= qMin(1800, int(current + 120)); value += 10) {
            const double y = 231 - (value - current) * pixelsPerUnit;
            painter.drawLine(QPointF(value % 20 ? 58 : 50, y), QPointF(69, y));
            if (value % 20 == 0) painter.drawText(QRectF(2, y - 9, 44, 18), Qt::AlignRight | Qt::AlignVCenter, QString::number(value));
        }
        if (speed.value("ext")) {
            const QStringList keys{"tgt", "vmin", "vmax", "v1", "vr", "v2", "vt", "fl"};
            const QStringList names{"З", "MIN", "MAX", "1", "R", "2", "T", "F"};
            for (int i = 0; i < keys.size(); ++i) {
                const int state = int(speed.value("st_" + keys[i]));
                if (!state) continue;
                painter.setPen(state == 3 ? Qt::red : state == 2 ? Qt::yellow : Qt::cyan);
                const double y = 231 - (speed.value(keys[i]) - current) * pixelsPerUnit;
                painter.drawLine(QPointF(70, y), QPointF(80, y));
                painter.drawText(QRectF(79, y - 9, 22, 18), Qt::AlignVCenter, names[i]);
            }
            if (speed.value("trend") && speed.value("predv")) {
                painter.setPen(QPen(Qt::magenta, 2));
                painter.drawLine(QPointF(73, 231), QPointF(73, 231 - (speed.value("pred") - current) * pixelsPerUnit));
            }
        }
        painter.fillRect(QRectF(0, 217, 69, 28), Qt::black);
        painter.setPen(Qt::white); painter.drawRect(QRectF(0, 217, 69, 28));
        painter.drawText(QRectF(1, 217, 66, 28), Qt::AlignCenter, QString::number(current, 'f', 0));
        if (speed.value("lmode") && speed.value("lstate")) {
            painter.setPen(speed.value("lstate") == 3 ? Qt::red : speed.value("lstate") == 2 ? Qt::yellow : Qt::white);
            const QString text = speed.value("lstate") == 3 ? "FAIL" : speed.value("lmode") == 1
                ? QString("M %1").arg(speed.value("cmach"), 0, 'f', 2) : QString("GS %1").arg(speed.value("gs"), 0, 'f', 0);
            painter.drawText(QRectF(0, 443, 101, 20), Qt::AlignCenter, text);
        }
        if (speed.value("air")) {
            painter.setPen(QPen(speed.value("air") == 1 ? Qt::yellow : Qt::red, 3));
            painter.drawLine(1, 1, 68, 442); painter.drawLine(68, 1, 1, 442);
        }
        painter.restore();
        return;
    }
    if (!enabled)
        return;

    const QRectF bounds = getBoundingRect();
    if (bounds.isEmpty())
        return;

    painter.save();
    painter.setClipRect(bounds);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);

    const double step = qMax(1, period);
    double firstY = yStart;
    while (firstY > top) {
        firstY -= step;
    }
    while (firstY + step <= top) {
        firstY += step;
    }

    for (double y = firstY; y <= bottom + lineWidth; y += step) {
        painter.drawRect(QRectF(left, y - lineWidth / 2.0, qMax(1.0, right - left), lineWidth));
    }

    painter.restore();
}

QString RibbonScaleObject::getTypeName() const
{
    return "SpeedScale";
}

QString RibbonScaleObject::getDisplayName() const
{
    return "Шкала скорости";
}

QList<QPair<QString, QString>> RibbonScaleObject::getProperties() const
{
    if (hardwareParameters) {
        QList<QPair<QString, QString>> props;
        for (const auto &f : SpeedScaleFormat::fields()) {
            const double value = f.key == "enable" ? double(enabled) : speed.value(f.key, f.initial);
            props.append({f.title, f.choices.isEmpty() ? QString::number(value, 'g', 12) : f.choices.value(int(value))});
        }
        return props;
    }
    return {
        {"Включен", enabled ? "да" : "нет"},
        {"Left", QString::number(left, 'f', 1)},
        {"Right", QString::number(right, 'f', 1)},
        {"Top", QString::number(top, 'f', 1)},
        {"Bottom", QString::number(bottom, 'f', 1)},
        {"Цвет", color.name()},
        {"Ширина риски", QString::number(lineWidth)},
        {"Период", QString::number(period)},
        {"Y start", QString::number(yStart, 'f', 1)},
        {"Настройка шкалы", "Устаревшая геометрия"}
    };
}

QRectF RibbonScaleObject::getBoundingRect() const
{
    if (hardwareParameters) return QRectF(speed.value("x"), speed.value("y"), 101, 463);
    return QRectF(left, top, qMax(1.0, right - left), qMax(1.0, bottom - top));
}

void RibbonScaleObject::moveBy(double dx, double dy)
{
    if (hardwareParameters) {
        if (!std::isfinite(dx) || !std::isfinite(dy)) return;
        speed["x"] = ScaleFormat::roundEven(qBound(0., speed.value("x") + dx, 1819.));
        speed["y"] = ScaleFormat::roundEven(qBound(0., speed.value("y") + dy, 617.));
        emit changed(); return;
    }
    left += dx;
    right += dx;
    top += dy;
    bottom += dy;
    yStart += dy;
    emit changed();
}

void RibbonScaleObject::resizeBy(int edgeFlags, double dx, double dy, bool proportional)
{
    if (hardwareParameters) return;
    const QRectF oldRect = getBoundingRect();
    const double oldHeight = qMax(1.0, oldRect.height());
    const double yRelative = (yStart - oldRect.top()) / oldHeight;

    if (proportional) {
        const auto rect = proportionalResizeRect(oldRect, edgeFlags, dx, dy).rect;
        left = rect.left(); right = rect.right(); top = rect.top(); bottom = rect.bottom();
        yStart = top + yRelative * rect.height();
        emit changed();
        return;
    }

    if (edgeFlags & 1) {
        left += dx;
    }
    if (edgeFlags & 2) {
        right += dx;
    }
    if (edgeFlags & 4) {
        top += dy;
    }
    if (edgeFlags & 8) {
        bottom += dy;
    }

    if (right <= left + 1.0)
        right = left + 1.0;
    if (bottom <= top + 1.0)
        bottom = top + 1.0;

    yStart = top + yRelative * qMax(1.0, bottom - top);
    emit changed();
}

bool RibbonScaleObject::setObjectProperty(const QString &name, const QString &value)
{
    if (name == "Настройка шкалы" && value == "По Python (450 бит)") {
        hardwareParameters = true;
        speed["x"] = ScaleFormat::roundEven(qBound(0., left, 1819.));
        speed["y"] = ScaleFormat::roundEven(qBound(0., top, 617.));
        emit changed(); return true;
    }
    if (hardwareParameters) {
        for (const auto &f : SpeedScaleFormat::fields()) {
            if (f.title != name) continue;
            bool ok = false;
            const double number = f.choices.isEmpty() ? value.toDouble(&ok) : f.choices.indexOf(value);
            if (!f.choices.isEmpty()) ok = number >= 0;
            if (!ok || !std::isfinite(number) || number < f.minimum || number > f.maximum
                || (f.factor == 1 && number != std::floor(number))) {
                setValidationMessage(tr("%1: допустимый диапазон %2…%3%4.").arg(name).arg(f.minimum, 0, 'g', 12).arg(f.maximum, 0, 'g', 12)
                                     .arg(f.factor == 1 ? tr(" (целое значение)") : QString()));
                return false;
            }
            if (f.key == "enable") enabled = number != 0;
            else speed[f.key] = number;
            emit changed(); return true;
        }
        return false;
    }
    bool ok = false;

    if (name == "Включен") {
        const QString normalized = value.trimmed().toLower();
        if (normalized == "да" || normalized == "yes" || normalized == "1" || normalized == "true") {
            enabled = true;
            ok = true;
        } else if (normalized == "нет" || normalized == "no" || normalized == "0" || normalized == "false") {
            enabled = false;
            ok = true;
        }
    } else if (name == "Left") {
        left = value.toDouble(&ok);
    } else if (name == "Right") {
        right = value.toDouble(&ok);
        if (ok)
            right = qMax(left + 1.0, right);
    } else if (name == "Top") {
        top = value.toDouble(&ok);
    } else if (name == "Bottom") {
        bottom = value.toDouble(&ok);
        if (ok)
            bottom = qMax(top + 1.0, bottom);
    } else if (name == "Цвет") {
        color = QColor(value);
        ok = color.isValid();
    } else if (name == "Ширина риски") {
        lineWidth = qBound(1, value.toInt(&ok), 16);
    } else if (name == "Период") {
        period = qMax(1, value.toInt(&ok));
    } else if (name == "Y start") {
        yStart = value.toDouble(&ok);
    }

    if (ok)
        emit changed();
    return ok;
}

QMap<QString, quint32> RibbonScaleObject::serializeParams() const
{
    if (hardwareParameters) {
        if (!hasValidParameters()) return {};
        QMap<QString, quint32> params;
        for (const auto &f : SpeedScaleFormat::fields())
            params.insert(f.key, quantize((f.key == "enable" ? double(enabled) : speed.value(f.key, f.initial)) * f.factor));
        return params;
    }
    return {
        {"enable", enabled ? 1u : 0u},
        {"color", BitParser::colorToBgr(color)},
        {"left", static_cast<quint32>(qMax(0, qRound(left)))},
        {"right", static_cast<quint32>(qMax(0, qRound(right)))},
        {"top", static_cast<quint32>(qMax(0, qRound(top)))},
        {"bottom", static_cast<quint32>(qMax(0, qRound(bottom)))},
        {"width", static_cast<quint32>(qBound(1, lineWidth, 16) - 1)},
        {"period", static_cast<quint32>(qBound(1, period, 255))},
        {"ystart", static_cast<quint32>(qMax(0, qRound(yStart)))}
    };
}

QSharedPointer<BaseObject> RibbonScaleObject::clone() const
{
    auto *clone = new RibbonScaleObject();
    clone->hardwareParameters = hardwareParameters; clone->speed = speed;
    clone->enabled = enabled;
    clone->color = color;
    clone->left = left;
    clone->right = right;
    clone->top = top;
    clone->bottom = bottom;
    clone->lineWidth = lineWidth;
    clone->period = period;
    clone->yStart = yStart;
    copyEditorStateTo(*clone);
    return QSharedPointer<BaseObject>(clone);
}
