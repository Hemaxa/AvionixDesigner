// BaseObject - базовый абстрактный класс для всех графических объектов.

#pragma once

#include <QObject>
#include <QPainter>
#include <QMap>
#include <QString>
#include <QDomElement>
#include <QSharedPointer>
#include <QPolygonF>
#include <optional>

// ParamInfo - смещение и ширина одного поля битовой схемы.
struct ParamInfo
{
    int offset; //смещение в битах
    int size; //размер в битах
};

// тип для схемы параметров
using ParamSchema = QMap<QString, ParamInfo>;

// BaseObject - базовый абстрактный класс для всех графических объектов.
class BaseObject : public QObject
{
    Q_OBJECT

public:
    // виртуальные методы должны быть переопределены в классах наследниках
    // объект знает, какие у него должны быть параметры, сам их читает и сам по ним себя отрисовывает

    explicit BaseObject(QObject *parent = nullptr) : QObject(parent) {}
    virtual ~BaseObject() = default;

    // Каждый конкретный тип сам копирует свои параметры и ресурсы.
    // QObject не копируется: у результата собственные сигналы и время жизни.
    virtual QSharedPointer<BaseObject> clone() const = 0;

    // виртуальный метод, который парсит основные параметры из HEX-строки
    virtual void parse(const QString &hexInit, const ParamSchema &schema) = 0;

    // виртуальный метод, который парсит дополнительные данные из XML-элемента
    virtual void parseExtraData(const QDomElement &element) { Q_UNUSED(element); }

    // виртуальный метод, который отрисовывает объект на холсте
    virtual void draw(QPainter &painter) = 0;

    // виртуальные геттеры для свойств объекта
    virtual QString getTypeName() const = 0; //возвращает тип объекта
    virtual QString getDisplayName() const { return getTypeName(); } //отображаемое имя для UI
    virtual QList<QPair<QString, QString>> getProperties() const = 0; //возвращает список свойств объекта
    // Числовые свойства допускают арифметические выражения в редакторе.
    virtual bool isNumericProperty(const QString &name) const
    {
        if (isRotationPivotProperty(name)) return supportsRotationHandle();
        for (const auto &property : getProperties()) {
            if (property.first != name) continue;
            bool numeric = false;
            property.second.toDouble(&numeric);
            return numeric;
        }
        return false;
    }
    virtual QRectF getBoundingRect() const = 0;  //возвращает ограничивающий прямоугольник (занимаемое пространство)
    // Ограничение положения на холсте. У процедурных шкал ограничивается центр,
    // поскольку их риски могут уходить за экран и обрезаться его границами.
    virtual QRectF canvasConstraintRect() const { return getBoundingRect(); }
    // Рамка выделения в координатах холста; у вращаемых объектов следует за углом.
    virtual QPolygonF selectionPolygon() const { return QPolygonF(getBoundingRect()); }
    virtual bool supportsRotationHandle() const { return false; }
    virtual bool canMove() const { return true; }
    virtual bool canResize() const { return !m_resizeLocked && !m_staticImageEditing; }
    virtual bool isStaticImageOptimized() const { return false; }
    bool isStaticImageEditing() const { return m_staticImageEditing; }
    // Временный замок черновика окна; в историю и XML не переносится.
    void setStaticImageEditing(bool active) { m_staticImageEditing = active; emit changed(); }
    virtual bool isImportedHardwareObject() const { return m_importedHardwareObject; }
    virtual void setImportedHardwareObject(bool imported) { m_importedHardwareObject = imported; }
    virtual void setResizeLocked(bool locked) { m_resizeLocked = locked; }
    bool isResizeLocked() const { return m_resizeLocked; }
    virtual bool isViewVisible() const { return m_viewVisible; }
    virtual void setViewVisible(bool visible) { m_viewVisible = visible; emit changed(); }
    bool isSelectionLocked() const { return m_selectionLocked; }
    void setSelectionLocked(bool locked) { m_selectionLocked = locked; emit changed(); }
    virtual bool isExportEnabled() const { return m_exportEnabled; }
    virtual void setExportEnabled(bool enabled) { m_exportEnabled = enabled; emit changed(); }
    virtual QString editRestrictionHint() const { return m_editRestrictionHint; }
    void setEditRestrictionHint(const QString &hint) { m_editRestrictionHint = hint; }
    virtual QString lastValidationMessage() const { return m_lastValidationMessage; }
    virtual void clearValidationMessage() { m_lastValidationMessage.clear(); }
    // возвращает пользовательское имя объекта для списка объектов
    QString customName() const { return m_customName; }
    // задаёт пользовательское имя объекта; пустое имя возвращает отображение к имени по типу
    void setCustomName(const QString &name) { m_customName = name.trimmed(); }
    // Метаданные редактора: сохраняются в <editor>, отдельно от аппаратных параметров.
    int editorLayerId() const { return m_editorLayerId; }
    void setEditorLayerId(int id) { m_editorLayerId = id; }
    // Нормированные координаты в локальном прямоугольнике объекта. В XML
    // сохраняется точка холста, чтобы обрезка маски при экспорте не смещала метку.
    const std::optional<QPointF> &editorRotationPivot() const { return m_editorRotationPivot; }
    void setEditorRotationPivot(const std::optional<QPointF> &point) { m_editorRotationPivot = point; emit changed(); }
    virtual QTransform rotationFrame() const
    {
        const auto bounds = getBoundingRect();
        QTransform frame; frame.translate(bounds.x(), bounds.y()); frame.scale(bounds.width(), bounds.height());
        return frame;
    }
    virtual QPointF rotationCenter() const { return getBoundingRect().center(); }

