// SPDX-License-Identifier: GPL-3.0-or-later
#include "libclient/tools/crop.h"
#include "libclient/canvas/canvasmodel.h"
#include "libclient/tools/toolcontroller.h"
#include "libclient/tools/transform.h"
#include "libclient/utils/cursors.h"
#include "libclient/utils/transformquad.h"
#include <QLineF>

namespace tools {

CropTool::CropTool(ToolController &owner)
	: Tool(owner, CROP, utils::Cursors::crop(), Capability::HandlesRightClick)
{
}

void CropTool::begin(const BeginParams &params)
{
	m_angle = params.angle;
	m_zoom = params.zoom;
	m_swapDiagonal = params.mirror != params.flip;
	m_right = params.right;

	if(m_right) {
		m_clickDetector.clear();
	} else {
		m_clickDetector.begin(params.viewPos, params.deviceType);
		if(m_active) {
			maybePushCurrentRect();
			updateHoverHandle(params.point);
			switch(m_hoverHandle) {
			case Handle::TopLeft:
			case Handle::Top:
			case Handle::TopRight:
			case Handle::Right:
			case Handle::BottomRight:
			case Handle::Bottom:
			case Handle::BottomLeft:
			case Handle::Left:
			case Handle::Inside:
				m_dragHandle = m_hoverHandle;
				m_dragStartCropArea = getCurrentRect();
				break;
			default:
				m_dragHandle = Handle::Outside;
				break;
			}
		} else {
			m_active = true;
			m_hoverHandle = Handle::None;
			m_dragHandle = Handle::Outside;
		}

		m_dragStartPoint = params.point;
		updateDrag(params.point);
		updateCursor(m_dragHandle);
		Q_EMIT m_owner.cropAreaChanged(getCurrentRect());
	}
}

void CropTool::motion(const MotionParams &params)
{
	m_clickDetector.motion(params.viewPos);
	updateHoverHandle(params.point);
	if(isDragging()) {
		updateDrag(params.point);
		Q_EMIT m_owner.cropAreaChanged(getCurrentRect());
	}
}

void CropTool::hover(const HoverParams &params)
{
	m_angle = params.angle;
	m_zoom = params.zoom;
	m_swapDiagonal = params.mirror != params.flip;
	if(m_active) {
		updateHoverHandle(params.point);
	}
}

void CropTool::end(const EndParams &params)
{
	Q_UNUSED(params);
	m_clickDetector.end();

	if(isDragging()) {
		if(m_clickDetector.isClick()) {
			m_cropArea = m_dragStartCropArea;
			Q_EMIT m_owner.cropAreaChanged(getCurrentRect());
			if(m_clickDetector.clicks() == 2) {
				Q_EMIT m_owner.cropRequested(m_defaultActionName, true);
			}
		} else {
			m_cropArea = getCurrentRect();
			maybePushCurrentRect();
		}
		m_dragHandle = Handle::None;
		updateCursor(m_hoverHandle);
	} else if(m_right && m_active) {
		Q_EMIT m_owner.cropRequested(QString(), true);
	}

	m_right = false;
}

void CropTool::finishMultipart()
{
	if(m_active) {
		Q_EMIT m_owner.cropRequested(m_defaultActionName, false);
	}
}

void CropTool::cancelMultipart()
{
	if(m_active) {
		m_active = false;
		m_cropArea = QRect();
		m_dragStartCropArea = QRect();
		m_rectStack.clear();
		m_rectStackTop = -1;
		updateCursor(m_hoverHandle);
		Q_EMIT m_owner.cropAreaChanged(QRect());
	}
}

void CropTool::undoMultipart()
{
	if(m_active) {
		maybePushCurrentRect();
		if(m_rectStackTop > 0) {
			--m_rectStackTop;
			m_cropArea = rectStackTop();
			Q_EMIT m_owner.cropAreaChanged(m_cropArea);
		} else {
			cancelMultipart();
		}
	}
}

void CropTool::redoMultipart()
{
	if(m_active) {
		maybePushCurrentRect();
		if(m_rectStackTop + 1 < m_rectStack.size()) {
			++m_rectStackTop;
			m_cropArea = rectStackTop();
			Q_EMIT m_owner.cropAreaChanged(m_cropArea);
		}
	}
}

bool CropTool::isMultipart() const
{
	return m_active;
}

void CropTool::finish()
{
	cancelMultipart();
}

void CropTool::setProperties(const Properties &props)
{
	bool hadGrow = m_props.grow;
	m_props = props;
	if(m_active && hadGrow && !props.grow) {
		m_cropArea = getCurrentRect();
		Q_EMIT m_owner.cropAreaChanged(m_cropArea);
	}
}

void CropTool::setCropArea(QRect cropArea)
{
	if(!isDragging() && !cropArea.isEmpty() && cropArea != getCurrentRect()) {
		m_active = true;
		m_cropArea = cropArea;
		Q_EMIT m_owner.cropAreaChanged(getCurrentRect());
	}
}

void CropTool::setDefaultActionName(const QString &defaultActionName)
{
	m_defaultActionName = defaultActionName;
}

void CropTool::maybePushCurrentRect()
{
	if(m_active && !m_cropArea.isEmpty()) {
		if(m_rectStack.isEmpty()) {
			m_rectStack.append(m_cropArea);
			m_rectStackTop = 0;
		} else if(rectStackTop() != m_cropArea) {
			int popCount = m_rectStack.size() - m_rectStackTop - 1;
			if(popCount > 0) {
				m_rectStack.remove(m_rectStackTop + 1, popCount);
			}

			int shiftCount = (m_rectStack.size() + 1) - MAX_RECT_STACK_DEPTH;
			if(shiftCount > 0) {
				m_rectStack.remove(0, shiftCount);
			}

			m_rectStack.append(m_cropArea);
			m_rectStackTop = m_rectStack.size() - 1;
		}
	}
}

QRect CropTool::rectStackTop() const
{
	int count = m_rectStack.size();
	if(count == 0) {
		return QRect();
	} else if(m_rectStackTop < 0) {
		return m_rectStack.constFirst();
	} else if(m_rectStackTop >= count) {
		return m_rectStack.constLast();
	} else {
		return m_rectStack[m_rectStackTop];
	}
}

void CropTool::updateDrag(const QPointF &point)
{
	switch(m_dragHandle) {
	case Handle::TopLeft: {
		QPoint delta = (point - m_dragStartPoint).toPoint();
		m_cropArea = pointsToRect(
			m_dragStartCropArea.topLeft() + delta,
			m_dragStartCropArea.bottomRight());
		break;
	}
	case Handle::Top: {
		int deltaY = qRound(point.y() - m_dragStartPoint.y());
		m_cropArea = pointsToRect(
			m_dragStartCropArea.topLeft() + QPoint(0, deltaY),
			m_dragStartCropArea.bottomRight());
		break;
	}
	case Handle::TopRight: {
		QPoint delta = (point - m_dragStartPoint).toPoint();
		m_cropArea = pointsToRect(
			m_dragStartCropArea.topRight() + delta,
			m_dragStartCropArea.bottomLeft());
		break;
	}
	case Handle::Right: {
		int deltaX = qRound(point.x() - m_dragStartPoint.x());
		m_cropArea = pointsToRect(
			m_dragStartCropArea.topLeft(),
			m_dragStartCropArea.bottomRight() + QPoint(deltaX, 0));
		break;
	}
	case Handle::BottomRight: {
		QPoint delta = (point - m_dragStartPoint).toPoint();
		m_cropArea = pointsToRect(
			m_dragStartCropArea.bottomRight() + delta,
			m_dragStartCropArea.topLeft());
		break;
	}
	case Handle::Bottom: {
		int deltaY = qRound(point.y() - m_dragStartPoint.y());
		m_cropArea = pointsToRect(
			m_dragStartCropArea.topLeft(),
			m_dragStartCropArea.bottomRight() + QPoint(0, deltaY));
		break;
	}
	case Handle::BottomLeft: {
		QPoint delta = (point - m_dragStartPoint).toPoint();
		m_cropArea = pointsToRect(
			m_dragStartCropArea.bottomLeft() + delta,
			m_dragStartCropArea.topRight());
		break;
	}
	case Handle::Left: {
		int deltaX = qRound(point.x() - m_dragStartPoint.x());
		m_cropArea = pointsToRect(
			m_dragStartCropArea.topLeft() + QPoint(deltaX, 0),
			m_dragStartCropArea.bottomRight());
		break;
	}
	case Handle::Inside: {
		QPoint delta = (point - m_dragStartPoint).toPoint();
		QRect area = m_dragStartCropArea.translated(delta);
		QRect constraintRect = getConstraintRect();
		if(!constraintRect.isEmpty()) {
			if(area.left() < constraintRect.left()) {
				area.moveLeft(constraintRect.left());
			}
			if(area.right() > constraintRect.right()) {
				area.moveRight(constraintRect.right());
			}
			if(area.top() < constraintRect.top()) {
				area.moveTop(constraintRect.top());
			}
			if(area.bottom() > constraintRect.bottom()) {
				area.moveBottom(constraintRect.bottom());
			}
			area = area.intersected(constraintRect);
		}
		m_cropArea = area;
		break;
	}
	default:
		m_cropArea =
			pointsToRect(floorPoint(m_dragStartPoint), floorPoint(point));
		break;
	}
}

void CropTool::updateHoverHandle(const QPointF &point)
{
	Handle hoverHandle = getHandleAt(point, m_zoom);
	if(hoverHandle != m_hoverHandle) {
		m_hoverHandle = hoverHandle;
		if(!isDragging()) {
			updateCursor(hoverHandle);
		}
	}
}

Handle CropTool::getHandleAt(
	const QPointF &point, qreal zoom, QPointF *outOffset) const
{
	Handle closestHandle = Handle::None;
	QPointF offset;
	qreal handleSize;
	if(TransformTool::checkHandleSize(HANDLE_SIZE, zoom, handleSize)) {
		// We want a larger handle on the outside, since wanting to replace a
		// transform by interacting with the outside is rare.
		qreal m = handleSize * 0.375;
		TransformQuad quad(
			QRectF(getCurrentRect()).marginsAdded(QMarginsF(m, m, m, m)));
		qreal closestDistance;
		TransformTool::checkHandleAt(
			point, handleSize, closestHandle, closestDistance, offset,
			Handle::TopLeft, quad.topLeft());
		TransformTool::checkHandleAt(
			point, handleSize, closestHandle, closestDistance, offset,
			Handle::Top, quad.top());
		TransformTool::checkHandleAt(
			point, handleSize, closestHandle, closestDistance, offset,
			Handle::TopRight, quad.topRight());
		TransformTool::checkHandleAt(
			point, handleSize, closestHandle, closestDistance, offset,
			Handle::Right, quad.right());
		TransformTool::checkHandleAt(
			point, handleSize, closestHandle, closestDistance, offset,
			Handle::BottomRight, quad.bottomRight());
		TransformTool::checkHandleAt(
			point, handleSize, closestHandle, closestDistance, offset,
			Handle::Bottom, quad.bottom());
		TransformTool::checkHandleAt(
			point, handleSize, closestHandle, closestDistance, offset,
			Handle::BottomLeft, quad.bottomLeft());
		TransformTool::checkHandleAt(
			point, handleSize, closestHandle, closestDistance, offset,
			Handle::Left, quad.left());
		if(closestHandle == Handle::None) {
			TransformTool::checkHandleEdgeAt(
				point, handleSize, closestHandle, closestDistance, offset,
				Handle::Top, QLineF(quad.topLeft(), quad.topRight()));
			TransformTool::checkHandleEdgeAt(
				point, handleSize, closestHandle, closestDistance, offset,
				Handle::Right, QLineF(quad.topRight(), quad.bottomRight()));
			TransformTool::checkHandleEdgeAt(
				point, handleSize, closestHandle, closestDistance, offset,
				Handle::Bottom, QLineF(quad.bottomRight(), quad.bottomLeft()));
			TransformTool::checkHandleEdgeAt(
				point, handleSize, closestHandle, closestDistance, offset,
				Handle::Left, QLineF(quad.bottomLeft(), quad.topLeft()));
		}
		TransformTool::checkHandleInsideOutside(
			point, quad, closestHandle, offset);
	}
	if(outOffset) {
		*outOffset = offset;
	}
	return closestHandle;
}

void CropTool::updateCursor(Handle handle)
{
	if(m_active) {
		setCursor(getHandleCursor(handle));
	} else {
		setCursor(utils::Cursors::crop());
	}
}

QCursor CropTool::getHandleCursor(Handle handle) const
{
	// These angle values are what TransformQuad returns for a rectangle. It is
	// not an error that TopLeft and BottomRight have the same angle, that's how
	// it is!
	switch(handle) {
	case Handle::TopLeft:
		return getArrowCursor(135.0);
	case Handle::Top:
		return getArrowCursor(270.0);
	case Handle::TopRight:
		return getArrowCursor(225.0);
	case Handle::Right:
		return getArrowCursor(180.0);
	case Handle::BottomRight:
		return getArrowCursor(135.0);
	case Handle::Bottom:
		return getArrowCursor(90.0);
	case Handle::BottomLeft:
		return getArrowCursor(45.0);
	case Handle::Left:
		return getArrowCursor(0.0);
	case Handle::Inside:
		return utils::Cursors::move();
	default:
		return utils::Cursors::crop();
	}
}

QCursor CropTool::getArrowCursor(qreal angle) const
{
	return getAngleCursor(
		angle, Qt::SizeHorCursor, Qt::SizeVerCursor, Qt::SizeBDiagCursor,
		Qt::SizeFDiagCursor);
}

QCursor CropTool::getAngleCursor(
	qreal angle, const QCursor &cursorH, const QCursor &cursorV,
	const QCursor &cursorDiagB, const QCursor &cursorDiagF) const
{
	return TransformTool::getAngleCursorFor(
		angle, m_angle, m_swapDiagonal, cursorH, cursorV, cursorDiagB,
		cursorDiagF);
}

QPoint CropTool::floorPoint(QPointF point)
{
	return QPoint(qFloor(point.x()), qFloor(point.y()));
}

QRect CropTool::getCurrentRect() const
{
	QRect constraintRect = getConstraintRect();
	if(constraintRect.isEmpty()) {
		return m_cropArea;
	} else {
		return m_cropArea.intersected(constraintRect);
	}
}

QRect CropTool::getConstraintRect() const
{
	if(!m_props.grow) {
		canvas::CanvasModel *canvas = m_owner.model();
		if(canvas) {
			return QRect(QPoint(0, 0), canvas->size());
		}
	}
	return QRect();
}

}
