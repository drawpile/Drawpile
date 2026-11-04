// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LIBCLIENT_TOOLS_TRANSFORM_H
#define LIBCLIENT_TOOLS_TRANSFORM_H
#include "libclient/net/message.h"
#include "libclient/tools/clickdetector.h"
#include "libclient/tools/enums.h"
#include "libclient/tools/tool.h"
#include "libclient/utils/transformquad.h"
#include <QCursor>
#include <QPixmap>
#include <QVector>

namespace canvas {
class TransformModel;
}

namespace io {
namespace clip {
struct TransformState;
}
}

namespace net {
class Client;
}

namespace tools {

class TransformTool final : public Tool {
public:
	static constexpr int HANDLE_SIZE = 25;
	enum class Mode { Scale, Distort, Move };

	TransformTool(ToolController &owner);

	void begin(const BeginParams &params) override;
	void motion(const MotionParams &params) override;
	void modify(const ModifyParams &params) override;
	void hover(const HoverParams &params) override;
	void end(const EndParams &params) override;

	bool copyCut(bool cut) override;

	void finishMultipart() override;
	void cancelMultipart() override;
	void undoMultipart() override;
	void redoMultipart() override;
	bool isMultipart() const override;

	void offsetActiveTool(int x, int y) override;

	void beginTemporaryMove(
		Tool::Type toolToReturnTo, bool onlyMask, bool quickMove,
		const QCursor &outsideMoveCursor);
	void beginTemporaryPaste(
		Tool::Type toolToReturnTo, const QRect &srcBounds, const QImage &image,
		const io::clip::TransformState *state = nullptr);
	void clearTemporary();

	bool handleDeselect(bool finish);

	Mode mode() const { return m_mode; }
	void setMode(Mode mode);

	bool constrain() const { return m_constrain; }
	void setConstrain(bool constrain) { m_constrain = constrain; }

	bool center() const { return m_center; }
	void setCenter(bool center) { m_center = center; }

	void setPivotShown(bool pivotShown);
	void resetPivot();

	void setFeatureAccess(bool canTransform) { m_canTransform = canTransform; }
	void setForceMove(bool forceMove) { m_forceMove = forceMove; }
	void setApplyOnEnd(bool applyOnEnd) { m_applyOnEnd = applyOnEnd; }

	void mirror();
	void flip();
	void rotateCw();
	void rotateCcw();
	void shrinkToView(const QRectF &viewBounds);
	void stamp() override;

	void setArrangeParams(
		const TransformQuad::ArrangeParams &inAp, unsigned int arrangeFlags);

	static bool
	checkHandleSize(int handleSize, qreal zoom, qreal &outHandleSize);

	static void checkHandleAt(
		const QPointF &point, qreal size, Handle &inOutClosestHandle,
		qreal &inOutClosestDistance, QPointF &outOffset,
		Handle consideredHandle, const QPointF &consideredPoint);

	static void checkHandleEdgeAt(
		const QPointF &point, qreal size, Handle &inOutClosestHandle,
		qreal &inOutClosestDistance, QPointF &outOffset,
		Handle consideredHandle, const QLineF &consideredEdge);

	static void checkHandleInsideOutside(
		const QPointF &point, const TransformQuad &quad,
		Handle &inOutClosestHandle, QPointF &outOffset);

	static QCursor getAngleCursorFor(
		qreal quadAngle, qreal viewAngle, bool swapDiagonal,
		const QCursor &cursorH, const QCursor &cursorV,
		const QCursor &cursorDiagB, const QCursor &cursorDiagF);

private:
	static constexpr int MAX_QUAD_STACK_DEPTH = 250;

	Mode effectiveMode() const;

	bool isTransformActive() const;
	canvas::TransformModel *getActiveTransformModel() const;
	canvas::TransformModel *
	tryBeginMove(bool firstClick, bool onlyMask, Mode mode);
	void tryBeginPaste(
		const QRect &srcBounds, const QImage &image,
		const io::clip::TransformState *state = nullptr);
	void endTransform(canvas::TransformModel *transform, bool applied);

	bool checkAndSend(net::Client *client, const net::MessageList &msgs);

	void updateHoverHandle(
		const canvas::TransformModel *transform, const QPointF &point);

	void emitCurrentStateChange(const canvas::TransformModel *transform);

