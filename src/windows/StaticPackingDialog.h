#pragma once
#include "editor/StaticImageDocument.h"
#include <QDialog>

// Выбор аппаратного представления одного составного изображения.
class StaticPackingDialog : public QDialog
{
public:
    explicit StaticPackingDialog(const StaticImageDocument &document, QWidget *parent = nullptr);
    StaticImageDocument selectedDocument() const;
private:
    StaticImageDocument m_document;
    int m_mode = StaticImageDocument::Compact;
};
