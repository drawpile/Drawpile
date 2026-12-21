// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef DRAWDANCE_IMAGE_H
#define DRAWDANCE_IMAGE_H
extern "C" {
#include <dpengine/image_transform.h>
}
#include <QImage>

struct DP_Image;
union DP_Pixel8;
struct TransformParams;

namespace drawdance {

QImage wrapImage(DP_Image *img);
QImage wrapImageUint32(int width, int height, uint32_t *pixels);
QImage wrapPixels8(int width, int height, DP_Pixel8 *pixels);

QColor sampleColorAt(
	const QImage &img, uint16_t *stampBuffer, int x, int y, int diameter,
	bool opaque, int &lastDiameter);

QImage transformImage(
	const QImage &source, const QPolygon &dstQuad,
	const TransformParams &params, bool checkBounds,
	QPoint *outOffset = nullptr);

QSize thumbnailDimensions(const QSize &size, const QSize &maxSize);

DP_ImageTransformOptions toImageTransformOptions(const TransformParams &params);

}

#endif
