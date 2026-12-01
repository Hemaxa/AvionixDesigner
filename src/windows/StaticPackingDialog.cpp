#include "StaticPackingDialog.h"
#include "fpga/compiler/FpgaResourceLimits.h"
#include <QButtonGroup>
#include <QCheckBox>
#include <QDialogButtonBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPushButton>
#include <QStyle>
#include <QVBoxLayout>

StaticImageDocument StaticPackingDialog::selectedDocument() const
{
    auto result = m_document;
    result.packingMode = m_mode;
    result.packingInitLimit = FpgaResourceLimits::staticParameters();
    result.packingCellLimit = FpgaResourceLimits::staticPixels();
    return result;
}

StaticPackingDialog::StaticPackingDialog(const StaticImageDocument &document, QWidget *parent)
    : QDialog(parent), m_document(document)
{
    if (document.packingInitLimit || document.packingCellLimit)
        m_mode = document.packingMode;
    setObjectName("StaticPackingDialog");
    setWindowTitle(tr("Сохранение статического изображения"));
    resize(740, 350);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 16, 16, 16);
    layout->setSpacing(14);
    auto *cards = new QHBoxLayout;
    cards->setSpacing(12);
    layout->addLayout(cards);
    auto *choices = new QButtonGroup(this);
    choices->setExclusive(true);
    const QList<int> modes{StaticImageDocument::Compact, StaticImageDocument::PerRegion};
    const QStringList titles{tr("Компактно"), tr("По частям")};
    const QStringList descriptions{
        tr("Общая память для частей изображения. Разбиение по лимитам ПЛИС."),
        tr("Отдельное статическое изображение со своей памятью для каждой части.")};
    const QStringList pictures{"compact", "regions"};
    QList<QLabel *> results;
    QList<QFrame *> frames;
    for (int i = 0; i < modes.size(); ++i) {
        auto *frame = new QFrame;
        frame->setObjectName("StaticPackingCard");
        frame->setMinimumWidth(290);
        frames.append(frame);
        auto *box = new QVBoxLayout(frame);
        box->setContentsMargins(16, 14, 16, 14);
        box->setSpacing(10);
        auto *picture = new QLabel;
        picture->setAlignment(Qt::AlignCenter);
        picture->setFixedHeight(72);
        picture->setPixmap(QIcon(QStringLiteral(":/icons/icons/static-editor/packing-%1.svg")
                                    .arg(pictures[i])).pixmap(144, 72));
        box->addWidget(picture);
        auto *title = new QLabel(titles[i]);
        title->setObjectName("StaticPackingTitle");
        box->addWidget(title);
        auto *description = new QLabel(descriptions[i]);
        description->setObjectName("StaticPackingDescription");
        description->setWordWrap(true);
        description->setMinimumHeight(42);
        box->addWidget(description);
        auto *result = new QLabel;
        result->setWordWrap(true);
        result->setObjectName("StaticPackingResult");
        results.append(result);
        box->addWidget(result);
        box->addStretch();
        auto *check = new QCheckBox(tr("Выбрать"));
        check->setObjectName(QStringLiteral("StaticPackingChoice%1").arg(modes[i]));
        choices->addButton(check, modes[i]);
        box->addWidget(check);
        cards->addWidget(frame, 1);
    }
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Save)->setText(tr("Применить"));
    buttons->button(QDialogButtonBox::Save)->setProperty("primary", true);
    layout->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    auto update = [=] {
        for (int i = 0; i < modes.size(); ++i) {
            auto candidate = selectedDocument();
            candidate.packingMode = modes[i];
            const auto errors = candidate.hardwareErrors();
            choices->button(modes[i])->setEnabled(errors.isEmpty());
            results[i]->setText(errors.isEmpty()
                ? tr("Статических изображений: %1").arg(candidate.packing().groups.size()) : errors.first());
            results[i]->setToolTip(errors.join('\n'));
            results[i]->setProperty("error", !errors.isEmpty());
            results[i]->style()->unpolish(results[i]);
            results[i]->style()->polish(results[i]);
            frames[i]->setProperty("selected", m_mode == modes[i]);
            frames[i]->style()->unpolish(frames[i]);
            frames[i]->style()->polish(frames[i]);
        }
        buttons->button(QDialogButtonBox::Save)->setEnabled(selectedDocument().hardwareErrors().isEmpty());
    };
    connect(choices, &QButtonGroup::idClicked, this, [=](int mode) { m_mode = mode; update(); });
    if (auto *choice = choices->button(m_mode)) choice->setChecked(true);
    update();
}