    // геометрия и взаимодействие
    virtual bool contains(const QPointF &point) const { return getBoundingRect().contains(point); }
    virtual void moveBy(double dx, double dy) { Q_UNUSED(dx); Q_UNUSED(dy); }
    virtual void resizeBy(int edgeFlags, double dx, double dy, bool proportional = false) { Q_UNUSED(edgeFlags); Q_UNUSED(dx); Q_UNUSED(dy); Q_UNUSED(proportional); }
    virtual void setRotation(double angle) { Q_UNUSED(angle); }


    // устанавливает значение свойства по имени, возвращает true при успехе
    virtual bool setObjectProperty(const QString &name, const QString &value) { Q_UNUSED(name); Q_UNUSED(value); return false; }

    // Общие поля редактора отделены от аппаратных параметров конкретного типа.
    static bool isRotationPivotProperty(const QString &name)
    {
        return name == QStringLiteral("Ось вращения X") || name == QStringLiteral("Ось вращения Y");
    }
    QList<QPair<QString, QString>> editorProperties() const
    {
        auto properties = getProperties();
        if (supportsRotationHandle()) {
            const auto center = rotationCenter();
            properties.append({QStringLiteral("Ось вращения X"), QString::number(center.x(), 'g', 15)});
            properties.append({QStringLiteral("Ось вращения Y"), QString::number(center.y(), 'g', 15)});
        }
        return properties;
    }
    bool setEditorProperty(const QString &name, const QString &value)
    {
        if (!isRotationPivotProperty(name)) return setObjectProperty(name, value);
        if (!supportsRotationHandle() || isSelectionLocked()) return false;
        bool ok = false;
        const double coordinate = value.toDouble(&ok);
        if (!ok || !qIsFinite(coordinate)) {
            setValidationMessage(tr("Координата оси должна быть конечным числом.")); return false;
        }
        auto center = rotationCenter();
        (name.endsWith(QLatin1Char('X')) ? center.rx() : center.ry()) = coordinate;
        bool invertible = false;
        const auto inverse = rotationFrame().inverted(&invertible);
        const auto local = inverse.map(center);
        if (!invertible || !qIsFinite(local.x()) || !qIsFinite(local.y())) {
            setValidationMessage(tr("Нельзя задать ось вращения у объекта с нулевым размером.")); return false;
        }
        setEditorRotationPivot(local);
        return true;
    }

    // возвращает карту {имя_параметра_схемы → сырое значение} для сериализации в HEX
    virtual QMap<QString, quint32> serializeParams() const { return {}; }

signals:
    void changed();  //сигнал об изменении объекта

protected:
    // Общие метаданные переносятся без служебной ошибки последнего редактирования.
    void copyEditorStateTo(BaseObject &target) const
    {
        target.m_viewVisible = m_viewVisible;
        target.m_selectionLocked = m_selectionLocked;
        target.m_exportEnabled = m_exportEnabled;
        target.m_importedHardwareObject = m_importedHardwareObject;
        target.m_resizeLocked = m_resizeLocked;
        target.m_editRestrictionHint = m_editRestrictionHint;
        target.m_customName = m_customName;
        target.m_editorLayerId = m_editorLayerId;
        target.m_editorRotationPivot = m_editorRotationPivot;
    }
    void setValidationMessage(const QString &message) const { m_lastValidationMessage = message; }

private:
    int m_editorLayerId = 1;
    bool m_selectionLocked = false;
    bool m_resizeLocked = false;
    bool m_staticImageEditing = false;
    bool m_importedHardwareObject = false;
    bool m_viewVisible = true;
    bool m_exportEnabled = true;
    QString m_customName;
    QString m_editRestrictionHint;
    std::optional<QPointF> m_editorRotationPivot;
    mutable QString m_lastValidationMessage;
};
