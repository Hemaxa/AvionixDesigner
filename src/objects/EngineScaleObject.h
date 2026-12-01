#pragma once
#include "BaseObject.h"
#include <array>

// Самостоятельная панель тяги, одно слово iparam без растровой памяти.
class EngineScaleObject : public BaseObject
{
    Q_OBJECT
public:
    explicit EngineScaleObject(QObject *parent = nullptr) : BaseObject(parent) {}
    bool enabled = true;
    double x = 48, y = 110;
    int engineCount = 3, caption = 2;
    std::array<bool, 4> engineEnabled{{true, true, true, true}};
    std::array<double, 4> values{{31, 33, 30, 30}};
    QSharedPointer<BaseObject> clone() const override;
    void parse(const QString &hex, const ParamSchema &schema) override;
    QMap<QString, quint32> serializeParams() const override;
    QString getTypeName() const override { return QStringLiteral("EngineScale"); }
    QString getDisplayName() const override { return QStringLiteral("Шкала тяги"); }
    QList<QPair<QString, QString>> getProperties() const override;
    bool setObjectProperty(const QString &name, const QString &value) override;
    bool hasValidParameters() const;
    void draw(QPainter &painter) override;
    QRectF getBoundingRect() const override;
    QRectF canvasConstraintRect() const override { return QRectF(x, y, 1, 1); }
    bool canResize() const override { return false; }
    void moveBy(double dx, double dy) override;
    static QStringList captions();
};
