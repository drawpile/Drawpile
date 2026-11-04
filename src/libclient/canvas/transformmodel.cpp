// SPDX-License-Identifier: GPL-3.0-or-later
extern "C" {
#include <dpengine/image.h>
#include <dpengine/layer_props.h>
#include <dpengine/preview.h>
#include <dpmsg/blend_mode.h>
#include <dpmsg/ids.h>
}
#include "libclient/canvas/acl.h"
#include "libclient/canvas/blendmodes.h"
#include "libclient/canvas/canvasmodel.h"
#include "libclient/canvas/layerlist.h"
#include "libclient/canvas/paintengine.h"
#include "libclient/canvas/selectionmodel.h"
#include "libclient/canvas/transformmodel.h"
#include "libclient/drawdance/image.h"
#include "libclient/io/clipboard.h"
#include "libclient/utils/asynctaskrunnable.h"
#include "libclient/utils/scopedoverridecursor.h"
#include <QLoggingCategory>
#include <QPainter>
#include <QPointer>
#include <QThreadPool>

Q_LOGGING_CATEGORY(
	lcDpTransformModel, "net.drawpile.model.transform", QtWarningMsg)

namespace canvas {

namespace {
class LiquifyPreviewTask : public AsyncTask {
public:
	explicit LiquifyPreviewTask(
		const drawdance::LiquifyTransformer &liquifyTransformer,
		const drawdance::LiquifyState &liquifyState, int interpolation)
		: m_liquifyTransformer(liquifyTransformer)
		, m_liquifyState(liquifyState)
		, m_interpolation(interpolation)
	{
	}

	const drawdance::LiquifyTransformer liquifyTransformer() const
	{
		return m_liquifyTransformer;
	}

	bool changed() const { return m_changed; }

