// SPEEDSCALE: логические смещения в 450 битах из scale_controler_new.py.
#pragma once

#include <QList>
#include <QStringList>

namespace SpeedScaleFormat {
// Field — диапазон, кодирование и редактор одного параметра пульта.
struct Field {
    QString key, title;
    int offset, bits;
    double minimum, maximum, initial, factor;
    QStringList choices;
};

inline const QList<Field> &fields()
{
    static const QStringList yesNo{"нет", "да"};
    static const QStringList states{"0 — скрыт", "1 — норма", "2 — недостоверно", "3 — отказ"};
    static const QList<Field> values = [] {
        QList<Field> f{
            {"enable", "Включен", 0, 1, 0, 1, 1, 1, yesNo},
            {"x", "X", 1, 12, 0, 1819, 591, 1, {}},
            {"y", "Y", 13, 12, 0, 617, 140, 1, {}},
            {"cur", "Текущая скорость (км/ч)", 25, 15, 0, 1800, 300, 16, {}},
            {"pred", "Прогнозная скорость (км/ч)", 40, 15, 0, 1800, 300, 16, {}},
            {"v0", "V0 (км/ч)", 56, 32, 1.0/65536, 65535.99998474121, 22.3, 65536, {}},
            {"k", "K", 88, 32, 1.0/65536, 65535.99998474121, 116.4, 65536, {}},
            {"alpha", "Альфа (0…255)", 120, 8, 0, 255, 255, 1, {}},
            {"adaptive", "Адаптивное сжатие", 128, 1, 0, 1, 1, 1, yesNo},
            {"ext", "Дополнительные элементы", 150, 1, 0, 1, 1, 1, yesNo},
            {"trend", "Линия тренда", 151, 1, 0, 1, 1, 1, yesNo},
            {"predv", "Прогноз достоверен", 152, 1, 0, 1, 1, 1, yesNo},
            {"air", "Airdata", 153, 2, 0, 3, 0, 1, {"0 — норма", "1 — жёлтый крест", "2 — красный крест", "3 — резерв"}},
            {"src", "Источник скорости", 155, 2, 0, 2, 0, 1, {"0 — нет", "1 — вариант 1", "2 — вариант 2"}},
            {"is_mach", "Задание в Mach", 157, 1, 0, 1, 0, 1, yesNo},
            {"edit", "Редактирование задания", 158, 1, 0, 1, 0, 1, yesNo},
            {"lmode", "Нижняя строка", 159, 2, 0, 2, 0, 1, {"0 — нет", "1 — Mach текущий", "2 — путевая скорость"}},
            {"lstate", "Состояние нижней строки", 161, 2, 0, 3, 0, 1, states},
            {"minw", "Vmin широкая", 163, 1, 0, 1, 0, 1, yesNo},
            {"maxw", "Vmax широкая", 164, 1, 0, 1, 0, 1, yesNo},
            {"tmach", "Mach заданный", 168, 16, 0, 655.35, .78, 100, {}},
            {"cmach", "Mach текущий", 184, 16, 0, 655.35, .78, 100, {}},
            {"gs", "Путевая скорость (км/ч)", 200, 15, 0, 1800, 300, 16, {}},
            {"flap", "Метка закрылков", 216, 3, 0, 4, 0, 1, {"0 — нет", "1 — 1", "2 — 2", "3 — 3", "4 — спец."}}
        };
        const QStringList keys{"tgt", "vmin", "vmax", "v1", "vr", "v2", "vt", "fl"};
        const QStringList titles{"Vзад (IAS)", "Vmin", "Vmax", "V1", "VR", "V2", "VT", "V закрылков"};
        const double defaults[]{320, 220, 600, 250, 270, 290, 310, 280};
        for (int i = 0; i < keys.size(); ++i) {
            f.append({keys[i], titles[i] + " (км/ч)", 224 + i * 24, 15, 0, 1800, defaults[i], 16, {}});
            f.append({"st_" + keys[i], titles[i] + ": состояние", 240 + i * 24, 2, 0, 3, 1, 1, states});
        }
        return f;
    }();
    return values;
}
}
