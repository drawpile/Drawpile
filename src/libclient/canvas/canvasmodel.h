// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef CANVASMODEL_H
#define CANVASMODEL_H
#include "libclient/canvas/reconnectstate.h"
#include "libclient/drawdance/paintengine.h"
#include "libclient/net/message.h"
#include <QHash>
#include <QMetaType>
#include <QObject>
#include <QPointer>
#include <QRect>
#include <functional>

class QJsonObject;
struct DP_LocalStateAction;
struct DP_Player;

namespace config {
class Config;
}

namespace drawdance {
class CanvasState;
class SelectionSet;
class ViewState;
}

namespace project {
class ProjectRecorder;
}

// Qt5 is very picky about types passed to QMetaType::invokeMethod, namespaces
// confuse it and fail to invoke at runtime. So keep this at top-level.
struct CanvasModelSetReconnectStateHistoryParams {
	QPointer<canvas::ReconnectState> reconnectState;
	DP_CanvasHistoryReconnectState *chrs;
};
Q_DECLARE_METATYPE(CanvasModelSetReconnectStateHistoryParams)

struct CanvasModelSetLocalStateActionsParams {
	QPointer<canvas::ReconnectState> reconnectState;
	QVector<DP_LocalStateAction> actions;
};
Q_DECLARE_METATYPE(CanvasModelSetLocalStateActionsParams)

namespace canvas {

class AclState;
class DocumentMetadata;
class LayerListModel;
class MakeReconnectStateContext;
class PaintEngine;
class ReconnectState;
class SelectionModel;
class TimelineModel;
class TransformModel;
class UserListModel;

class CanvasModel final : public QObject {
	Q_OBJECT
public:
	static constexpr uint8_t MAIN_SELECTION_ID = 1;

	CanvasModel(
		config::Config *cfg, uint8_t localUserId, int canvasImplementation,
		int fps, int snapshotMaxCount, long long snapshotMinDelayMs,
		bool wantCanvasHistoryDump, QObject *parent = nullptr);

	PaintEngine *paintEngine() const { return m_paintengine; }

	//! Load an empty canvas
	void loadBlank(
		int undoDepthLimit, const QSize &size, const QColor &background,
		const QString &initialLayerName, const QString &initialTrackName);

	void loadCanvasState(
		int undoDepthLimit, const drawdance::CanvasState &canvasState,
		const drawdance::ViewState *vs = nullptr);

	//! Prepare to start playback, takes ownership of the given player
	void loadPlayer(DP_Player *player);

	QString title() const { return m_title; }
	void setTitle(const QString &title);

	bool isDirty() const { return m_dirty; }
	void setDirty(bool dirty) { m_dirty = dirty; }

	QString pinnedMessage() const { return m_pinnedMessage; }

	net::MessageList generateSnapshot(
		bool includePinnedMessage, unsigned int aclIncludeFlags,
		int overrideUndoLimit = -1,
		const QHash<int, int> *overrideTiers = nullptr,
		const QHash<int, QHash<int, int>> *overrideLimits = nullptr) const;

	// Returns the number of messages prepended, the rest are appended.
	int amendSnapshotMetadata(
		net::MessageList &snapshot, bool includePinnedMessage,
		unsigned int aclIncludeFlags, int overrideUndoLimit = -1,
		const QHash<int, int> *overrideTiers = nullptr,
		const QHash<int, QHash<int, int>> *overrideLimits = nullptr) const;

	uint8_t localUserId() const { return m_localUserId; }
	bool isCompatibilityMode() const { return m_compatibilityMode; }

	QImage selectionToImage(
		int layerId, bool *outFound = nullptr,
		QRect *outBounds = nullptr) const;

	QImage cropToImage(
		int layerId, bool *outFound = nullptr,
		QRect *outBounds = nullptr) const;

	QImage cropOrSelectionToImage(
		int layerId, bool *outFound = nullptr,
		QRect *outBounds = nullptr) const;

