// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef DESKTOP_VIEW_CANVASSCENE_H
#define DESKTOP_VIEW_CANVASSCENE_H
#include "desktop/scene/hudhandler.h"
#include "libclient/canvas/selectionmodel.h"
#include <QColor>
#include <QElapsedTimer>
#include <QGraphicsScene>
#include <QHash>

class QPainterPath;
class QTransform;

namespace canvas {
class CanvasModel;
}

namespace drawdance {
class AnnotationList;
class SelectionSet;
}

namespace drawingboard {
class AnchorLineItem;
class AnnotationItem;
class BaseItem;
class ColorPickItem;
class CropItem;
#ifdef HAVE_EMULATED_BITMAP_CURSOR
class CursorItem;
#endif
class LaserTrailItem;
class LiquifyItem;
class MaskPreviewItem;
class OutlineItem;
class PathPreviewItem;
class PivotItem;
class SelectionItem;
class TransformItem;
class UserMarkerItem;
}

namespace view {

class CanvasScene final : public QGraphicsScene, public HudScene {
	Q_OBJECT
	using AnchorLineItem = drawingboard::AnchorLineItem;
	using AnnotationItem = drawingboard::AnnotationItem;
	using BaseItem = drawingboard::BaseItem;
	using BaseObject = drawingboard::BaseObject;
	using CatchupItem = drawingboard::CatchupItem;
	using ColorPickItem = drawingboard::ColorPickItem;
	using CropItem = drawingboard::CropItem;
#ifdef HAVE_EMULATED_BITMAP_CURSOR
	using CursorItem = drawingboard::CursorItem;
#endif
	using LaserTrailItem = drawingboard::LaserTrailItem;
	using LiquifyItem = drawingboard::LiquifyItem;
	using MaskPreviewItem = drawingboard::MaskPreviewItem;
	using NoticeItem = drawingboard::NoticeItem;
	using OutlineItem = drawingboard::OutlineItem;
	using PathPreviewItem = drawingboard::PathPreviewItem;
	using PivotItem = drawingboard::PivotItem;
	using SelectionItem = drawingboard::SelectionItem;
	using ToggleItem = drawingboard::ToggleItem;
	using TransformItem = drawingboard::TransformItem;
	using UserMarkerItem = drawingboard::UserMarkerItem;

public:
	explicit CanvasScene(bool software, QObject *parent = nullptr);

	void setCanvasModel(canvas::CanvasModel *canvasModel);
	void setCanvasTransform(const QTransform &canvasTransform);
	void setZoom(qreal zoom);

	void setCanvasVisible(bool canvasVisible);
	void setShowAnnotations(bool showAnnotations);
	void setShowAnnotationBorders(bool showAnnotationBorders);
	void setShowUserMarkers(bool showUserMarkers);
	void setShowUserNames(bool showUserNames);
	void setShowUserLayers(bool showUserLayers);
	void setShowUserAvatars(bool showUserAvatars);
	void setEvadeUserCursors(bool evadeUserCursors);
	void setShowOwnUserMarker(bool showOwnUserMarker);
	void setShowLaserTrails(bool showLaserTrails);
	void setShowSelectionMask(bool showSelectionMask);
	void setUserMarkerPersistence(int userMarkerPersistence);

	void setAnchorLine(const QVector<QPointF> &points, int activeIndex);
	void setAnchorLineActiveIndex(int activeIndex);
	void setMaskPreview(const QPoint &pos, const QImage &mask);
	void setPathPreview(const QPainterPath &path);

	bool isCursorOnCanvas() const { return m_cursorOnCanvas; }
	void setCursorOnCanvas(bool cursorOnCanvas);
	const QPointF &cursorPos() const { return m_cursorPos; }
	void setCursorPos(const QPointF &cursorPos);
	void setOutline(
		bool visibleInMode, const QPointF &pos, qreal rotation,
		qreal outlineSize, qreal outlineWidth, bool square);

	void setForegroundColor(const QColor &foregroundColor);
	void setComparisonColor(const QColor &comparisonColor);
	void showColorPick(int source, const QPointF &pos);
	void hideColorPick();
	void setColorPickVisibility(int colorPickVisibility);
	bool setColorAdjust(bool visible, const QPointF &pos);

#ifdef HAVE_EMULATED_BITMAP_CURSOR
	void setCursor(const QCursor &cursor);
#endif

	void setActiveAnnotation(int annotationId);
	AnnotationItem *getAnnotationItem(int annotationId);

	void setSelectionIgnored(bool selectionIgnored);

	void
	setTransformToolState(int mode, int handle, bool dragging, bool pivotShown);

	void setCropArea(QRect cropArea);
	void setCropGuides(int cropGuides);

	HudHandler *hud() { return m_hud; }
	QRectF hudSceneRect() const override;
	QPointF hudCursorPos() const override;
	bool hudCursorOnCanvas() const override;
	void hudAddItem(BaseItem *item) override;
	void hudRemoveItem(BaseItem *item) override;
	void hudAddObject(BaseObject *object) override;
	void hudRemoveObject(BaseObject *object) override;

signals:
	void annotationResized(int id);
	void annotationDeleted(int id);

private:
	void addSceneItem(BaseItem *item);
	void removeSceneItem(BaseItem *item);

	void onUserJoined(int id);
	void
	onCursorMoved(unsigned int flags, int userId, int layerId, int x, int y);
	void onLaserTrail(int userId, int persistence, const QColor &color);

	void setSelection(const QSharedPointer<canvas::SelectionMask> &mask);
	void onTransformChanged();

	void onAnnotationsChanged(const drawdance::AnnotationList &al);
	void onPreviewAnnotation(int annotationId, const QRect &shape);

	void advanceAnimations();

	HudHandler *const m_hud;
	canvas::CanvasModel *m_canvasModel = nullptr;

	QGraphicsItemGroup *m_canvasGroup;

	const bool m_software;
	bool m_canvasVisible = true;
	bool m_showAnnotations = true;
	bool m_showAnnotationBorders = false;
	bool m_showUserMarkers = true;
	bool m_showUserNames = true;
	bool m_showUserLayers = true;
	bool m_showUserAvatars = true;
	bool m_evadeUserCursors = true;
	bool m_showOwnUserMarker = false;
	bool m_showLaserTrails = true;
	bool m_cursorOnCanvas = false;
	bool m_selectionIgnored = false;
	bool m_showSelectionMask = false;
	int m_userMarkerPersistence = 1000;
	int m_colorPickVisibility;
	int m_cropGuides;
	qreal m_zoom = 1.0;
	QPointF m_cursorPos;
	QString m_currentLayerTitle;
	QHash<int, UserMarkerItem *> m_userMarkers;
	QHash<int, LaserTrailItem *> m_activeLaserTrails;

	AnchorLineItem *m_anchorLine = nullptr;
	MaskPreviewItem *m_maskPreview = nullptr;
	PathPreviewItem *m_pathPreview = nullptr;
	SelectionItem *m_selection = nullptr;
	TransformItem *m_transform = nullptr;
	PivotItem *m_pivot = nullptr;
	LiquifyItem *m_liquify = nullptr;
	CropItem *m_crop = nullptr;
	OutlineItem *m_outline = nullptr;
	ColorPickItem *m_colorPick = nullptr;
	QColor m_foregroundColor;
	QColor m_comparisonColor;

#ifdef HAVE_EMULATED_BITMAP_CURSOR
	CursorItem *m_cursorItem;
#endif

	QElapsedTimer m_animationElapsedTimer;
};

}

#endif