	void
	emitStateChange(const canvas::TransformModel *transform, Handle handle);

	QCursor getHandleCursor(
		const canvas::TransformModel *transform, Handle handle) const;

	QCursor getTransformHandleCursor(
		const canvas::TransformModel *transform, Handle handle) const;

	QCursor getDistortHandleCursor(
		const canvas::TransformModel *transform, Handle handle) const;

	QCursor getMoveHandleCursor(Handle handle) const;

	QCursor getCommonHandleCursor(
		const canvas::TransformModel *transform, Handle handle) const;

	QCursor getArrowCursor(qreal angle) const;

	QCursor getShearCursor(qreal angle) const;

	QCursor getAngleCursor(
		qreal angle, const QCursor &cursorH, const QCursor &cursorV,
		const QCursor &cursorDiagB, const QCursor &cursorDiagF) const;

	const TransformQuad &
	getCursorQuad(const canvas::TransformModel *transform) const;

	bool isDragging() const { return m_dragHandle != Handle::None; }

	void
	startDrag(const canvas::TransformModel *transform, const QPointF &point);

	void continueDrag(
		canvas::TransformModel *transform, bool constrain, bool center);

	void continueDragTransform(
		canvas::TransformModel *transform, bool constrain, bool center);

	void continueDragDistort(canvas::TransformModel *transform, bool constrain);

	void continueDragCommon(canvas::TransformModel *transform, bool constrain);

	void dragMove(canvas::TransformModel *transform, bool constrain);

	void dragRotate(canvas::TransformModel *transform, bool constrain);

	void dragShear(canvas::TransformModel *transform);

	void dragScaleEdge(canvas::TransformModel *transform, bool center);

	void dragScaleCorner(
		canvas::TransformModel *transform, bool constrain, bool center);

	void dragDistort(canvas::TransformModel *transform, bool constrain);

	void dragPivot(canvas::TransformModel *transform, bool constrain);

	QPointF getConstrainedEdgeDelta(
		const QPointF &prevPoint, const QPointF &nextPoint,
		const QPointF &delta) const;

	static QPointF getPointAlongAxis(const QLineF &axis, const QPointF &target);

	static QPolygonF rotateQuadAround(
		const TransformQuad &quad, qreal angle, const QPointF &center);

	static QPointF
	calculateRelativePivot(const TransformQuad &quad, const QPointF &pivotPos);

	static QPointF
	calculateEdgeDragPoint(QPointF p, QPointF pivotPos, qreal sx, qreal sy);

	static qreal crossProduct(const QLineF &a, const QLineF &b);

	void updateQuad(
		canvas::TransformModel *transform, const QPolygonF &target,
		const QPointF &pivot);

	void pushQuad(canvas::TransformModel *transform);

	void flushArrangeQuad(canvas::TransformModel *transform);

	Handle getHandleAt(
		const canvas::TransformModel *transform, const QPointF &point,
		qreal zoom, QPointF *outOffset = nullptr) const;

	static QPointF getQuadHandlePoint(
		const TransformQuad &quad, Handle handle, const QPointF &targetPoint);

	void returnToPreviousTool();

	QCursor m_outsideMoveCursor = Qt::ArrowCursor;
	QVector<TransformQuad> m_quadStack;
	int m_quadStackTop = -1;
	Mode m_mode = Mode::Scale;
	bool m_invertMode = false;
	bool m_canTransform = true;
	bool m_swapDiagonal = false;
	bool m_firstClick = false;
	bool m_forceMove = false;
	bool m_applyOnEnd = false;
	bool m_constrain = false;
	bool m_center = false;
	bool m_pivotShown = true;
	qreal m_angle = 0.0;
	qreal m_zoom = 1.0;
	Handle m_hoverHandle = Handle::Invalid;
	Handle m_dragHandle = Handle::None;
	QPointF m_dragStartPoint;
	QPointF m_dragCurrentPoint;
	QPointF m_dragStartHandlePoint;
	QPointF m_dragStartOffset;
	TransformQuad m_dragStartQuad;
	TransformQuad m_arrangeParamsDstQuad;
	ClickDetector m_clickDetector;
	Handle m_doubleClickHandle = Handle::None;
	Tool::Type m_toolToReturnTo = Tool::Type::_LASTTOOL;
	unsigned int m_arrangeFlags = 0u;
};

}

#endif
