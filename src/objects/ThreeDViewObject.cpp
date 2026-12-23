// ThreeDViewObject - область 3D-вида и положение самолета для ПЛИС.

#include "AppearanceManager.h"
#include "ThreeDViewObject.h"

#include "BitParser.h"
#include "AircraftPositionMapping.h"
#include "FpgaSchemaRegistry.h"
#include "ProjectManager.h"

#include <QFontMetricsF>
#include <QtMath>

namespace {
// Сначала рисуем в фиксированной системе координат, затем масштабируем весь вид.
// Так подписи не становятся непропорционально крупными на маленьком холсте.
constexpr double kReferenceSide = 768.0;
}

ThreeDViewObject::ThreeDViewObject(QObject *parent)
    : BaseObject(parent),
      m_markerRenderer(QStringLiteral(":/icons/icons/objects/aircraft-position-dot.svg"))
{
    setExportEnabled(true);
    BitParser::inject(m_initHex, Layer3dFormat::enableOffset, 1, 1);
    setLeftAnchored(false);
    BitParser::inject(m_initHex, Layer3dFormat::screenYOffset, Layer3dFormat::screenYBits, Layer3dFormat::defaultScreenY);
    BitParser::inject(m_initHex, Layer3dFormat::heightOffset, Layer3dFormat::heightBits, Layer3dFormat::heightToRaw(Layer3dFormat::defaultHeight));
    BitParser::inject(m_initHex, Layer3dFormat::courseOffset, Layer3dFormat::courseBits, Layer3dFormat::courseToRaw(Layer3dFormat::defaultCourse));
    setEditRestrictionHint(QStringLiteral("3D-вид закреплен у границы холста. Сторона выбирается в параметре «Положение»."));
}

void ThreeDViewObject::parse(const QString &hexInit, const ParamSchema &schema)
{
    Q_UNUSED(schema);
    m_initHex = hexInit.simplified().remove(QLatin1Char(' '))
        .rightJustified(Layer3dFormat::hexLength, QLatin1Char('0'))
        .right(Layer3dFormat::hexLength).toUpper();
    BitParser::inject(m_initHex, Layer3dFormat::paddingOffset, Layer3dFormat::paddingBits, 0);
}

void ThreeDViewObject::draw(QPainter &painter)
{
    if (!isEnabled()) return;
    const QRectF view = viewRect();
    if (view.isEmpty())
        return;

    const double scale = view.width() / kReferenceSide;
    const QRectF rect(QPointF(0, 0), view.size() / scale);
    painter.save();
    painter.translate(view.topLeft());
    painter.scale(scale, scale);
    painter.setRenderHint(QPainter::Antialiasing, true);

    painter.setPen(AppearanceManager::instance()->pen("pen.medium", AppearanceManager::instance()->color("border")));
    painter.setBrush(AppearanceManager::instance()->color("panel"));
    painter.drawRect(rect.adjusted(0.6, 0.6, -0.6, -0.6));

    painter.setClipRect(rect, Qt::IntersectClip);
    const QRectF worldMarker = aircraftMarkerRect();
    const QRectF marker((worldMarker.topLeft() - view.topLeft()) / scale,
                         worldMarker.size() / scale);
    if (m_markerRenderer.isValid())
        m_markerRenderer.render(&painter, marker);

    painter.setFont(annotationFont());
    const QFontMetricsF metrics(painter.font());
    const double availableWidth = rect.width() - 16.0;
    const QString coordinates = metrics.elidedText(
        AircraftPositionMapping::coordinateLabel(aircraftX(), aircraftY()),
        Qt::ElideRight, availableWidth - 12.0);
    const double labelWidth = qMin(availableWidth, metrics.horizontalAdvance(coordinates) + 12.0);
    const double labelHeight = metrics.height() + 8.0;
    const double left = qBound(rect.left() + 8.0, marker.center().x() - labelWidth * 0.5,
                               rect.right() - 8.0 - labelWidth);
    const double labelTop = marker.top() - labelHeight - 4.0;
    const QRectF label(left, labelTop < rect.top() + 4.0 ? marker.bottom() + 4.0 : labelTop,
                       labelWidth, labelHeight);
    painter.setPen(AppearanceManager::instance()->pen("pen.thin", AppearanceManager::instance()->color("border")));
    painter.setBrush(AppearanceManager::instance()->color("hover"));
    const double radius = AppearanceManager::instance()->number("aircraft.annotationRadius");
    painter.drawRoundedRect(label, radius, radius);
    painter.setPen(AppearanceManager::instance()->color("text"));
    painter.drawText(label, Qt::AlignCenter, coordinates);

    painter.restore();
}

