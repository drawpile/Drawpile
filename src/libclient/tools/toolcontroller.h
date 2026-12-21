// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef LIBCLIENT_TOOLS_TOOLCONTROLLER_H
#define LIBCLIENT_TOOLS_TOOLCONTROLLER_H
#include "libclient/brushes/brush.h"
#include "libclient/canvas/acl.h"
#include "libclient/tools/tool.h"
#include "libclient/utils/kis_cubic_curve.h"
#include "libclient/utils/transformparams.h"
#include <QColor>
#include <QObject>
#include <QPainterPath>
#include <QSet>
#include <QThreadPool>

class QCursor;
struct DP_BrushEngineStrokeParams;
struct DP_StrokeEngineStrokeParams;
struct DP_LayerContent;

namespace canvas {
class CanvasModel;
}

namespace drawdance {
class BrushEngine;
class LiquifyWorker;
class StrokeEngine;
class StrokeWorker;
}

namespace net {
class Client;
}

namespace tools {

class CropTool;
class LiquifyTool;
class Tool;
class TransformTool;

/**
 * @brief The ToolController dispatches user input to the currently active tool
 */
class ToolController final : public QObject {
	Q_PROPERTY(
		QCursor activeToolCursor READ activeToolCursor()
			NOTIFY toolCursorChanged)
	Q_PROPERTY(
		int activeLayer READ activeLayer WRITE setActiveLayer NOTIFY
			activeLayerChanged)
	Q_PROPERTY(
		int activeAnnotation READ activeAnnotation WRITE setActiveAnnotation
			NOTIFY activeAnnotationChanged)
	Q_PROPERTY(
		brushes::ActiveBrush activeBrush READ activeBrush WRITE setActiveBrush
			NOTIFY activeBrushChanged)
	Q_PROPERTY(
		canvas::CanvasModel *model READ model WRITE setModel NOTIFY
			modelChanged)

	Q_OBJECT
public:
	enum class SelectionDragMode { Select, Move };
	enum class SelectionSource { Merged, MergedWithoutBackground, Layer };

	struct SelectionParams {
		bool antiAlias = true;
		int dragMode = int(SelectionDragMode::Move);
		int defaultOp = 0;
		int size = -1;
		qreal opacity = 1.0;
		int tolerance = 0;
		int expansion = 0;
		int featherRadius = 0;
		int gap = 0;
		int source = int(SelectionSource::Layer);
		int kernel = 0;
		bool continuous = true;
	};

	class Task : public QObject {
	public:
		virtual ~Task() override {}
		virtual void run() = 0;
		virtual void finished() = 0;
	};

// On most platforms, tablet input comes at a very high precision and frequency,
// so some smoothing is sensible by default. On Android (at least on a Samsung
// Galaxy S6 Lite, a Samsung Galaxy S8 Ultra and reports from unknown devices)
// the input is already pretty smooth though, so we'll leave it at zero there.
#ifdef Q_OS_ANDROID
	static constexpr int DEFAULT_SMOOTHING = 0;
#else
	static constexpr int DEFAULT_SMOOTHING = 3;
#endif
	static constexpr int MAX_SMOOTHING = 20;

	static QString globalPressureCurveDefault;
	static const QString appleStylusPressureCurve;
	static const QString xiaomiStylusPressureCurve;

	explicit ToolController(net::Client *client, QObject *parent = nullptr);
	~ToolController() override;

	void cancelActiveTool();
	void finishActiveTool();
	void cancelDrawing();

	void setActiveTool(Tool::Type tool);
	Tool::Type activeTool() const;

	QCursor activeToolCursor() const;
	Capabilities activeToolCapabilities() const;

	void setActiveLayer(int id);
	int activeLayer() const { return m_activeLayer; }

	void setActiveAnnotation(int id);
	int activeAnnotation() const { return m_activeAnnotation; }

	void setFreehandRightClickAction(int freehandRightClickAction);
	int freehandRightClickAction() const { return m_freehandRightClickAction; }

	void setSelectionEditActive(bool selectionEditActive);
	bool isSelectionEditActive() const { return m_selectionEditActive; }

