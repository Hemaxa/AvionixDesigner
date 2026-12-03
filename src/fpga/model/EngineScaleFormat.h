// ENGINE_SCALE: docs/Все, что есть по шкалам/scale_controler.py, pack_engine_scale.
#pragma once
#include "ScaleFormat.h"

namespace EngineScaleFormat {
constexpr int enableOffset = 0, countOffset = 1, maskOffset = 3;
constexpr int xOffset = 7, yOffset = 19, reservedOffset = 31, captionOffset = 47;
constexpr int valuesOffset = 55, paddingOffset = 87, paddingBits = 63;
// Фиксированный рисунок для 1920×1080, независимый от размера холста.
// Приближение по фотографиям; геометрия предпросмотра в iparam не входит.
// В «Взлет(со_шкалами)» панель от Y=176 заканчивается над блоком ny (Y=532).
constexpr int drawingWidth = 48, drawingHeight = 176;
constexpr int previewScale = 2;
constexpr int width = drawingWidth * previewScale, height = drawingHeight * previewScale;
inline quint32 value(double percent) { return quint32(ScaleFormat::roundEven(percent * 255.0 / 100.0)); }
}