QString ThreeDViewObject::getTypeName() const
{
    return QStringLiteral("ThreeDView");
}

QString ThreeDViewObject::getDisplayName() const
{
    return QStringLiteral("3D вид");
}

QList<QPair<QString, QString>> ThreeDViewObject::getProperties() const
{
    const QRectF rect = viewRect();
    return {
        {QStringLiteral("Включен"), isEnabled() ? QStringLiteral("да") : QStringLiteral("нет")},
        {QStringLiteral("Положение"), isLeftAnchored() ? QStringLiteral("Слева") : QStringLiteral("Справа")},
        {QStringLiteral("X"), QString::number(rect.x(), 'f', 1)},
        {QStringLiteral("Y"), QString::number(rect.y(), 'f', 1)},
        {QStringLiteral("Ширина"), QString::number(rect.width(), 'f', 1)},
        {QStringLiteral("Высота"), QString::number(rect.height(), 'f', 1)}
    };
}

QRectF ThreeDViewObject::getBoundingRect() const
{
    return viewRect();
}

bool ThreeDViewObject::contains(const QPointF &point) const
{
    Q_UNUSED(point);
    return false;
}

void ThreeDViewObject::moveBy(double dx, double dy)
{
    Q_UNUSED(dx);
    Q_UNUSED(dy);
}

void ThreeDViewObject::resizeBy(int edgeFlags, double dx, double dy, bool proportional)
{
    Q_UNUSED(proportional);
    Q_UNUSED(edgeFlags);
    Q_UNUSED(dx);
    Q_UNUSED(dy);
}

bool ThreeDViewObject::setObjectProperty(const QString &name, const QString &value)
{
    if (name == QStringLiteral("Включен")) {
        const auto text = value.trimmed().toLower();
        const bool enabled = text == "да" || text == "1" || text == "true" || text == "yes";
        if (!enabled && text != "нет" && text != "0" && text != "false" && text != "no") {
            setValidationMessage(QStringLiteral("Выберите «да» или «нет»."));
            return false;
        }
        BitParser::inject(m_initHex, Layer3dFormat::enableOffset, 1, enabled);
        emit changed();
        return true;
    }
    if (name == QStringLiteral("Положение")) {
        if (value == QStringLiteral("Слева") || value == QStringLiteral("Справа")) {
            setLeftAnchored(value == QStringLiteral("Слева"));
            emit changed();
            return true;
        }
        setValidationMessage(QStringLiteral("Выберите положение «Слева» или «Справа»."));
        return false;
    }
    setValidationMessage(QStringLiteral("Размеры 3D-вида определяются размером холста."));
    return false;
}

QMap<QString, quint32> ThreeDViewObject::serializeParams() const
{
    QMap<QString, quint32> params;
    const auto schema = FpgaSchemaRegistry::instance()->buildSchema(QStringLiteral("layer3d"));
    for (const QString &name : {QStringLiteral("enable"), QStringLiteral("side"),
                               QStringLiteral("x"), QStringLiteral("y"),
                               QStringLiteral("course"), QStringLiteral("height"),
                               QStringLiteral("yscreen")}) {
        const auto field = schema.value(name);
        params.insert(name, BitParser::extract(m_initHex, field.offset, field.size));
    }
    return params;
}

bool ThreeDViewObject::isEnabled() const
{
    return BitParser::extract(m_initHex, Layer3dFormat::enableOffset, 1) != 0;
}