	void setSelectionMaskingEnabled(bool selectionMaskingEnabled);
	bool isSelectionMaskingEnabled() const { return m_selectionMaskingEnabled; }

	void setSelectionMaskColor(const QColor &selectionMaskColor);
	const QColor &selectionMaskColor() const { return m_selectionMaskColor; }

	int activeLayerOrSelection() const;
	bool activeLayerAlphaLock() const;

	void setSelectedLayers(const QSet<int> &selectedLayers);
	const QSet<int> &selectedLayers() const { return m_selectedLayers; }

	void setActiveBrush(const brushes::ActiveBrush &b);
	const brushes::ActiveBrush &activeBrush() const { return m_activebrush; }

	void setForegroundColor(const QColor &color);
	const QColor &foregroundColor() const { return m_foregroundColor; }

	void setBackgroundColor(const QColor &color);
	const QColor &backgroundColor() const { return m_backgroundColor; }

	bool isDrawing() const { return m_drawing; }

	void setInterpolateInputs(bool interpolateInputs);

	void setStabilizerUseBrushSampleCount(bool stabilizerUseBrushSampleCount);
	bool stabilizerUseBrushSampleCount()
	{
		return m_stabilizerUseBrushSampleCount;
	}

	void setStabilizationMode(brushes::StabilizationMode stabilizationMode);
	int stabilizationMode() { return m_stabilizationMode; }

	void setStabilizerSampleCount(int stabilizerSampleCount);
	int stabilizerSampleCount() { return m_stabilizerSampleCount; }

	void setStabilizerVelocityEnabled(bool stabilizerVelocityEnabled);
	void setStabilizerVelocityCurveFromString(const QString &s);
	void setStabilizerVelocityAdjustment(int stabilizerVelocityAdjustment);
	void setStabilizerVelocityMax(int stabilizerVelocityMax);

	void setSmoothing(int smoothing);
	int smoothing() { return m_smoothing; }

	void setFinishStrokes(bool finishStrokes);
	bool finishStrokes() { return m_finishStrokes; }

	void setModel(canvas::CanvasModel *model);
	canvas::CanvasModel *model() const { return m_model; }

	void setGlobalSmoothing(int smoothing);
	int globalSmoothing() const { return m_globalSmoothing; }

	void setMouseSmoothing(bool mouseSmoothing);

	void setDelayInitialDab(bool delayInitialDab);
	bool delayInitialDab() const { return m_delayInitialDab; }

	void setCancelDeselects(bool cancelDeselects);

	const TransformParams &transformParams() const { return m_transformParams; }
	void setTransformParams(const TransformParams &params);

	void setLiquifyParams(int interpolation);
	int liquifyInterpolation() const { return m_liquifyInterpolation; }

	const SelectionParams &selectionParams() const { return m_selectionParams; }
	void setSelectionParams(const SelectionParams &selectionParams);
	void setSelectionDefaultOp(int op);

	void setBrushSizeLimit(int brushSizeLimit);

	net::Client *client() const { return m_client; }

	Tool *getTool(Tool::Type type);
	CropTool *cropTool();
	LiquifyTool *liquifyTool();
	TransformTool *transformTool();

	//! Is there a multipart drawing operation in progress?
	bool isMultipartDrawing() const;

	/**
	 * Apply an offset to the position of the active tool
	 *
	 * This is used to correct the tool position when the canvas is
	 * resized while the local user is still drawing.
	 */
	void offsetActiveTool(int xOffset, int yOffset);

	/**
	 * Set the active brush in the Drawdance brush engine.
	 *
	 * The source parameter can be used to turn off stabilizer
	 * interference when drawing previews, shapes, lines and curves.
	 */
	void setBrushEngineBrush(drawdance::BrushEngine &be, Tool::Type source);
	void setStrokeWorkerBrush(
		drawdance::StrokeWorker &sw, Tool::Type source,
		DP_LayerContent *floodLcOrNull, double floodTolerance, int floodExpand,
		const QColor &colorOverride);
	void setStrokeEngineParams(
		drawdance::StrokeEngine &se, int stabilizerSampleCount = 0,
		int smoothing = 0);
	void setLiquifyWorkerStrokeParams(
		drawdance::LiquifyWorker &lw, qreal size, qreal amount, qreal hardness,
		qreal spacing, bool sizePressure, bool amountPressure,
		bool hardnessPressure);

