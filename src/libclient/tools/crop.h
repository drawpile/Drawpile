// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LIBCLIENT_TOOLS_CROP_H
#define LIBCLIENT_TOOLS_CROP_H
#include "libclient/tools/enums.h"
#include "libclient/tools/tool.h"

namespace tools {

class CropTool final : public Tool {
public:
	static constexpr int HANDLE_SIZE = 50;

	struct Properties {
		bool grow = false;
	};

	CropTool(ToolController &owner);

	void begin(const BeginParams &params) override;
	void motion(const MotionParams &params) override;
	void hover(const HoverParams &params) override;
	void end(const EndParams &params) override;

	void finishMultipart() override;
	void cancelMultipart() override;
	void undoMultipart() override;
	void redoMultipart() override;
	bool isMultipart() const override;
	void finish() override;

	void setProperties(const Properties &props);
	void setCropArea(QRect cropArea);

private:
	struct State {
		QPoint start;
		QPoint end;
	};

	void updateDrag(const QPointF &point);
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

	static QRect pointsToRect(QPoint a, QPoint b)
	{
		return QRect(
			QPoint(qMin(a.x(), b.x()), qMin(a.y(), b.y())),
			QPoint(qMax(a.x(), b.x()), qMax(a.y(), b.y())));
	}

	Properties m_props;
	QRect m_cropArea;
	QRect m_dragStartCropArea;
	QPointF m_dragStartPoint;
	qreal m_angle = 0.0;
	qreal m_zoom = 1.0;
	Handle m_hoverHandle = Handle::None;
	Handle m_dragHandle = Handle::None;
	bool m_swapDiagonal = false;
	bool m_active = false;
};

}

#endif