bool ThreeDViewObject::isLeftAnchored() const
{
    return BitParser::extract(m_initHex, Layer3dFormat::sideOffset, 1) == 0;
}

void ThreeDViewObject::setLeftAnchored(bool left)
{
    BitParser::inject(m_initHex, Layer3dFormat::sideOffset, 1, !left);
}

double ThreeDViewObject::aircraftX() const
{
    return BitParser::extract(m_initHex, Layer3dFormat::xOffset, Layer3dFormat::coordinateBits)
        / double(Layer3dFormat::coordinateUnitsPerPoint);
}

double ThreeDViewObject::aircraftY() const
{
    return BitParser::extract(m_initHex, Layer3dFormat::yOffset, Layer3dFormat::coordinateBits)
        / double(Layer3dFormat::coordinateUnitsPerPoint);
}

double ThreeDViewObject::aircraftAltitude() const
{
    return BitParser::extractSigned(m_initHex, Layer3dFormat::heightOffset, Layer3dFormat::heightBits)
        / double(Layer3dFormat::heightUnitsPerMeter);
}

double ThreeDViewObject::aircraftCourse() const
{
    return BitParser::extract(m_initHex, Layer3dFormat::courseOffset, Layer3dFormat::courseBits)
        / Layer3dFormat::courseScale;
}

int ThreeDViewObject::aircraftScreenY() const
{
    return BitParser::extract(m_initHex, Layer3dFormat::screenYOffset, Layer3dFormat::screenYBits);
}

bool ThreeDViewObject::setAircraftState(double x, double y, double altitude, double course, int screenY)
{
    if (!qIsFinite(x) || !qIsFinite(y) || !qIsFinite(altitude) || !qIsFinite(course))
        return false;
    const QString previous = m_initHex;
    BitParser::inject(m_initHex, Layer3dFormat::xOffset, Layer3dFormat::coordinateBits, Layer3dFormat::positionToRaw(x));
    BitParser::inject(m_initHex, Layer3dFormat::yOffset, Layer3dFormat::coordinateBits, Layer3dFormat::positionToRaw(y));
    BitParser::inject(m_initHex, Layer3dFormat::heightOffset, Layer3dFormat::heightBits, Layer3dFormat::heightToRaw(altitude));
    BitParser::inject(m_initHex, Layer3dFormat::courseOffset, Layer3dFormat::courseBits, Layer3dFormat::courseToRaw(course));
    BitParser::inject(m_initHex, Layer3dFormat::screenYOffset, Layer3dFormat::screenYBits,
                      qBound(Layer3dFormat::minScreenY, screenY, Layer3dFormat::maxScreenY));
    return previous != m_initHex;
}

QString ThreeDViewObject::serializeInit() const
{
    return m_initHex;
}

QRectF ThreeDViewObject::aircraftMarkerRect() const
{
    const QRectF view = viewRect();
    const double scale = view.width() / kReferenceSide;
    const QRectF rect(QPointF(0, 0), view.size() / scale);
    const QRectF inner = rect.adjusted(2, 2, -2, -2);
    const double size = 24.0;
    const QPointF center = AircraftPositionMapping::center(inner, aircraftX(), aircraftY(), size);
    return QRectF(view.topLeft() + (center - QPointF(size * 0.5, size * 0.5)) * scale,
                  QSizeF(size * scale, size * scale));
}

QFont ThreeDViewObject::annotationFont() const
{
    return AppearanceManager::instance()->font("aircraft.annotation", QFont());
}

QRectF ThreeDViewObject::viewRect() const
{
    auto *project = ProjectManager::instance();
    const double canvasW = qMax(1, project->getCanvasWidth());
    const double canvasH = qMax(1, project->getCanvasHeight());
    const double side = qMin(canvasW, canvasH);
    return QRectF(isLeftAnchored() ? 0.0 : canvasW - side, 0.0, side, canvasH);
}

QSharedPointer<BaseObject> ThreeDViewObject::clone() const
{
    auto *clone = new ThreeDViewObject();
    clone->m_initHex = m_initHex;
    copyEditorStateTo(*clone);
    return QSharedPointer<BaseObject>(clone);
}