	/**
	 * Runs the given task in the background. Takes over the task using
	 * setParent(), calls run() on it to execute it on a background thread and
	 * finished() on the main thread when it's done, then calls deleteLater().
	 */
	void executeAsync(Task *task);

	void requestSelect(const Tool::BeginParams &params, int type);

	void beginRectangleSelection();
	void beginPolygonSelection();

	void requestTransformMove(
		const Tool::BeginParams &params, bool maskOnly, bool quickMove);

	void beginTransformMove(bool applyOnEnd);

public slots:
	//! Start a new stroke
	void startDrawing(
		long long timeMsec, const QPointF &point, qreal pressure, qreal xtilt,
		qreal ytilt, qreal rotation, bool right, qreal angle, qreal zoom,
		bool mirror, bool flip, bool constrain, bool center,
		const QPointF &viewPos, int deviceType, bool eraserOverride);

	//! Continue a stroke
	void continueDrawing(
		long long timeMsec, const QPointF &point, qreal pressure, qreal xtilt,
		qreal ytilt, qreal rotation, bool constrain, bool center,
		const QPointF &viewPos);

	//! Stroke is held in the same-ish position
	void holdDrawing(
		long long timeMsec, const QPointF &point, qreal pressure, qreal xtilt,
		qreal ytilt, qreal rotation, bool constrain, bool center,
		const QPointF &viewPos);

	//! Modifier keys pressed during a stroke
	void modifyDrawing(bool constrain, bool center);

	//! Stylus hover (not yet drawing)
	void hoverDrawing(
		const QPointF &point, qreal angle, qreal zoom, bool mirror, bool flip,
		bool constrain, bool center);

	//! End a stroke
	void endDrawing(bool constrain, bool center);

	bool copyCut(bool cut);
	void undoRedo(bool redo);

	/**
	 * @brief Undo the latest part of a multipart drawing
	 *
	 * Multipart drawings are not committed until finishMultipartDrawing is
	 * called, so undoing is a local per-tool operation.
	 *
	 * @return false if there was nothing to undo
	 */
	bool undoMultipartDrawing();
	bool redoMultipartDrawing();

	//! Commit the current multipart drawing (if any)
	void finishMultipartDrawing();

	//! Cancel the current multipart drawing (if any)
	void cancelMultipartDrawing();

	void deselectDeletedAnnotation(int annotationId);

	//! Used to finish fills when merging layers or similar.
	void flushPreviewedActions();

	void stamp();

signals:
	void activeToolChanged(int type);
	void toolCapabilitiesChanged(unsigned int capabilities);
	void toolCursorChanged(const QCursor &cursor);
	void activeLayerChanged(int layerId);
	void activeAnnotationChanged(int annotationId);
	void activeBrushChanged(const brushes::ActiveBrush &);
	void selectionEditActiveChanged(bool selectionEditActive);
	void selectionDefaultOpChanged(int op);
	void transformToolStateChanged(
		int mode, int handle, bool dragging, bool pivotShown);
	void cropAreaChanged(QRect cropArea);
	void cropColorChanged(const QColor &cropColor);
	void modelChanged(canvas::CanvasModel *model);
	void globalSmoothingChanged(int smoothing);
	void stabilizerUseBrushSampleCountChanged(bool useBrushSampleCount);
	void actionCancelled();
	void deselectRequested();