	QRect getPasteBounds(
		const QSize &imageSize, const QPoint &defaultPoint, bool forceDefault);

	ReconnectState *makeReconnectState(
		QObject *parent, const QJsonObject &sessionConfig,
		const HistoryIndex &hi);

	void connectedToServer(
		uint8_t myUserId, bool join, bool compatibilityMode,
		ReconnectState *reconnectState);
	void disconnectedFromServer();

	AclState *aclState() const { return m_aclstate; }
	UserListModel *userlist() const { return m_userlist; }
	LayerListModel *layerlist() const { return m_layerlist; }
	TimelineModel *timeline() const { return m_timeline; }
	DocumentMetadata *metadata() const { return m_metadata; }
	SelectionModel *selection() const { return m_selection; }
	TransformModel *transform() const { return m_transform; }

	//! Open a recording file and start recording
	drawdance::RecordStartResult startRecording(const QString &path);

	//! Stop recording, returns false if none was in progress
	bool stopRecording();

	//! Is recording in progress?
	bool isRecording() const;

	bool startProjectRecording(
		config::Config *cfg, int sourceType, bool requestMetadata = true,
		const QString &continueSourceParam = QString(),
		long long continueSequenceId = 0LL);
	bool resumeProjectRecording(
		config::Config *cfg, const QString &path, long long resumeSessionId,
		const QString &continueSourceParam = QString(),
		long long continueSequenceId = 0LL);
	bool cancelProjectRecording();
	bool discardProjectRecording();
	bool discardProjectRecordingReinit();

	bool isProjectRecording() const;

	size_t projectRecordingLastReportedSizeInBytes() const;
	size_t projectRecordingSizeLimitInBytes() const;
	void setProjectRecordingSizeLimitInBytes(size_t sizeLimitInBytes);

	bool isRetainProjectRecordings() const { return m_retainProjectRecordings; }
	void setRetainProjectRecordings(bool retainProjectRecordings);

	void unblockProjectRecordingErrors();

	void requestProjectRecordingMetadata();

	bool setProjectRecordingMetadataInt(const QString &name, int value);
	bool setProjectRecordingMetadataString(
		const QString &name, const QString &value);

	bool removeProjectRecordingMetadata(const QStringList &names);

	void addProjectRecordingMetadataSource(
		int sourceType, const QString &sourceParam);

	//! Size of the canvas
	QSize size() const;

	// The crop rectangle may not be in bounds!
	bool hasCrop() const { return !m_cropArea.isEmpty(); }
	QRect cropArea() const { return m_cropArea; }

	bool hasCropInBounds(QSize size) const
	{
		return !cropAreaInBounds(size).isEmpty();
	}

	QRect cropAreaInBounds(QSize size) const
	{
		return m_cropArea.intersected(QRect(QPoint(0, 0), size));
	}

	/**
	 * Request the view layer to preview a change to an annotation
	 *
	 * This is used to preview the change or creation of an annotation.
	 * If an annotation with the given ID does not exist yet, one will be
	 * created. The annotation only exists in the view layer and will thus be
	 * automatically erased or replaced when the actual change goes through.
	 */
	void previewAnnotation(int id, const QRect &shape);

	/**
	 * Reset the canvas to a blank state, as if the client had just joined a
	 * session.
	 *
	 * This is used to prepare the canvas to receive session reset data.
	 */
	void resetCanvas();

	//! Handle a meta/command message received from the server
	void handleCommands(int count, const net::Message *msgs);

	//! Handle a local drawing command (will be put in the local fork)
	void handleLocalCommands(int count, const net::Message *msgs);

	void handleLocalFreehandCommand(const net::Message &msg);

	bool checkPermission(int feature);

	void finishColorPick();

public slots:
	void pickLayer(int x, int y);
	QColor pickColor(int x, int y, int layer, int diameter = 0);
	void inspectCanvas(int x, int y, bool clobber, bool showTiles);
	void inspectCanvas(int contextId, bool showTiles);
	void stopInspectingCanvas();