	AsyncTaskResult run() override
	{
		if(isCancelled()) {
			return AsyncTaskResult::cancelled();
		}
		m_changed = m_liquifyTransformer.apply(m_liquifyState, m_interpolation);
		return AsyncTaskResult::ok();
	}

private:
	drawdance::LiquifyTransformer m_liquifyTransformer;
	drawdance::LiquifyState m_liquifyState;
	const int m_interpolation;
	bool m_changed = false;
};
}

TransformModel::TransformModel(CanvasModel *canvas)
	: QObject(canvas)
	, m_canvas(canvas)
	, m_liquifyInterpolation(DP_MSG_TRANSFORM_REGION_MODE_NEAREST)
	, m_blendMode(DP_BLEND_MODE_NORMAL)
{
	LayerListModel *layerlist = canvas->layerlist();
	connect(
		layerlist, &LayerListModel::modelReset, this,
		&TransformModel::updateLayerIds);
	connect(
		layerlist, &LayerListModel::layerCheckStateToggled, this,
		&TransformModel::updateLayerIds);
	connect(
		&m_liquifyWorker, &drawdance::LiquifyWorker::updateRequested, this,
		&TransformModel::requestLiquifyPreviewUpdate, Qt::QueuedConnection);
	connect(
		&m_liquifyWorker, &drawdance::LiquifyWorker::undoLimitHit, this,
		&TransformModel::liquifyCancelRequested, Qt::DirectConnection);
	connect(
		&m_liquifyWorker, &drawdance::LiquifyWorker::displacementChanged, this,
		&TransformModel::liquifyDisplacementChanged, Qt::DirectConnection);
	connect(
		&m_liquifyWorker, &drawdance::LiquifyWorker::stampRequested, this,
		&TransformModel::liquifyStampRequested, Qt::DirectConnection);
	connect(
		&m_liquifyWorker, &drawdance::LiquifyWorker::copyCutRequested, this,
		&TransformModel::liquifyCopyCutRequested, Qt::DirectConnection);
}

bool TransformModel::isPreviewAccurate() const
{
	return m_previewAccurate && canPreviewAccurate();
}

bool TransformModel::canPreviewAccurate() const
{
	return !isLiquify() &&
		   (m_pasted || m_layerIds.size() <= DP_PREVIEW_TRANSFORM_COUNT);
}

const QImage &TransformModel::floatingImage()
{
	if(!m_pasted && m_floatingImage.isNull()) {
		m_floatingImageOffset = m_srcBounds.topLeft();
		switch(m_layerIds.size()) {
		case 0:
			break;
		case 1:
			m_floatingImage = getLayerImage(*m_layerIds.constBegin());
			break;
		default:
			m_floatingImage = getMergedImage();
			break;
		}
	}
	return m_floatingImage;
}

QImage TransformModel::layerImage(int layerId)
{
	if(m_layerIds.contains(layerId)) {
		QHash<int, QImage>::iterator it = m_layerImages.find(layerId);
		if(it == m_layerImages.end()) {
			QImage img = getLayerImage(layerId);
			m_layerImages.insert(layerId, img);
			return img;
		} else {
			return it.value();
		}
	} else {
		return QImage();
	}
}

void TransformModel::beginFromCanvas(
	const QRect &srcBounds, const QImage &mask, const QSet<int> &sourceLayerIds)
{
	clear();
	LayerListModel *layerlist = m_canvas->layerlist();
	layerlist->initCheckedLayers(sourceLayerIds);
	m_active = true;
	m_justApplied = false;
	m_lastArrangeFlags = 0u;
	m_srcBounds = srcBounds;
	m_dstQuad = TransformQuad(srcBounds);
	m_dstQuadValid = isQuadValid(m_dstQuad);
	m_mask = isMaskRelevant(mask) ? mask : QImage();
	setLayers(layerlist->checkedLayers());
}

void TransformModel::beginFloating(
	const QRect &srcBounds, const QImage &image,
	const io::clip::TransformState *state)
{
	clear();
	m_active = true;
	m_pasted = true;
	m_justApplied = false;
	m_lastArrangeFlags = 0u;
	m_srcBounds = srcBounds;
	if(state && !state->isNull()) {
		m_dstQuad = state->quad;
		m_opacity = state->opacity;
		m_blendMode = state->blendMode;
	} else {
		m_dstQuad = TransformQuad(srcBounds);
	}
	m_dstQuadValid = isQuadValid(m_dstQuad);
	m_floatingImage = image;
	m_floatingImageOffset = srcBounds.topLeft();
	m_canvas->layerlist()->clearCheckedLayers();
	Q_EMIT transformChanged(0u);
}

void TransformModel::beginLiquifyFromCanvas(
	const QRect &srcBounds, const QImage &mask, const QSet<int> &sourceLayerIds,
	int liquifyInterpolation, int undoDepth)
{
	LayerListModel *layerlist = m_canvas->layerlist();
	layerlist->initCheckedLayers(sourceLayerIds);
	m_active = true;
	m_justApplied = false;
	m_lastArrangeFlags = 0u;
	m_srcBounds = srcBounds;
	m_dstQuad = TransformQuad(srcBounds);
	m_dstQuadValid = isQuadValid(m_dstQuad);
	m_mask = isMaskRelevant(mask) ? mask : QImage();
	m_liquifyWorker.init(drawdance::Liquify::init(srcBounds), undoDepth);
	m_liquifyWorker.startThread();
	m_liquifyInterpolation = liquifyInterpolation;
	++m_liquifyPreviewId;
	m_liquifyPreviewRequested = false;
	m_liquifyPreviewPending = false;
	setLayers(layerlist->checkedLayers());
}

void TransformModel::beginLiquifyPaste(
	const drawdance::Liquify &liquify, const QImage &image,
	int liquifyInterpolation, int undoDepth)
{
	m_active = true;
	m_pasted = true;
	m_justApplied = false;
	m_lastArrangeFlags = 0u;
	m_srcBounds = liquify.maskBounds();
	m_dstQuad = TransformQuad(m_srcBounds);
	m_dstQuadValid = isQuadValid(m_dstQuad);
	m_liquifyFloatingSourceImage = image;
	m_liquifyWorker.init(liquify, undoDepth);
	m_liquifyWorker.startThread();
	m_liquifyInterpolation = liquifyInterpolation;
	++m_liquifyPreviewId;
	m_liquifyPreviewRequested = false;
	m_liquifyPreviewPending = false;
	Q_EMIT transformChanged(0u);
	Q_EMIT m_liquifyWorker.requestUpdate();
	Q_EMIT liquifyDisplacementChanged(liquify.displacement());
}

void TransformModel::setDeselectOnApply(bool deselectOnApply)
{
	if(m_active) {
		m_deselectOnApply = deselectOnApply;
	}
}

void TransformModel::setDstQuad(const TransformQuad &dstQuad)
{
	setDstQuadWithArrangeFlags(dstQuad, 0u);
}

void TransformModel::setDstQuadWithArrangeFlags(
	const TransformQuad &dstQuad, unsigned int arrangeFlags)
{
	if(m_active && !isLiquify()) {
		m_lastArrangeFlags = arrangeFlags;
		TransformQuad result = dstQuad.round();
		if(result != m_dstQuad && !result.boundingRect().isEmpty()) {
			m_dstQuad = result;
			m_dstQuadValid = isQuadValid(result);
			m_justApplied = false;
			Q_EMIT transformChanged(arrangeFlags);
		}
	} else {
		qCWarning(lcDpTransformModel, "setDstQuad: transform not active");
	}
}

void TransformModel::setPreviewAccurate(bool previewAccurate)
{
	if(previewAccurate != m_previewAccurate) {
		m_previewAccurate = previewAccurate;
		if(isTransformActive()) {
			Q_EMIT transformChanged(m_lastArrangeFlags);
		}
	}
}

void TransformModel::setLiquifyInterpolation(int liquifyInterpolation)
{
	if(liquifyInterpolation != m_liquifyInterpolation) {
		m_liquifyInterpolation = liquifyInterpolation;
		if(isLiquifyActive()) {
			requestLiquifyPreviewUpdate();
		}
	}
}

void TransformModel::setBlendMode(int blendMode)
{
	if(blendMode != m_blendMode) {
		m_blendMode = blendMode;
		Q_EMIT transformChanged(m_lastArrangeFlags);
	}
}

void TransformModel::setOpacity(qreal opacity)
{
	if(opacity != m_opacity) {
		m_opacity = opacity;
		Q_EMIT transformChanged(m_lastArrangeFlags);
	}
}

void TransformModel::applyOffset(int x, int y)
{
	if(m_active) {
		if(m_liquifyWorker.isNull()) {
			m_srcBounds.translate(x, y);
			m_dstQuad.applyOffset(x, y);
			Q_EMIT transformChanged(m_lastArrangeFlags);
		} else {
			m_liquifyCanvasOffset += QPoint(x, y);
			Q_EMIT transformChanged(m_lastArrangeFlags);
		}
	}
}

QVector<net::Message> TransformModel::applyActiveTransform(
	uint8_t contextId, int layerId, const TransformParams &params, bool stamp,
	bool *outMovedSelection)
{
	if(m_active && m_dstQuadValid) {
		utils::ScopedOverrideCursor waitCursor;
		if(isLiquify()) {
			return applyLiquify(
				contextId, layerId, params.interpolation, stamp);
		} else if(m_pasted) {
			return applyFloating(
				contextId, layerId, params, stamp, outMovedSelection);
		} else {
			if(stamp) {
				if(isStampable()) {
					m_stamped = true;
				} else {
					qCWarning(
						lcDpTransformModel,
						"Attempt to stamp unstampable transform");
					return {};
				}
			}
			return applyFromCanvas(
				contextId, layerId, params, outMovedSelection);
		}
	} else {
		return {};
	}
}

void TransformModel::copyTransform(int handleMode, bool constrain, bool center)
{
	Q_ASSERT(isTransformActive());
	if(isStampable()) {
		io::clip::EditableMimeData edit;
		edit.setSourceImage(floatingImage());
		edit.setTransformState({
			dstQuad(),
			m_srcBounds,
			float(opacity()),
			blendMode(),
			handleMode,
			constrain,
			center,
		});
	}
}

void TransformModel::copyLiquify()
{
	Q_ASSERT(isLiquifyActive());
	if(isStampable()) {
		io::clip::EditableMimeData edit;
		if(m_pasted) {
			edit.setSourceImage(m_liquifyFloatingSourceImage);
		} else {
			edit.setSourceImage(getLayerImage(*m_layerIds.constBegin()));
		}
		edit.setLiquifyData(m_liquifyWorker.liquify().serialize());
	}
}

QVector<net::Message> TransformModel::cutSource(uint8_t contextId)
{
	Q_ASSERT(isActive());
	QVector<net::Message> msgs;
	if(!m_pasted && isStampable()) {
		msgs.reserve(2);
		applyCut(
			msgs, contextId, *m_layerIds.constBegin(), m_srcBounds.x(),
			m_srcBounds.y(), m_srcBounds.width(), m_srcBounds.height(), m_mask);
		if(!msgs.isEmpty()) {
			msgs.prepend(net::makeUndoPointMessage(contextId));
		}
	}
	return msgs;
}

bool TransformModel::isAllowedToApplyActiveTransform() const
{
	if(isLiquifyActive()) {
		const AclState *aclState = m_canvas->aclState();
		return aclState->canUseFeature(DP_FEATURE_PUT_IMAGE);
	} else if(isTransformActive() && m_dstQuadValid) {
		const AclState *aclState = m_canvas->aclState();
		if(m_pasted) {
			return aclState->canUseFeature(DP_FEATURE_PUT_IMAGE);
		} else if(aclState->canUseFeature(DP_FEATURE_REGION_MOVE)) {
			bool needsPutImage =
				isDstQuadBoundingRectAreaSizeOutOfBounds() ||
				(m_canvas->isCompatibilityMode() &&
				 (m_blendMode != int(DP_BLEND_MODE_NORMAL) || m_opacity < 1.0));
			return !needsPutImage ||
				   aclState->canUseFeature(DP_FEATURE_PUT_IMAGE);
		} else {
			return false;
		}
	} else {
		return true;
	}
}

void TransformModel::endActiveTransform(bool applied)
{
	if(m_active) {
		if(!m_pasted) {
			Q_EMIT transformCutCleared();
		}
		clear();
		m_justApplied = applied;
		m_canvas->layerlist()->clearCheckedLayers();
		Q_EMIT transformChanged(0u);
	}
}

TransformParams
TransformModel::getEffectiveTransformParams(TransformParams params) const
{
	if(params.interpolation != DP_MSG_TRANSFORM_REGION_MODE_NEAREST &&
	   m_dstQuadValid) {
		QTransform t;
		if(QTransform::quadToQuad(srcPolygon(), m_dstQuad.polygon(), t)) {
			t.setMatrix(
				t.m11(), t.m12(), t.m13(), t.m21(), t.m22(), t.m23(), 0.0, 0.0,
				t.m33());
			if(isRightAngleRotationOrReflection(t)) {
				params.interpolation = DP_MSG_TRANSFORM_REGION_MODE_NEAREST;
			}
		}
	}
	return params;
}

int TransformModel::getSingleLayerMoveId(int layerId) const
{
	if(m_layerIds.size() == 1) {
		QModelIndex idx = m_canvas->layerlist()->layerIndex(layerId);
		if(idx.isValid() && !idx.data(LayerListModel::IsGroupRole).toBool() &&
		   !idx.data(LayerListModel::IsCensoredInTreeRole).toBool() &&
		   !idx.data(LayerListModel::IsLockedRole).toBool()) {
			return *m_layerIds.constBegin();
		}
	}
	return 0;
}

TransformQuad::ArrangeParams TransformModel::getArrangeParams() const
{
	if(isTransformActive()) {
		return m_dstQuad.arrangeParams(srcQuad());
	} else {
		return TransformQuad::ArrangeParams();
	}
}

QVector<net::Message> TransformModel::applyFromCanvas(
	uint8_t contextId, int layerId, const TransformParams &params,
	bool *outMovedSelection)
{
	Q_ASSERT(m_active);
	Q_ASSERT(!m_pasted || m_stamped);
	bool identity = TransformQuad(m_srcBounds) == m_dstQuad;
	bool adjustsImage =
		m_blendMode != int(DP_BLEND_MODE_NORMAL) || m_opacity < 1.0;
	int singleLayerSourceId = getSingleLayerMoveId(layerId);
	if(!identity || adjustsImage ||
	   (singleLayerSourceId > 0 && singleLayerSourceId != layerId) ||
	   m_deselectOnApply) {
		int srcX = m_srcBounds.x();
		int srcY = m_srcBounds.y();
		int srcW = m_srcBounds.width();
		int srcH = m_srcBounds.height();
		int dstTopLeftX = qRound(m_dstQuad.topLeft().x());
		int dstTopLeftY = qRound(m_dstQuad.topLeft().y());
		bool moveContents = !m_pasted;
		bool alterSelection = !moveContents || !m_stamped;
		bool moveSelection = alterSelection && !m_deselectOnApply;
		bool needsMask = moveContents && !m_mask.isNull();
		bool sizeOutOfBounds = isDstQuadBoundingRectAreaSizeOutOfBounds();
		bool compatibilityMode = m_canvas->isCompatibilityMode();
		QVector<net::Message> msgs;
		msgs.reserve(1 + (moveContents ? 1 : 0) + (alterSelection ? 1 : 0));

		if(alterSelection && !moveSelection) {
			msgs.append(
				net::makeSelectionClearMessage(
					contextId, canvas::CanvasModel::MAIN_SELECTION_ID));
		}

		if(moveIsOnlyTranslated()) {
			if(moveSelection && !identity) {
				int selectionId = DP_selection_id_make(
					contextId, canvas::CanvasModel::MAIN_SELECTION_ID);
				msgs.append(
					net::makeMoveRectMessageCompat(
						contextId, selectionId, selectionId, srcX, srcY,
						dstTopLeftX, dstTopLeftY, srcW, srcH,
						uint8_t(DP_BLEND_MODE_NORMAL), 255, QImage(),
						compatibilityMode));
			}
			if(moveContents) {
				if(singleLayerSourceId > 0) {
					if(hasContentInSelection(singleLayerSourceId)) {
						applyMoveRect(
							msgs, contextId, layerId, singleLayerSourceId, srcX,
							srcY, dstTopLeftX, dstTopLeftY, srcW, srcH,
							needsMask ? m_mask : QImage(),
							compatibilityMode && adjustsImage);
					}
				} else {
					for(int layerIdToMove : m_layerIds) {
						if(hasContentInSelection(layerIdToMove)) {
							applyMoveRect(
								msgs, contextId, layerIdToMove, layerIdToMove,
								srcX, srcY, dstTopLeftX, dstTopLeftY, srcW,
								srcH, needsMask ? m_mask : QImage(),
								compatibilityMode && adjustsImage);
						}
					}
				}
			}
		} else {
			int dstTopRightX = qRound(m_dstQuad.topRight().x());
			int dstTopRightY = qRound(m_dstQuad.topRight().y());
			int dstBottomRightX = qRound(m_dstQuad.bottomRight().x());
			int dstBottomRightY = qRound(m_dstQuad.bottomRight().y());
			int dstBottomLeftX = qRound(m_dstQuad.bottomLeft().x());
			int dstBottomLeftY = qRound(m_dstQuad.bottomLeft().y());
			TransformParams effectiveParams =
				getEffectiveTransformParams(params);
			bool needsCutAndPaste = sizeOutOfBounds ||
									effectiveParams.interpolation ==
										DP_MSG_TRANSFORM_REGION_MODE_BINARY ||
									effectiveParams.interpolation ==
										DP_MSG_TRANSFORM_REGION_MODE_CLEAN_EDGE;
			if(moveSelection && !identity) {
				applyTransformRegionSelection(
					msgs, contextId, srcX, srcY, srcW, srcH, dstTopLeftX,
					dstTopLeftY, dstTopRightX, dstTopRightY, dstBottomRightX,
					dstBottomRightY, dstBottomLeftX, dstBottomLeftY,
					effectiveParams, needsCutAndPaste);
			}
			if(moveContents) {
				if(singleLayerSourceId > 0) {
					if(hasContentInSelection(singleLayerSourceId)) {
						applyTransformRegion(
							msgs, contextId, layerId, singleLayerSourceId, srcX,
							srcY, srcW, srcH, dstTopLeftX, dstTopLeftY,
							dstTopRightX, dstTopRightY, dstBottomRightX,
							dstBottomRightY, dstBottomLeftX, dstBottomLeftY,
							effectiveParams, needsMask ? m_mask : QImage(),
							needsCutAndPaste ||
								(compatibilityMode && adjustsImage));
					}
				} else {
					for(int layerIdToMove : m_layerIds) {
						if(hasContentInSelection(layerIdToMove)) {
							applyTransformRegion(
								msgs, contextId, layerIdToMove, layerIdToMove,
								srcX, srcY, srcW, srcH, dstTopLeftX,
								dstTopLeftY, dstTopRightX, dstTopRightY,
								dstBottomRightX, dstBottomRightY,
								dstBottomLeftX, dstBottomLeftY, effectiveParams,
								needsMask ? m_mask : QImage(),
								needsCutAndPaste ||
									(compatibilityMode && adjustsImage));
						}
					}
				}
			}
		}
		if(!msgs.isEmpty() && !containsNullMessages(msgs)) {
			msgs.prepend(net::makeUndoPointMessage(contextId));
			if(m_stamped && !m_pasted) {
				m_pasted = true;
				m_mask = QImage();
				QHash<int, QImage>::const_iterator imageIt =
					m_layerImages.constBegin();
				if(imageIt == m_layerImages.constEnd()) {
					QSet<int>::const_iterator idIt = m_layerIds.constBegin();
					if(idIt == m_layerIds.constEnd()) {
						m_floatingImage = QImage();
					} else {
						m_floatingImage = getLayerImage(*idIt);
					}
				} else {
					m_floatingImage = *imageIt;
				}
				m_floatingImageOffset = m_srcBounds.topLeft();
				m_layerImages.clear();
				m_layerIds.clear();
				m_canvas->layerlist()->clearCheckedLayers();
				Q_EMIT transformCutCleared();
				Q_EMIT transformChanged(0u);
			}
			if(outMovedSelection) {
				*outMovedSelection = moveSelection;
			}
			return msgs;
		}
	}
	return {};
}

void TransformModel::applyMoveRect(
	QVector<net::Message> &msgs, unsigned int contextId, int layerId,
	int sourceId, int srcX, int srcY, int dstTopLeftX, int dstTopLeftY,
	int srcW, int srcH, const QImage &mask, bool needsCutAndPaste) const
{
	if(!needsCutAndPaste) {
		net::Message msg = net::makeMoveRectMessageCompat(
			contextId, layerId, sourceId, srcX, srcY, dstTopLeftX, dstTopLeftY,
			srcW, srcH, uint8_t(getEffectiveBlendModeForLayer(layerId)),
			getUint8Opacity(), mask, m_canvas->isCompatibilityMode());
		// The message may be null if it ends up too large. Fall back to cutting
		// and pasting in that case, which can be done in smaller chunks.
		if(msg.isNull()) {
			needsCutAndPaste = true;
		} else {
			msgs.append(msg);
		}
	}

	if(needsCutAndPaste) {
		QImage img = getLayerImageWithMask(sourceId, mask);
		if(img.isNull()) {
			qCWarning(
				lcDpTransformModel,
				"applyMoveRect: image from layer %d is null", layerId);
		} else {
			applyCutAndPaste(
				msgs, contextId, layerId, sourceId, srcX, srcY, srcW, srcH,
				getEffectiveBlendModeForLayer(layerId), mask,
				QPoint(dstTopLeftX, dstTopLeftY), img);
		}
	}
}

void TransformModel::applyTransformRegion(
	QVector<net::Message> &msgs, unsigned int contextId, int layerId,
	int sourceId, int srcX, int srcY, int srcW, int srcH, int dstTopLeftX,
	int dstTopLeftY, int dstTopRightX, int dstTopRightY, int dstBottomRightX,
	int dstBottomRightY, int dstBottomLeftX, int dstBottomLeftY,
	const TransformParams &params, const QImage &mask,
	bool needsCutAndPaste) const
{
	TransformParams effectiveParams = getEffectiveTransformParams(params);

	if(!needsCutAndPaste) {
		net::Message msg = net::makeTransformRegionMessageCompat(
			contextId, layerId, sourceId, srcX, srcY, srcW, srcH, dstTopLeftX,
			dstTopLeftY, dstTopRightX, dstTopRightY, dstBottomRightX,
			dstBottomRightY, dstBottomLeftX, dstBottomLeftY,
			effectiveParams.interpolation,
			uint8_t(getEffectiveBlendModeForLayer(layerId)), getUint8Opacity(),
			mask, m_canvas->isCompatibilityMode());
		// The message may be null if it ends up too large. Fall back to cutting
		// and pasting in that case, which can be done in smaller chunks.
		if(msg.isNull()) {
			needsCutAndPaste = true;
		} else {
			msgs.append(msg);
		}
	}

	if(needsCutAndPaste) {
		QPoint offset;
		QImage img = drawdance::transformImage(
			getLayerImageWithMask(sourceId, mask),
			m_dstQuad.polygon().toPolygon(), effectiveParams, false, &offset);
		if(img.isNull()) {
			qCWarning(
				lcDpTransformModel,
				"applyTransformRegion: could not transform image: %s",
				DP_error());
		} else {
			applyCutAndPaste(
				msgs, contextId, layerId, sourceId, srcX, srcY, srcW, srcH,
				getEffectiveBlendModeForLayer(layerId), mask, offset, img);
		}
	}
}

void TransformModel::applyTransformRegionSelection(
	QVector<net::Message> &msgs, unsigned int contextId, int srcX, int srcY,
	int srcW, int srcH, int dstTopLeftX, int dstTopLeftY, int dstTopRightX,
	int dstTopRightY, int dstBottomRightX, int dstBottomRightY,
	int dstBottomLeftX, int dstBottomLeftY, const TransformParams &params,
	bool sizeOutOfBounds) const
{
	if(sizeOutOfBounds) {
		canvas::SelectionModel *selection = m_canvas->selection();
		if(selection->isValid()) {
			QPoint offset;
			QImage img = drawdance::transformImage(
				selection->image(), m_dstQuad.polygon().toPolygon(),
				getEffectiveTransformParams(params), false, &offset);
			if(img.isNull()) {
				qCWarning(
					lcDpTransformModel,
					"applyTransformRegionSelection: could not transform image: "
					"%s",
					DP_error());
			} else {
				applySelectionCutAndPaste(msgs, contextId, offset, img);
			}
		} else {
			qCWarning(
				lcDpTransformModel,
				"applyTransformRegionSelection: no valid selection");
		}
	} else {
		int selectionId = DP_selection_id_make(
			contextId, canvas::CanvasModel::MAIN_SELECTION_ID);
		msgs.append(
			net::makeTransformRegionMessageCompat(
				contextId, selectionId, selectionId, srcX, srcY, srcW, srcH,
				dstTopLeftX, dstTopLeftY, dstTopRightX, dstTopRightY,
				dstBottomRightX, dstBottomRightY, dstBottomLeftX,
				dstBottomLeftY,
				getEffectiveTransformParams(params).interpolation,
				uint8_t(DP_BLEND_MODE_NORMAL), 255, QImage(),
				m_canvas->isCompatibilityMode()));
	}
}

bool TransformModel::isDstQuadBoundingRectAreaSizeOutOfBounds() const
{
	QRect rect = m_dstQuad.boundingRect().toAlignedRect();
	// Some extra padding to make sure we're not hitting some edge case.
	long long width = rect.width() + 2LL;
	long long height = rect.height() + 2LL;
	if(width * height > DP_IMAGE_TRANSFORM_MAX_AREA) {
		return true;
	}

	// TODO: Remove the limit with twice canvas size in the next protocol
	// version. See canvas_state.c for a comment in that regard.
	if(m_canvas) {
		QSize canvasSize = m_canvas->size();
		long long canvasWidth = canvasSize.width();
		long long canvasHeight = canvasSize.height();
		if(width > canvasWidth * 2LL || height > canvasHeight * 2LL) {
			return true;
		}
	}

	return false;
}

void TransformModel::applyCut(
	QVector<net::Message> &msgs, unsigned int contextId, int sourceId, int srcX,
	int srcY, int srcW, int srcH, const QImage &mask) const
{
	if(mask.isNull()) {
		msgs.append(
			net::makeFillRectMessage(
				contextId, sourceId, DP_BLEND_MODE_ERASE, srcX, srcY, srcW,
				srcH, Qt::black));
	} else {
		net::makePutImageMessagesCompat(
			msgs, contextId, sourceId, DP_BLEND_MODE_ERASE, srcX, srcY, mask,
			m_canvas->isCompatibilityMode());
	}
}

QVector<net::Message> TransformModel::applyFloating(
	uint8_t contextId, int layerId, const TransformParams &params, bool stamp,
	bool *outMovedSelection)
{
	Q_ASSERT(m_active);
	Q_ASSERT(m_pasted);

	TransformParams effectiveParams = getEffectiveTransformParams(params);

	QPoint offset;
	QImage transformedImage = drawdance::transformImage(
		m_floatingImage, m_dstQuad.polygon().toPolygon(), effectiveParams,
		false, &offset);
	if(transformedImage.isNull()) {
		qCWarning(
			lcDpTransformModel, "applyFloating: could not transform image: %s",
			DP_error());
		return {};
	}

	applyOpacityToImage(transformedImage);

	QVector<net::Message> msgs;
	if(m_stamped && !stamp) {
		msgs = applyFromCanvas(
			contextId, layerId, effectiveParams, outMovedSelection);
	}

	// May be empty either if the transform wasn't stamped or if there was
	// nothing to modify about the selection. In both cases we still paste.
	if(msgs.isEmpty()) {
		msgs.reserve(2);
		msgs.append(net::makeUndoPointMessage(contextId));
	}

	net::makePutImageMessagesCompat(
		msgs, contextId, layerId, getEffectiveBlendModeForLayer(layerId),
		offset.x(), offset.y(), transformedImage,
		m_canvas->isCompatibilityMode());

	return msgs;
}

QVector<net::Message> TransformModel::applyLiquify(
	uint8_t contextId, int layerId, int interpolation, bool stamp)
{
	if(!isLiquify()) {
		return {};
	}

	if(stamp && !isStampable()) {
		qCWarning(lcDpTransformModel, "Attempt to stamp unstampable liquify");
		return {};
	}

	int singleLayerSourceId;
	if(m_pasted) {
		singleLayerSourceId = 0;
	} else {
		singleLayerSourceId = getSingleLayerMoveId(layerId);
		if(stamp && singleLayerSourceId == 0) {
			qCWarning(lcDpTransformModel, "Got no layer to stamp liquify with");
			return {};
		}
	}

	drawdance::Liquify liquify = m_liquifyWorker.liquify();
	drawdance::LiquifyState liquifyState = liquify.currentState();
	if(liquifyState.isNull()) {
		return {};
	}

	QVector<net::Message> msgs;
	msgs.reserve(m_layerIds.size() * 2 + 4);
	msgs.append(net::makeUndoPointMessage(contextId));

	if(!stamp && m_deselectOnApply) {
		msgs.append(
			net::makeSelectionClearMessage(
				contextId, canvas::CanvasModel::MAIN_SELECTION_ID));
	}

	// If the user only liquified a small part of the source and didn't change
	// layers somehow or moved the liquify around, we don't need to change the
	// entire area, just the part that was actually modified.
	QRect affectedSrcBounds;
	if(stamp || m_pasted || liquifyState.offset() != QPoint(0, 0) ||
	   (singleLayerSourceId != 0 && singleLayerSourceId != layerId)) {
		affectedSrcBounds = m_srcBounds;
	} else {
		affectedSrcBounds =
			m_srcBounds.intersected(liquifyState.changeBounds());
	}

	if(!affectedSrcBounds.isEmpty()) {
		QImage croppedMask;
		if(!m_mask.isNull()) {
			croppedMask = m_mask.copy(
				affectedSrcBounds.translated(-m_srcBounds.topLeft()));
		}

		drawdance::CanvasState canvasState =
			m_canvas->paintEngine()->historyCanvasState();

		if(m_pasted) {
			applyFloatingLiquify(
				msgs, liquifyState, contextId, layerId, affectedSrcBounds,
				interpolation);

		} else if(stamp) {
			if(canvasState.isBlankIn(
				   singleLayerSourceId, affectedSrcBounds, croppedMask)) {
				return {}; // Don't stamp nothingness, that's useless.
			}

			applyLiquifyCutAndPaste(
				msgs, liquifyState, contextId, layerId, singleLayerSourceId,
				affectedSrcBounds, croppedMask, interpolation,
				&m_liquifyFloatingSourceImage);
			if(!m_liquifyFloatingSourceImage.isNull()) {
				m_stamped = true;
				m_pasted = true;
				Q_EMIT transformCutCleared();
				Q_EMIT transformChanged(0u);
			}

		} else {
			if(singleLayerSourceId > 0) {
				if(!canvasState.isBlankIn(
					   singleLayerSourceId, affectedSrcBounds, croppedMask)) {
					applyLiquifyCutAndPaste(
						msgs, liquifyState, contextId, layerId,
						singleLayerSourceId, affectedSrcBounds, croppedMask,
						interpolation);
				}
			} else {
				for(int layerIdToLiquify : m_layerIds) {
					if(!canvasState.isBlankIn(
						   layerIdToLiquify, affectedSrcBounds, croppedMask)) {
						applyLiquifyCutAndPaste(
							msgs, liquifyState, contextId, layerIdToLiquify,
							layerIdToLiquify, affectedSrcBounds, croppedMask,
							interpolation);
					}
				}
			}
		}

		if(!stamp && (!m_pasted || m_stamped)) {
			canvas::SelectionModel *selection = m_canvas->selection();
			if(selection->isValid() && !m_deselectOnApply) {
				QImage srcImage = selection->image();
				drawdance::LiquifyTransformer liquifyTransformer =
					drawdance::LiquifyTransformer::init(
						m_srcBounds.x(), m_srcBounds.y(), srcImage);
				liquifyTransformer.apply(liquifyState, interpolation);

				QPoint dstPos;
				QImage dstImage = liquifyTransformer.targetImage(dstPos);
				if(dstImage.isNull()) {
					qCWarning(
						lcDpTransformModel,
						"applyLiquify: null selection image");
				} else if(
					dstPos == m_srcBounds.topLeft() && dstImage == srcImage) {
					// Nothing changed about the selection, nothing to do.
					// Pretty likely case, since the user may have selected
					// everything and just liquified some small part in the
					// middle.
				} else {
					applySelectionCutAndPaste(
						msgs, contextId, dstPos + m_liquifyCanvasOffset,
						dstImage);
				}
			}
		}
	}

	return msgs;
}

void TransformModel::applyLiquifyCutAndPaste(
	QVector<net::Message> &msgs, const drawdance::LiquifyState &liquifyState,
	unsigned int contextId, int layerId, int sourceId, QRect bounds,
	const QImage &mask, int interpolation, QImage *outSourceImage)
{
	QRect offsetBounds = bounds.translated(m_liquifyCanvasOffset);
	QImage srcImage =
		getLayerImageWithMaskAndBounds(sourceId, mask, offsetBounds);

	// This is used to set the floating liquify image.
	if(outSourceImage) {
		*outSourceImage = srcImage;
	}

	if(srcImage.isNull()) {
		qCWarning(
			lcDpTransformModel,
			"applyLiquifyCutAndPaste: source image is null");
		return;
	}

	drawdance::LiquifyTransformer liquifyTransformer =
		drawdance::LiquifyTransformer::init(bounds.x(), bounds.y(), srcImage);
	liquifyTransformer.apply(liquifyState, interpolation);

	QPoint dstPos;
	QImage dstImage = liquifyTransformer.targetImage(dstPos);
	if(dstImage.isNull()) {
		qCWarning(lcDpTransformModel, "applyLiquifyCutAndPaste: null image");
	} else {
		applyCutAndPaste(
			msgs, contextId, layerId, sourceId, offsetBounds.x(),
			offsetBounds.y(), bounds.width(), bounds.height(),
			DP_BLEND_MODE_NORMAL, mask, dstPos + m_liquifyCanvasOffset,
			dstImage);
	}
}

void TransformModel::applyFloatingLiquify(
	QVector<net::Message> &msgs, const drawdance::LiquifyState &liquifyState,
	unsigned int contextId, int layerId, QRect bounds, int interpolation)
{
	if(m_liquifyFloatingSourceImage.isNull()) {
		qCWarning(
			lcDpTransformModel, "applyFloatingLiquify: null source image");
	} else {
		drawdance::LiquifyTransformer liquifyTransformer =
			drawdance::LiquifyTransformer::init(
				bounds.x(), bounds.y(), m_liquifyFloatingSourceImage);
		liquifyTransformer.apply(liquifyState, interpolation);

		QPoint dstPos;
		QImage dstImage = liquifyTransformer.targetImage(dstPos);
		if(dstImage.isNull()) {
			qCWarning(lcDpTransformModel, "applyFloatingLiquify: null image");
		} else {
			applyPaste(
				msgs, contextId, layerId, DP_BLEND_MODE_NORMAL,
				dstPos + m_liquifyCanvasOffset, dstImage);
		}
	}
}

void TransformModel::applyCutAndPaste(
	QVector<net::Message> &msgs, unsigned int contextId, int layerId,
	int sourceId, int srcX, int srcY, int srcW, int srcH, int blendMode,
	const QImage &mask, QPoint targetPos, QImage &img) const
{
	applyCut(msgs, contextId, sourceId, srcX, srcY, srcW, srcH, mask);
	applyPaste(msgs, contextId, layerId, blendMode, targetPos, img);
}

void TransformModel::applyPaste(
	QVector<net::Message> &msgs, unsigned int contextId, int layerId,
	int blendMode, QPoint targetPos, QImage &img) const
{
	QRect targetBounds = clampPasteToCanvas(targetPos, img);
	if(!targetBounds.isEmpty()) {
		applyOpacityToImage(img);
		net::makePutImageMessagesCompat(
			msgs, contextId, layerId, uint8_t(blendMode), targetBounds.x(),
			targetBounds.y(), img, m_canvas->isCompatibilityMode());
	}
}

void TransformModel::applySelectionCutAndPaste(
	QVector<net::Message> &msgs, unsigned int contextId, QPoint targetPos,
	QImage &img) const
{
	QRect targetBounds = clampPasteToCanvas(targetPos, img);
	net::makeSelectionPutMessages(
		msgs, contextId, CanvasModel::MAIN_SELECTION_ID,
		DP_MSG_SELECTION_PUT_OP_REPLACE, targetBounds.x(), targetBounds.y(),
		img.width(), img.height(), isImageOpaque(img) ? QImage() : img);
}

QRect TransformModel::clampPasteToCanvas(QPoint targetPos, QImage &img) const
{
	QRect canvasRect(QPoint(0, 0), m_canvas->size());
	QRect targetBounds(targetPos, img.size());
	if(!canvasRect.contains(targetBounds)) {
		targetBounds = targetBounds.intersected(canvasRect);
		if(targetBounds.isEmpty()) {
			img = QImage();
		} else {
			img = img.copy(targetBounds.translated(-targetPos));
		}
	}
	return targetBounds;
}

void TransformModel::clear()
{
	m_active = false;
	m_pasted = false;
	m_deselectOnApply = false;
	m_stamped = false;
	m_dstQuadValid = false;
	m_lastArrangeFlags = 0u;
	m_layerIds.clear();
	m_srcBounds = QRect();
	m_dstQuad.clear();
	m_mask = QImage();
	m_floatingImage = QImage();
	m_liquifyFloatingSourceImage = QImage();
	m_floatingImageOffset = QPoint();
	m_liquifyCanvasOffset = QPoint();
	m_layerImages.clear();
	m_blendMode = DP_BLEND_MODE_NORMAL;
	m_opacity = 1.0;
	m_liquifyWorker.clear();
	m_liquifyTransformer = drawdance::LiquifyTransformer::null();
}

void TransformModel::updateLayerIds()
{
	if(isMovedFromCanvas()) {
		QSet<int> layerIds = m_canvas->layerlist()->checkedLayers();
		if(layerIds != m_layerIds) {
			setLayers(layerIds);
		}
	}
}

void TransformModel::setLayers(const QSet<int> &layerIds)
{
	m_layerIds = layerIds;
	m_floatingImage = QImage();
	m_floatingImageOffset = m_srcBounds.topLeft();
	m_liquifyTransformer = drawdance::LiquifyTransformer::null();

	// Don't try replacing this with `erase`, that's bugged and causes botched
	// assertions in Qt. Also avoid similar functions like `erase_if`.
	QVector<int> layerIdsToRemove;
	for(QHash<int, QImage>::key_iterator it = m_layerImages.keyBegin(),
										 end = m_layerImages.keyEnd();
		it != end; ++it) {
		int layerId = *it;
		if(!layerIds.contains(layerId)) {
			layerIdsToRemove.append(layerId);
		}
	}
	for(int layerId : layerIdsToRemove) {
		m_layerImages.remove(layerId);
	}

	Q_EMIT transformCut(
		m_layerIds, m_srcBounds.translated(m_liquifyCanvasOffset), m_mask);
	Q_EMIT transformChanged(m_lastArrangeFlags);
	if(isLiquifyActive()) {
		m_liquifyWorker.requestUpdate();
	}
}

QImage TransformModel::getLayerImage(int layerId) const
{
	return getLayerImageWithMaskAndBounds(layerId, m_mask, m_srcBounds);
}

QImage
TransformModel::getLayerImageWithMask(int layerId, const QImage &mask) const
{
	return getLayerImageWithMaskAndBounds(layerId, mask, m_srcBounds);
}

QImage TransformModel::getLayerImageWithMaskAndBounds(
	int layerId, const QImage &mask, QRect bounds) const
{
	drawdance::CanvasState canvasState =
		m_canvas->paintEngine()->viewCanvasState();
	QRect rect = QRect(QPoint(), canvasState.size()).intersected(bounds);
	if(!rect.isEmpty()) {
		drawdance::LayerSearchResult lsr =
			canvasState.searchLayer(layerId, false);
		if(drawdance::LayerContent *layerContent =
			   std::get_if<drawdance::LayerContent>(&lsr.data)) {
			QImage img = layerContent->toImage(rect);
			applyMaskToImage(img, mask);
			if(!isImageBlank(img)) {
				return img;
			}
		}
	}
	return QImage();
}

QImage TransformModel::getMergedImage() const
{
	if(m_layerIds.isEmpty()) {
		return QImage();
	} else {
		return getMergedImageFrom(
			m_canvas->paintEngine()->viewCanvasState(), m_mask, m_layerIds,
			m_srcBounds.translated(m_liquifyCanvasOffset));
	}
}

QImage TransformModel::getMergedImageFrom(
	const drawdance::CanvasState &canvasState, const QImage &mask,
	const QSet<int> &layerIds, QRect srcBounds)
{
	QRect rect = QRect(QPoint(), canvasState.size()).intersected(srcBounds);
	if(rect.isEmpty()) {
		return QImage();
	} else {
		DP_ViewModeCallback callback = {
			&TransformModel::isVisibleInViewModeCallback,
			const_cast<QSet<int> *>(&layerIds),
		};
		DP_ViewModeFilter vmf = DP_view_mode_filter_make_callback(&callback);
		QImage img = canvasState.toFlatImage(false, false, &rect, &vmf);
		applyMaskToImage(img, mask);
		return img;
	}
}

void TransformModel::applyMaskToImage(QImage &img, const QImage &mask)
{
	if(!mask.isNull()) {
		QPainter mp(&img);
		mp.setCompositionMode(QPainter::CompositionMode_DestinationIn);
		mp.drawImage(0, 0, mask);
	}
}

void TransformModel::applyOpacityToImage(QImage &img) const
{
	if(m_opacity < 1.0) {
		QPainter p(&img);
		p.setOpacity(m_opacity);
		p.setCompositionMode(QPainter::CompositionMode_DestinationIn);
		p.fillRect(img.rect(), Qt::black);
	}
}

bool TransformModel::isImageBlank(const QImage &img)
{
	const uint32_t *pixels =
		reinterpret_cast<const uint32_t *>(img.constBits());
	size_t size = size_t(img.width()) * size_t(img.height());
	for(size_t i = 0; i < size; ++i) {
		if(pixels[i] != 0) {
			return false;
		}
	}
	return true;
}

bool TransformModel::isImageOpaque(const QImage &img)
{
	const uint32_t *pixels =
		reinterpret_cast<const uint32_t *>(img.constBits());
	size_t size = size_t(img.width()) * size_t(img.height());
	for(size_t i = 0; i < size; ++i) {
		if(qAlpha(pixels[i]) < 255) {
			return false;
		}
	}
	return true;
}

bool TransformModel::isMaskRelevant(const QImage &mask)
{
	Q_ASSERT(mask.format() == QImage::Format_ARGB32_Premultiplied);
	size_t count = size_t(mask.width()) * size_t(mask.height());
	const uint32_t *pixels = reinterpret_cast<const uint32_t *>(mask.bits());
	for(size_t i = 0; i < count; ++i) {
		if(qAlpha(pixels[i]) != 255) {
			return true;
		}
	}
	return false;
}

bool TransformModel::moveIsOnlyTranslated() const
{
	TransformQuad src(m_srcBounds);
	QPointF topLeftDelta = m_dstQuad.topLeft() - src.topLeft();
	for(int i = 1; i < 4; ++i) {
		QPointF delta = m_dstQuad.at(i) - src.at(i);
		if(!qFuzzyCompare(delta.x(), topLeftDelta.x()) ||
		   !qFuzzyCompare(delta.y(), topLeftDelta.y())) {
			return false;
		}
	}
	return true;
}

bool TransformModel::hasContentInSelection(int layerId) const
{
	return !m_canvas->paintEngine()->historyCanvasState().isBlankIn(
		layerId, m_srcBounds, m_mask);
}

QImage TransformModel::convertMaskToMono() const
{
	Q_ASSERT(!m_mask.isNull());
	int width = m_mask.width();
	int height = m_mask.height();
	QImage mono(width, height, QImage::Format_Mono);
	mono.fill(0);
	const uint32_t *src =
		reinterpret_cast<const uint32_t *>(m_mask.constBits());
	for(int y = 0; y < height; ++y) {
		for(int x = 0; x < width; ++x) {
			if(qAlpha(src[y * width + x]) != 0) {
				mono.setPixel(x, y, 1);
			}
		}
	}
	return mono;
}

bool TransformModel::containsNullMessages(const QVector<net::Message> &msgs)
{
	for(const net::Message &msg : msgs) {
		if(msg.isNull()) {
			return true;
		}
	}
	return false;
}

QPolygonF TransformModel::srcPolygon() const
{
	// QRectF::toPolygon returns an excess point, so we can't use that here.
	// Also, using width and height is correct! Don't use bottom or right.
	qreal x = m_srcBounds.x();
	qreal y = m_srcBounds.y();
	qreal w = m_srcBounds.width();
	qreal h = m_srcBounds.height();
	return QPolygonF({
		QPointF(x, y),
		QPointF(x + w, y),
		QPointF(x + w, y + h),
		QPointF(x, y + h),
	});
}

bool TransformModel::isRightAngleRotationOrReflection(const QTransform &t) const
{
	QPoint scales[] = {
		QPoint(1, 1), QPoint(-1, 1), QPoint(1, -1), QPoint(-1, -1)};
	for(int angle = 0; angle <= 270; angle += 90) {
		for(const QPointF scale : scales) {
			QTransform u;
			if(angle != 0) {
				u.rotate(angle);
			}
			if(scale.x() != 1 || scale.y() != 1) {
				u.scale(scale.x(), scale.y());
			}
			if(qFuzzyCompare(t, u)) {
				return true;
			}
		}
	}
	return false;
}

int TransformModel::getEffectiveBlendModeForLayer(int layerId) const
{
	int blendMode;
	if(isAffectedByLayerAlphaLock() &&
	   m_canvas->paintEngine()->isLayerAlphaLocked(layerId)) {
		blendMode = blendmode::toAlphaPreserving(m_blendMode);
	} else {
		blendMode = m_blendMode;
	}

	if(m_canvas->isCompatibilityMode()) {
		return blendmode::toCompatible(blendMode);
	} else {
		return blendMode;
	}
}

void TransformModel::requestLiquifyPreviewUpdate()
{
	m_liquifyPreviewRequested = false;
	if(isLiquify()) {
		if(m_pasted || !m_layerIds.isEmpty()) {
			if(m_liquifyPreviewInProgress) {
				m_liquifyPreviewPending = true;
			} else {
				runLiquifyPreviewUpdate();
			}
		} else {
			m_liquifyWorker.takeUpdate();
		}
	}
}

void TransformModel::runLiquifyPreviewUpdate()
{
	if(m_liquifyTransformer.isNull()) {
		if(m_pasted) {
			m_liquifyTransformer = drawdance::LiquifyTransformer::init(
				m_srcBounds.x(), m_srcBounds.y(), m_liquifyFloatingSourceImage);
		} else {
			QImage mergedImage = getMergedImage();
			if(mergedImage.isNull()) {
				m_liquifyPreviewInProgress = false;
				m_liquifyPreviewPending = false;
				if(!m_floatingImage.isNull()) {
					m_floatingImage = QImage();
					Q_EMIT transformChanged(0u);
				}
				return;
			}
			m_liquifyTransformer = drawdance::LiquifyTransformer::init(
				m_srcBounds.x(), m_srcBounds.y(), mergedImage);
		}
	}

	m_liquifyPreviewInProgress = true;
	AsyncTaskRunnable *runnable = new AsyncTaskRunnable({new LiquifyPreviewTask(
		m_liquifyTransformer, m_liquifyWorker.takeUpdate(),
		m_liquifyInterpolation)});

	connect(
		runnable, &AsyncTaskRunnable::runFinished, runnable,
		[id = ++m_liquifyPreviewId, runnable,
		 model = QPointer<TransformModel>(this)] {
			if(model) {
				LiquifyPreviewTask *task =
					static_cast<LiquifyPreviewTask *>(runnable->taskAt(0));
				model->handleLiquifyPreviewUpdate(
					id, task->liquifyTransformer(), task->changed());
			}
			runnable->deleteLater();
		},
		Qt::QueuedConnection);

	runnable->setAutoDelete(false);
	QThreadPool::globalInstance()->start(runnable);
}

void TransformModel::handleLiquifyPreviewUpdate(
	unsigned int id, const drawdance::LiquifyTransformer &liquifyTransformer,
	bool changed)
{
	bool isValidUpdate = id == m_liquifyPreviewId &&
						 liquifyTransformer.get() == m_liquifyTransformer.get();
	if(isValidUpdate) {
		if(changed) {
			m_floatingImage =
				liquifyTransformer.targetImage(m_floatingImageOffset);
		}

		m_liquifyPreviewInProgress = false;
		if(m_liquifyPreviewPending) {
			m_liquifyPreviewPending = false;
			requestLiquifyPreviewUpdate();
		}

		if(changed) {
			Q_EMIT transformChanged(0u);
		}
	} else {
		m_liquifyPreviewInProgress = false;
		if(m_liquifyPreviewPending) {
			m_liquifyPreviewPending = false;
			requestLiquifyPreviewUpdate();
		}
	}
}

bool TransformModel::isQuadValid(const TransformQuad &quad)
{
	const QPolygonF &polygon = quad.polygon();
	if(polygon.size() == 4 && !polygon.boundingRect().isEmpty()) {
		int sign = crossProductSign(polygon[0], polygon[1], polygon[2]);
		return crossProductSign(polygon[1], polygon[2], polygon[3]) == sign &&
			   crossProductSign(polygon[2], polygon[3], polygon[0]) == sign &&
			   crossProductSign(polygon[3], polygon[0], polygon[1]) == sign;
	} else {
		return false;
	}
}

int TransformModel::crossProductSign(
	const QPointF &a, const QPointF &b, const QPointF &c)
{
	qreal crossProduct =
		(b.x() - a.x()) * (c.y() - b.y()) - (b.y() - a.y()) * (c.x() - b.x());
	return crossProduct < 0.0 ? -1 : crossProduct > 0.0 ? 1 : 0;
}

bool TransformModel::isVisibleInViewModeCallback(void *user, DP_LayerProps *lp)
{
	return !DP_layer_props_hidden(lp) &&
		   (DP_layer_props_children_noinc(lp) ||
			static_cast<const QSet<int> *>(user)->contains(
				DP_layer_props_id(lp)));
}
}