	void foregroundColorChanged(const QColor &color);
	void colorUsed(const QColor &color);
	void currentBrushUsed();
	void showColorPickRequested(int source, const QPointF &pos);
	void hideColorPickRequested();
	void panRequested(int x, int y);
	void zoomStepsRequested(int steps, QPointF pos);
	void zoomToRectRequested(QRect rect);
	void scrubZoomRequested(qreal delta, QPointF pos);
	void resetRotationToolRequested(int rotationMode);
	void moveRotationToolRequested(
		const QPoint &point, const QPoint &lastPoint, bool invert);
	void anchorLineRequested(const QVector<QPointF> &points, int activeIndex);
	void anchorLineActiveIndexRequested(int activeIndex);
	void maskPreviewRequested(const QPoint &pos, const QImage &mask);
	void pathPreviewRequested(const QPainterPath &path);
	void selectRequested(int type);
	void cropRequested(const QString &actionName, bool onCursor);
	void transformRequested(bool maskOnly, bool startMove, bool quickMove);
	void toolSwitchRequested(tools::Tool::Type tool);
	void showMessageRequested(const QString &message);
	void toolNoticeRequested(const QString &text);
	void statusTextRequested(const QString &text);
	void deleteAnnotationRequested(int annotationId);

	void freehandMessagesAvailable();
	void floodFillStateChanged(bool running, bool pending);
	void floodFillDragChanged(bool dragging, int tolerance);
	void lassoFillUpdateRequested();
	void lassoFillStateChanged(bool pending);
	void gradientStateChanged(bool pending);
	void magicWandDragChanged(bool dragging, int tolerance);
	void toolStateChanged(int state);

	void asyncExecutionFinished(Task *task);

private slots:
	void updateLayerAlphaLock(int layerId, bool alphaLock);
	void updateSelection();
	void updateTransformPreview();
	void setTransformCutPreview(
		const QSet<int> &layerIds, const QRect &maskBounds, const QImage &mask);
	void clearTransformCutPreview();
	void clearTransformPreviews();
	void handleLiquifyStamp();
	void handleLiquifyCopyCut(bool cut);
	void cancelLiquify();
	void notifyAsyncExecutionFinished(Task *task);

private:
	void registerTool(Tool *tool);
	void updateSmoothing();
	void startDrawingFromHotSwapParams();
	void updateSelectionMaskingEnabled(bool compatibilityMode);
	const brushes::ActiveBrush &fillBrushEngineStrokeParams(
		Tool::Type source, DP_LayerContent *floodLcOrNull,
		double floodTolerance, int floodExpand,
		DP_BrushEngineStrokeParams &outStroke) const;

	void fillStabilizerVelocityParams(
		DP_StrokeEngineStrokeParams &inOutParams) const;

	DP_Curve *getStabilizerVelocityCurve() const;
	static DP_Curve *getStabilizerVelocityCurveCallback(void *user);

	Tool *m_toolbox[Tool::_LASTTOOL];
	net::Client *m_client;

	canvas::CanvasModel *m_model;

	brushes::ActiveBrush m_activebrush;
	Tool *m_activeTool;
	int m_activeLayer;
	int m_activeAnnotation;
	int m_freehandRightClickAction;
	QSet<int> m_selectedLayers;
	QColor m_foregroundColor = Qt::black;
	QColor m_backgroundColor = Qt::white;
	QColor m_selectionMaskColor = QColor(0, 170, 255);
	KisCubicCurve m_stabilizerVelocityCurve;
	qreal m_stabilizerVelocityAdjustment = 1.0;
	bool m_selectionEditActive = false;
	bool m_selectionMaskingEnabled = true;
	bool m_cancelDeselects = true;
	bool m_drawing;
	bool m_applyGlobalSmoothing;
	bool m_mouseSmoothing;
	bool m_delayInitialDab;
	bool m_lastConstrain = false;
	bool m_lastCenter = false;

	int m_globalSmoothing;
	bool m_interpolateInputs;
	brushes::StabilizationMode m_stabilizationMode;
	int m_stabilizerSampleCount;
	int m_stabilizerVelocityMax;
	int m_smoothing;
	int m_effectiveSmoothing;
	bool m_finishStrokes;
	bool m_stabilizerUseBrushSampleCount;
	bool m_stabilizerVelocityEnabled = false;

	int m_liquifyInterpolation;
	int m_transformPreviewIdsUsed;
	Tool::BeginParams m_hotSwapParams;
	SelectionParams m_selectionParams;
	TransformParams m_transformParams;

	QThreadPool m_threadPool;
	QAtomicInt m_taskCount;
};

}

#endif
