// StaticImageDocument — пиксельные маски и прямоугольное разбиение статического изображения.
#pragma once

#include <QByteArray>
#include <QColor>
#include <QImage>
#include <QList>
#include <QLineF>
#include <QRect>
#include <QString>

class BaseObject;

// StaticMaskAnalysis — границы, количество пикселей и связных частей маски.
struct StaticMaskAnalysis
{
    QRect bounds;
    qint64 pixels = 0;
    int components = 0;
};

// StaticImageMask — один init; значения маски 0…7 хранятся без повторного сглаживания.
struct StaticImageMask
{
    QRect rect;
    QColor color;
    QByteArray data;
    bool enabled = true;
    StaticImageMask clipped(const QRect &bounds) const;
    QImage image() const;
    StaticMaskAnalysis analyze() const;
    static StaticImageMask fromImage(const QRect &rect, const QColor &color, const QImage &image,
                                     bool enabled = true);
};

// StaticImageRegion — прямоугольная часть с независимым порядком init и признаком исключения.
struct StaticImageRegion
{
    int id = 1;
    QString name;
    QRect rect;
    bool excluded = false;
    QList<StaticImageMask> masks;
    qint64 cells() const;
    bool empty() const;
};

// Одна группа плана — индексы непересекающихся областей с общей памятью.
struct StaticImagePacking
{
    QList<QList<int>> groups;
    QStringList errors;
};

// StaticImageDocument — черновик окна и сохраняемая модель оптимизированного объекта.
class StaticImageDocument
{
  public:
    QSize size;
    QList<StaticImageRegion> regions;
    qint64 originalCells = 0;
    int nextId = 2;
    enum PackingMode { PerRegion = 0, Compact = 1 };
    int packingMode = PerRegion;
    // Снимок ограничений сохраняет распределение при открытии на другом компьютере.
    // Возможность экспорта отдельно проверяется по текущим настройкам.
    int packingInitLimit = 0, packingCellLimit = 0;

    static bool supports(const BaseObject *object);
    static QPointF objectOrigin(const BaseObject &object);
    static StaticImageDocument fromObject(const BaseObject &object, QString *error = nullptr);
    bool validate(QString *error = nullptr) const;
    QStringList hardwareErrors() const;
    StaticImagePacking packing() const;
    int regionAt(const QPointF &point) const;
    QList<int> exportedRegions() const;
    qint64 cells() const;
    int initCount() const;
    bool split(int region, Qt::Orientation orientation, int coordinate);
    QList<QLineF> cutLines(int region, Qt::Orientation orientation, int coordinate,
                          bool through, bool symmetric) const;
    bool splitCuts(int region, Qt::Orientation orientation, int coordinate,
                   bool through, bool symmetric);
    bool mergeRegions(QList<int> indexes);
    bool mergeMasks(int region, QList<int> indexes, const QColor &color);
    int maximumEraserSize() const;
    bool eraseMasks(int region, const QList<int> &indexes, QPointF from, QPointF to, int diameter);
    void excludeEmpty();
    QImage render(int region = -1, bool includeExcluded = false) const;
};
