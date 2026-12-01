// OptimizedStaticImageObject — общая позиция, фиксированный размер и аппаратные группы частей.
#include "OptimizedStaticImageObject.h"
#include <cmath>

QSharedPointer<BaseObject> OptimizedStaticImageObject::clone() const
{
    auto copy = QSharedPointer<OptimizedStaticImageObject>::create();
    copy->x = x;
    copy->y = y;
    copy->document = document;
    copyEditorStateTo(*copy);
    return copy;
}

void OptimizedStaticImageObject::draw(QPainter &painter)
{
    if (m_preview.isNull() || m_preview.size() != document.size ||
        m_previewRegions.constData() != document.regions.constData())
    {
        m_preview = document.render();
        // Keeping the shared list makes direct edits detach; movement keeps the same local raster.
        m_previewRegions = document.regions;
    }
    painter.save();
    painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
    painter.drawImage(QPoint(qRound(x), qRound(y)), m_preview);
    painter.restore();
}

void OptimizedStaticImageObject::moveBy(double dx, double dy)
{
    if (!std::isfinite(dx) || !std::isfinite(dy))
        return;
    x += dx;
    y += dy;
    emit changed();
}

QString OptimizedStaticImageObject::documentValidationError() const
{
    if (!m_validationReady || m_validationDocument.size != document.size ||
        m_validationDocument.originalCells != document.originalCells ||
        m_validationDocument.nextId != document.nextId ||
        m_validationDocument.packingMode != document.packingMode ||
        m_validationDocument.packingInitLimit != document.packingInitLimit ||
        m_validationDocument.packingCellLimit != document.packingCellLimit ||
        m_validationDocument.regions.constData() != document.regions.constData())
    {
        m_validationDocument = document;
        m_validationError.clear();
        document.validate(&m_validationError);
        m_validationReady = true;
    }
    return m_validationError;
}

QList<QPair<QString, QString>> OptimizedStaticImageObject::getProperties() const
{
    return {{"X", QString::number(x)},
            {"Y", QString::number(y)},
            {"Ширина", QString::number(document.size.width())},
            {"Высота", QString::number(document.size.height())},
            {"Частей", QString::number(document.exportedRegions().size())},
            {"Статических изображений", QString::number(document.packing().groups.size())},
            {"Память", QStringLiteral("%1 ячеек, %2 init").arg(document.cells()).arg(document.initCount())}};
}

bool OptimizedStaticImageObject::setObjectProperty(const QString &name, const QString &value)
{
    bool ok = false;
    const double number = value.toDouble(&ok);
    if (!ok || !std::isfinite(number))
        return false;
    if (name == "X")
        x = number;
    else if (name == "Y")
        y = number;
    else
        return false;
    emit changed();
    return true;
}

QList<QSharedPointer<StaticGroupObject>> OptimizedStaticImageObject::hardwareGroups() const
{
    QList<QSharedPointer<StaticGroupObject>> groups;
    for (const auto &indexes : document.packing().groups)
    {
        auto group = QSharedPointer<StaticGroupObject>::create();
        int address = 0;
        for (int index : indexes) for (const auto &mask : document.regions[index].masks)
        {
            group->states.append({qRound(x) + mask.rect.x(), qRound(y) + mask.rect.y(), mask.rect.width(),
                                  mask.rect.height(), address, mask.color, mask.enabled});
            group->maskImages.append(mask.image());
            address += mask.data.size();
        }
        group->groupNumber = group->states.size();
        groups.append(group);
    }
    return groups;
}
