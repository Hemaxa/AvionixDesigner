// RibbonScaleObject — SpeedScale в интерфейсе; speed_scale/RibonScale в XML.

#pragma once

#include "BaseObject.h"

// RibbonScaleObject — SpeedScale в интерфейсе; speed_scale/RibonScale в XML.
class RibbonScaleObject : public BaseObject
{
    Q_OBJECT

public:
    // Старые RibonScale сохраняют геометрию; новые speed_scale используют Python 450 бит.
    bool hardwareParameters = false;
    QMap<QString, double> speed;
    bool enabled = true;
    QColor color = QColor("#8DE1FF");
    double left = 0.0;
    double right = 160.0;
    double top = 0.0;
    double bottom = 220.0;
    int lineWidth = 2;
    int period = 24;
    double yStart = 0.0;

    explicit RibbonScaleObject(QObject *parent = nullptr);
    bool hasValidParameters() const;
    QStringList serializeWords() const;
    bool parseWords(const QStringList &words);
    static QStringList propertyChoices(const QString &name);
    bool canResize() const override { return !hardwareParameters && BaseObject::canResize(); }

    // Независимая копия параметров, ресурсов и состояния редактора.
    QSharedPointer<BaseObject> clone() const override;

    void parse(const QString &hexInit, const ParamSchema &schema) override;
    void draw(QPainter &painter) override;
    QString getTypeName() const override;
    QString getDisplayName() const override;
    QList<QPair<QString, QString>> getProperties() const override;
    QRectF getBoundingRect() const override;

    void moveBy(double dx, double dy) override;
    void resizeBy(int edgeFlags, double dx, double dy, bool proportional = false) override;
    bool setObjectProperty(const QString &name, const QString &value) override;
    QMap<QString, quint32> serializeParams() const override;
};
