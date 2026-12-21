// BankScaleFormat — ROLL_SCALE из scale_controler_new.py; имя XML bank_scale сохранено.
#pragma once

namespace BankScaleFormat {
constexpr int enableOffset = 0;
constexpr int reservedFlagOffset = 1;
constexpr int xOffset = 2;
constexpr int yOffset = 14;
constexpr int reservedAngleOffset = 26;
constexpr int bankOffset = 42;
constexpr int radiusOffset = 58; // Старое имя; теперь резерв [69:58], экспортируется нулём.
constexpr int tickColorOffset = 70;
constexpr int mark20ColorOffset = 94;
constexpr int colorValidOffset = 118;
constexpr int paddingOffset = 119;
constexpr int coordinateBits = 12;
constexpr int angleBits = 16;
constexpr int colorBits = 24;
constexpr int paddingBits = 31;

// Старый radius сохраняется только в метаданных совместимости; геометрия фиксирована.
constexpr int defaultRadius = 78;
constexpr int fixedRadius = 173;
constexpr int sideOffset = 16; // Дополнительный отступ каждой части от центра по горизонтали.
constexpr int tickLength = 24;
constexpr int tickWidth = 5;
constexpr int selectionMargin = 70;
constexpr int labelCell = 3;
}
