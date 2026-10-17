// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef DESKTOP_SCENE_CROPDIMITEM_H
#define DESKTOP_SCENE_CROPDIMITEM_H
#include "desktop/scene/baseitem.h"
#include <QPainterPath>

namespace drawingboard {

class CropDimItem final : public BaseItem {
public:
	enum { Type = CropDimType };

	CropDimItem(
		QRectF sceneBounds, QRect rect, const QTransform &canvasTransform,
		const QColor &color, QGraphicsItem *parent = nullptr);

	int type() const override { return Type; }

	QRectF boundingRect() const override { return m_boundingRect; }

	void setSceneBounds(QRectF sceneBounds);
	void setRect(QRect rect);
	void setCanvasTransform(const QTransform &canvasTransform);
	void setColor(const QColor &color);

protected:
	void paint(
		QPainter *painter, const QStyleOptionGraphicsItem *options,
		QWidget *widget) override;

private:
	QRect m_rect;
	QRectF m_boundingRect;
	QTransform m_transform;
	QColor m_color;
	QPainterPath m_path;
};

}

#endif
