// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LIBCLIENT_TOOLS_CROP_H
#define LIBCLIENT_TOOLS_CROP_H
#include "libclient/tools/clickdetector.h"
#include "libclient/tools/enums.h"
#include "libclient/tools/tool.h"
#include <QRect>

namespace tools {

class CropTool final : public Tool {
public:
	static constexpr int HANDLE_SIZE = 50;

	struct Properties {
		bool grow = false;
		bool constrain = false;
		bool center = false;
	};

	CropTool(ToolController &owner);

	void begin(const BeginParams &params) override;
	void motion(const MotionParams &params) override;
	void modify(const ModifyParams &params) override;
	void hover(const HoverParams &params) override;
	void end(const EndParams &params) override;

	void finishMultipart() override;
	void cancelMultipart() override;
	void undoMultipart() override;
	void redoMultipart() override;
	bool isMultipart() const override;
	void finish() override;

	void offsetActiveTool(int x, int y) override;

	void setProperties(const Properties &props);
	void setCropArea(QRect cropArea);
	void setDefaultActionName(const QString &defaultActionName);

	qreal aspectRatio() const { return m_aspectRatio; }

	QRect previousCropArea() const { return m_previousCropArea; }
	bool hasPreviousCropArea() const { return !m_previousCropArea.isEmpty(); }

private:
	static constexpr int MAX_RECT_STACK_DEPTH = 250;
	static constexpr qreal OUTSIDE_DRAG_THRESHOLD = 50.0;

	struct State {
		QPoint start;
		QPoint end;
	};

	// Pushes the current rectangle onto the undo stack if it's different than
	// the previous one. The crop rectangle can change due to external
	// influences, such as the spinners in the tool settings, so this push is
	// also attempted at the start of a crop, undo and redo operation.
	void maybePushCurrentRect();
	QRect rectStackTop() const;

	void updateDrag(const QPointF &point, bool constrain, bool center);
	QRect applyCornerDrag(
		QPoint target, QPoint opposite, bool constrain, bool center) const;
	bool isDragging() const { return m_dragHandle != Handle::None; }

	void updateHoverHandle(const QPointF &point);
	Handle getHandleAt(
		const QPointF &point, qreal zoom, QPointF *outOffset = nullptr) const;

	void updateCursor(Handle handle);
	QCursor getHandleCursor(Handle handle) const;
	QCursor getArrowCursor(qreal angle) const;
	QCursor getAngleCursor(
		qreal angle, const QCursor &cursorH, const QCursor &cursorV,
		const QCursor &cursorDiagB, const QCursor &cursorDiagF) const;

	QPoint floorPoint(QPointF point);
	QRect getCurrentRect() const;
	QRect getConstraintRect() const;

	void updateAspectRatio();

	static QRect pointsToRect(QPoint a, QPoint b)
	{
		return QRect(
			QPoint(qMin(a.x(), b.x()), qMin(a.y(), b.y())),
			QPoint(qMax(a.x(), b.x()), qMax(a.y(), b.y())));
	}

	static bool isCornerHandle(Handle handle)
	{
		switch(handle) {
		case Handle::TopLeft:
		case Handle::TopRight:
		case Handle::BottomRight:
		case Handle::BottomLeft:
			return true;
		default:
			return false;
		}
	}

	ClickDetector m_clickDetector;
	QVector<QRect> m_rectStack;
	QString m_defaultActionName;
	Properties m_props;
	QRect m_cropArea;
	QRect m_previousCropArea;
	QRect m_dragStartCropArea;
	QPointF m_dragStartPoint;
	QPointF m_dragStartViewPos;
	QPointF m_dragLastPoint;
	qreal m_angle = 0.0;
	qreal m_zoom = 1.0;
	qreal m_aspectRatio = 0.0;
	Handle m_hoverHandle = Handle::None;
	Handle m_dragHandle = Handle::None;
	int m_rectStackTop = -1;
	bool m_swapDiagonal = false;
	bool m_active = false;
	bool m_right = false;
	bool m_pending = false;
};

}

#endif
