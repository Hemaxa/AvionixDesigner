#include "EngineScaleObject.h"
#include "BitParser.h"
#include "fpga/model/EngineScaleFormat.h"
#include <cmath>

QStringList EngineScaleObject::captions()
{
    return {QStringLiteral("Без подписи"), QStringLiteral("НОМ"), QStringLiteral("ВЗЛ"), QStringLiteral("КР"), QStringLiteral("НФМ"), QStringLiteral("МГ")};
}

QSharedPointer<BaseObject> EngineScaleObject::clone() const
{
    auto copy = QSharedPointer<EngineScaleObject>::create();
    copy->enabled = enabled; copy->x = x; copy->y = y; copy->engineCount = engineCount;
    copy->caption = caption; copy->engineEnabled = engineEnabled; copy->values = values;
    copyEditorStateTo(*copy);
    return copy;
}

void EngineScaleObject::parse(const QString &hex, const ParamSchema &schema)
{
    auto field = [&](const QString &name) { const auto f = schema.value(name); return BitParser::extract(hex, f.offset, f.size); };
    enabled = field("enable"); engineCount = int(field("engine_count")) + 1;
    x = field("panel_x"); y = field("panel_y"); caption = field("caption");
    const auto mask = field("engine_mask");
    for (int i = 0; i < 4; ++i) {
        engineEnabled[i] = mask & (1u << i);
        values[i] = field(QStringLiteral("engine_%1").arg(i + 1)) * 100.0 / 255.0;
    }
}

bool EngineScaleObject::hasValidParameters() const
{
    if (!std::isfinite(x) || !std::isfinite(y) || x < 0 || x > 4095 || y < 0 || y > 4095
        || engineCount < 1 || engineCount > 4 || caption < 0 || caption > 5) return false;
    for (double value : values) if (!std::isfinite(value) || value < 0 || value > 100) return false;
    return true;
}

QMap<QString, quint32> EngineScaleObject::serializeParams() const
{
    if (!hasValidParameters()) return {};
    quint32 mask = 0;
    for (int i = 0; i < engineCount; ++i) if (engineEnabled[i]) mask |= 1u << i;
    QMap<QString, quint32> params{{"enable", enabled}, {"engine_count", quint32(engineCount - 1)}, {"engine_mask", mask},
        {"panel_x", ScaleFormat::coordinate(x)}, {"panel_y", ScaleFormat::coordinate(y)}, {"caption", quint32(caption)}};
    for (int i = 0; i < 4; ++i) params.insert(QStringLiteral("engine_%1").arg(i + 1), EngineScaleFormat::value(values[i]));
    return params;
}

QList<QPair<QString, QString>> EngineScaleObject::getProperties() const
{
    QList<QPair<QString, QString>> props{{"Включен", enabled ? "да" : "нет"}, {"X", QString::number(x, 'g', 12)},
        {"Y", QString::number(y, 'g', 12)}, {"Количество двигателей", QString::number(engineCount)}, {"Режим тяги", captions().value(caption)}};
    for (int i = 0; i < engineCount; ++i) {
        props.append({QStringLiteral("Двигатель %1: Видимость").arg(i + 1), engineEnabled[i] ? "да" : "нет"});
        props.append({QStringLiteral("Двигатель %1: Тяга (%)").arg(i + 1), QString::number(values[i], 'g', 12)});
    }
    return props;
}

bool EngineScaleObject::setObjectProperty(const QString &name, const QString &value)
{
    auto boolean = [&]() { return value.trimmed() == "да" || value.trimmed() == "1" || value.trimmed().toLower() == "true"; };
    bool ok = false;
    const double number = value.toDouble(&ok);
    if (name == "Включен") enabled = boolean();
    else if (name == "Режим тяги") {
        const int index = captions().indexOf(value);
        if (index < 0) return false;
        caption = index;
    } else if (name == "X" || name == "Y") {
        if (!ok || !std::isfinite(number) || number < 0 || number > 4095) {
            setValidationMessage(tr("Координата должна быть в диапазоне 0…4095.")); return false;
        }
        (name == "X" ? x : y) = ScaleFormat::roundEven(number);
    } else if (name == "Количество двигателей") {
        if (!ok || number < 1 || number > 4 || std::floor(number) != number) return false;
        engineCount = int(number);
    } else {
        bool found = false;
        for (int i = 0; i < engineCount; ++i) {
            if (name == QStringLiteral("Двигатель %1: Видимость").arg(i + 1)) { engineEnabled[i] = boolean(); found = true; break; }
            if (name == QStringLiteral("Двигатель %1: Тяга (%)").arg(i + 1)) {
                if (!ok || !std::isfinite(number) || number < 0 || number > 100) {
                    setValidationMessage(tr("Тяга должна быть в диапазоне 0…100%.")); return false;
                }
                values[i] = number; found = true; break;
            }
        }
        if (!found) return false;
    }
    emit changed(); return true;
}

QRectF EngineScaleObject::getBoundingRect() const
{
    return QRectF(ScaleFormat::coordinate(x), ScaleFormat::coordinate(y), EngineScaleFormat::width, EngineScaleFormat::height);
}

void EngineScaleObject::moveBy(double dx, double dy)
{
    if (!std::isfinite(dx) || !std::isfinite(dy)) return;
    x = qBound(0.0, x + dx, 4095.0); y = qBound(0.0, y + dy, 4095.0); emit changed();
}

void EngineScaleObject::draw(QPainter &painter)
{
    if (!enabled || !hasValidParameters()) return;
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing, false);
    painter.translate(ScaleFormat::coordinate(x), ScaleFormat::coordinate(y));
    painter.scale(EngineScaleFormat::previewScale, EngineScaleFormat::previewScale);
    const QColor green("#9fc342"), yellow("#e8cc45"), white("#dddddd");
    constexpr int top = 26, bottom = EngineScaleFormat::drawingHeight - 8;
    const double spacing = 32.0 / engineCount;
    painter.setPen(QPen(green, 2));
    for (int i = 0; i <= engineCount; ++i) painter.drawLine(QPointF(5 + i * spacing, top), QPointF(5 + i * spacing, bottom));
    painter.drawLine(5, top, 37, top); painter.drawLine(5, bottom, 37, bottom);
    QFont font(QStringLiteral("Arial")); font.setPixelSize(14); painter.setFont(font); painter.setPen(white);
    if (caption) painter.drawText(QRect(3, 5, 37, 19), Qt::AlignCenter, captions()[caption]);
    for (int i = 0; i < engineCount; ++i) {
        if (!engineEnabled[i]) continue;
        const double left = 5 + i * spacing;
        const double level = EngineScaleFormat::value(values[i]) / 255.0;
        const double marker = bottom - level * (bottom - top);
        painter.setPen(QPen(yellow, 3)); painter.drawLine(QPointF(left + 1, marker), QPointF(left + spacing - 1, marker));
        painter.setPen(QPen(white, 1)); painter.drawRect(QRectF(left + 1, 0, qMax(2.0, spacing - 3), 3));
    }
    painter.restore();
}
