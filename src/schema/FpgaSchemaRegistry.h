// FpgaSchemaRegistry - единая точка описания XML/FPGA-схем и UI-каталога объектов.

#pragma once

#include <QList>
#include <QMap>
#include <QString>

#include "BaseObject.h"

class QDomDocument;

// FpgaSchemaField - имя, битовое смещение и ширина поля протокола.
struct FpgaSchemaField
{
    QString name; //имя параметра в аппаратной схеме
    int offset = 0; //смещение параметра в битах
    int size = 0; //размер параметра в битах
};

// описание объекта, доступного пользователю в библиотеке/меню редактора
// EditorObjectDescriptor - название, иконка и доступность типа объекта в интерфейсе.
struct EditorObjectDescriptor
{
    QString typeName; //внутреннее имя типа объекта
    QString title; //название для интерфейса
    QString iconPath; //путь к иконке в ресурсах Qt
    bool creatableInLibrary = false; //показывать ли объект в панели библиотеки
    bool creatableInMenu = false; //показывать ли объект в меню создания
};

// FpgaSchemaRegistry - единая точка описания XML/FPGA-схем и UI-каталога объектов.
class FpgaSchemaRegistry
{
public:
    // возвращает единственный экземпляр реестра схем
    static FpgaSchemaRegistry* instance();

    // Проверяет единственный поддерживаемый формат без псевдонимов и старых схем.
    bool validateXml(const QDomDocument &document, QString *errorMessage = nullptr) const;
    // Старые проекты считали бит Enable резервным; обновляет только эту известную схему.
    void upgradeLegacyCompassScale(QDomDocument &document) const;
    // Переносит сторону 3D-вида из старых метаданных в общее слово управления.
    void upgradeLegacyLayer3d(QDomDocument &document) const;

    // возвращает поля схемы в аппаратном порядке
    QList<FpgaSchemaField> fieldsForSchema(const QString &schemaName) const;
    // строит ParamSchema для парсинга и сериализации HEX-параметров
    ParamSchema buildSchema(const QString &schemaName) const;

    // возвращает полный порядок известных схем
    QStringList orderedSchemaNames() const;
    // возвращает схемы, которые должны присутствовать в новом проекте
    QStringList defaultSchemaNames() const;
    // возвращает каталог объектов, доступных в интерфейсе редактора
    QList<EditorObjectDescriptor> editorObjectCatalog() const;
    // Сочетания стабильны при расширении каталога.
    QString creationShortcut(const QString &typeName) const;

private:
    FpgaSchemaRegistry() = default;
};
