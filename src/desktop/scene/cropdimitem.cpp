// SPDX-License-Identifier: GPL-3.0-or-later
#include "desktop/scene/cropdimitem.h"
#include <QPainter>

namespace drawingboard {

CropDimItem::CropDimItem(
	QRectF sceneBounds, QRect rect, const QTransform &canvasTransform,
	const QColor &color, QGraphicsItem *parent)
	: BaseItem(parent)
	, m_transform(canvasTransform)
	, m_color(color)
{
	updateVisibility(color.isValid());
	setSceneBounds(sceneBounds);
	setRect(rect);
}

void CropDimItem::setSceneBounds(QRectF sceneBounds)
{
	QRectF boundingRect =
		QRectF(sceneBounds.toAlignedRect().marginsAdded(QMargins(1, 1, 1, 1)));
	if(boundingRect != m_boundingRect) {
		refreshGeometry();
		m_boundingRect = boundingRect;
		m_path.clear();
	}
}

void CropDimItem::setRect(QRect rect)
{
	if(rect != m_rect) {
		refresh();
		m_rect = rect;
		m_path.clear();
	}
}

void CropDimItem::setCanvasTransform(const QTransform &canvasTransform)
{
	if(canvasTransform != m_transform) {
		refresh();
		m_transform = canvasTransform;
		m_path.clear();
	}
}

void CropDimItem::setColor(const QColor &color)
{
	if(color != m_color) {
		updateVisibility(color.isValid());
		refresh();
		m_color = color;
	}
}

void CropDimItem::paint(
	QPainter *painter, const QStyleOptionGraphicsItem *options, QWidget *widget)
{
	Q_UNUSED(options);
	Q_UNUSED(widget);

	if(m_path.isEmpty()) {
		m_path.setFillRule(Qt::OddEvenFill);
		m_path.addRect(m_boundingRect);
		m_path.addPolygon(m_transform.map(QRectF(m_rect)));
	}

	painter->setRenderHint(QPainter::Antialiasing, false);
	painter->setPen(Qt::NoPen);
	painter->setBrush(m_color);
	painter->drawPath(m_path);
}

}