	void setTransformInterpolation(int transformInterpolation);

	void setCropArea(QRect cropArea);

signals:
	void layerAutoselectRequest(int id);
	void canvasModified();

	void previewAnnotationRequested(int id, const QRect &shape);

	void titleChanged(QString title);
	void pinnedMessageChanged(QString message);

	void colorPicked(const QColor &color);
	void colorPickFinished(const QColor &color);
	void canvasInspected(int lastEditedBy);

	void cropAreaChanged(QRect cropArea);

	void chatMessageReceived(
		int sender, int recipient, uint8_t tflags, uint8_t oflags,
		const QString &message);

	void laserTrail(int userId, int persistence, const QColor &color);

	void userJoined(int id, const QString &name);
	void userLeft(int id, const QString &name);

	void recorderStateChanged(bool recording);

	void compatibilityModeChanged(bool compatibilityMode);

	void permissionDenied(int feature);

	void restoreLocalStateViewMode(int viewMode, bool revealCensored);

	void projectRecordingStarted();
	void projectRecordingStopped(bool notify);
	void
	projectRecordingSizeChanged(size_t sizeInBytes, size_t sizeLimitInBytes);
	void projectRecordingSizeLimitWarning(
		size_t sizeInBytes, size_t sizeLimitInBytes);
	void projectRecordingErrorOccurred(const QString &message);
	void retainProjectRecordingsChanged(bool retainProjectRecordings);

private slots:
	void onLaserTrail(int userId, int persistence, uint32_t color);

	void setReconnectStateHistory(
		const CanvasModelSetReconnectStateHistoryParams &params);

	void
	setLocalStateActions(const CanvasModelSetLocalStateActionsParams &params);

private:
	struct MakeReconnectStateParams;
	struct SaveLocalStateParams;

	QImage toImage(
		int layerId, const QRect *boundsOrNull, const QImage *maskOrNull,
		bool *outFound, QRect *outBounds) const;

	void handleMetaMessages(int count, const net::Message *msgs);
	void handleJoin(const net::Message &msg);
	void handleLeave(const net::Message &msg);
	void handleChat(const net::Message &msg);
	void handlePrivateChat(const net::Message &msg);

	void updatePaintEngineTransform();

	bool createProjectRecorder(
		config::Config *cfg, bool requestMetadata,
		const std::function<bool(QString *)> &fn);
	bool stopProjectRecording(bool remove, bool notify);
	void handleProjectRecordingSizeChanged(
		size_t sizeInBytes, size_t sizeLimitInBytes);
	void handleProjectRecordingError(const QString &message);

	void applyLocalStateActions(
		const QVector<DP_LocalStateAction> &localStateActions);

	void applyLocalStateAction(const DP_LocalStateAction &lsa);

	static void reconnectStateMakeCallback(
		void *user, DP_CanvasHistoryReconnectState *chrs);

	static void
	saveLocalStateCallback(void *user, const DP_LocalStateAction *lsa);

	AclState *m_aclstate;
	UserListModel *m_userlist;
	LayerListModel *m_layerlist;
	TimelineModel *m_timeline;
	DocumentMetadata *m_metadata;
	SelectionModel *m_selection;
	TransformModel *m_transform;

	PaintEngine *m_paintengine;
	project::ProjectRecorder *m_projectRecorder = nullptr;
	int m_transformInterpolation = 0;
	QRect m_cropArea;
	QColor m_lastPickedColor;

	QString m_title;
	QString m_pinnedMessage;
	size_t m_projectRecordingLastWarnedSizeLimit = 0;

	uint8_t m_localUserId = 1;
	bool m_dirty = false;
	bool m_compatibilityMode = false;
	bool m_retainProjectRecordings = false;
};

}

#endif // CANVASSTATE_H
