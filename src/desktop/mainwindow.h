// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef DESKTOP_MAINWINDOW_H
#define DESKTOP_MAINWINDOW_H
extern "C" {
#include <dpengine/load_enums.h>
}
#include "desktop/dialogs/flipbook.h"
#include "desktop/utils/hostparams.h"
#include "libclient/canvas/acl.h"
#include "libclient/drawdance/canvasstate.h"
#include "libclient/tools/tool.h"
#include "libclient/view/hudaction.h"
#include <QByteArray>
#include <QDeadlineTimer>
#include <QElapsedTimer>
#include <QMainWindow>
#include <QMap>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <QVariantMap>
#include <functional>
#ifdef Q_OS_ANDROID
// To get the KRITA_QT_SCREEN_DENSITY_ADJUSTMENT #define.
#	include <QScreen>
#endif

class ActionBuilder;
class Document;
class MainActions;
class QActionGroup;
class QLabel;
class QMimeData;
class QShortcutEvent;
class QSplitter;
class QTemporaryFile;
class QToolButton;

namespace widgets {
class CanvasFrame;
class ChatBox;
class DualColorButton;
class NetStatus;
class ProjectRecordingStatusButton;
class ViewStatus;
class ViewStatusBar;
}

namespace docks {
class ToolSettings;
class BrushPalette;
class InputSettings;
class LayerList;
class PaletteBox;
class ColorCircleDock;
class ColorPaletteDock;
class ColorSpinnerDock;
class ColorSliderDock;
class Navigator;
class OnionSkinsDock;
class ReferenceDock;
class Timeline;
}

namespace dialogs {
class DumpPlaybackDialog;
class HostDialog;
class InputSettingsDialog;
class ProjectEditDialog;
class ProjectPlaybackDialog;
class ProjectRecordingSettingsDialog;
class ServerLogDialog;
class SessionSettingsDialog;
class SettingsDialog;
class StartDialog;
class TabletTestDialog;
class TouchTestDialog;
}

namespace canvas {
class CanvasModel;
class SelectionModel;
struct User;
}

namespace config {
class Config;
}

namespace drawdance {
class CanvasState;
}

namespace view {
class CanvasWrapper;
class Lock;
}

class ShortcutDetector;

//! The application main window
class MainWindow final : public QMainWindow {
	Q_OBJECT
public:
	MainWindow(bool restoreWindowPosition = true, bool singleSession = false);
	~MainWindow() override;

	QMenu *createPopupMenu() override;

	void openRecent(const QString &path, QTemporaryFile *tempFile = nullptr);
	void openRecovery(const QString &path);
	void openPath(const QString &path, QTemporaryFile *tempFile = nullptr);
	void
	openPlaybackPath(const QString &path, QTemporaryFile *tempFile = nullptr);
	void
	openDebugDumpPath(const QString &path, QTemporaryFile *tempFile = nullptr);

	void resumeAutosave(const QString &path);

	void autoJoin(
		const QUrl &url, const QString &autoRecordPath, int connectStrategy);

	void hostSession(const HostParams &params, int connectStrategy);

	//! Connect to a host and join a session if full URL is provided.
	void joinSession(
		const QUrl &url, const QString &autoRecordFilename = QString(),
		int connectStrategy = 0);

	//! Check if the current board can be replaced
	bool canReplace() const;

#ifdef __EMSCRIPTEN__
	bool shouldPreventUnload() const;
	void handleMouseLeave();
#endif

#ifndef __EMSCRIPTEN__
	//! Save settings and exit
	void exit();
#endif

	dialogs::StartDialog *showStartDialogOnPage(int page);

	void showPopupMessage(const QString &message);
	void showPermissionDeniedMessage(int feature);

	bool notificationsMuted() const { return m_notificationsMuted; }
	bool isInitialCatchup() const { return m_initialCatchup; }

signals:
	void hostSessionEnabled(bool enabled);
	void smallScreenModeChanged(bool smallScreenMode);
	void windowReplacementFailed(MainWindow *win);
	void viewShifted(qreal deltaX, qreal deltaY);
	void dockTabUpdateRequested();
	void intendedDockStateRestoreRequested();
	void smallScreenPreviewRequested();
	void resizeReactionRequested();
	void lockStateUpdateRequested();
	void selectionMaskVisibilityChanged(bool visible);
	void initialCatchupFinished();

public slots:
	// Triggerable actions
	void start();
	void showNew();
	void open();
	void openPlayback();
	void showRecover();
#ifdef __EMSCRIPTEN__
	void download();
	void downloadSelection();
#else
	bool save();
	void saveAs();
	void saveAsDpcs();
	void saveAsOra();
	void saveSelection();
	void exportImage();
#	ifndef Q_OS_ANDROID
	void exportImageAgain();
#	endif
#endif
	void importAnimationFrames();
	void importAnimationLayers();
	void showFlipbook();

	dialogs::SettingsDialog *showSettings();
	void showNetworkSettings();
	void showServerSettings();
	void showSessionSettings();
	void setSessionPassword();
	dialogs::TabletTestDialog *showTabletTestDialog(QWidget *parent);
	dialogs::TouchTestDialog *showTouchTestDialog(QWidget *parent);
	void reportAbuse();
	void tryToGainOp();
	void resetSession();
	void terminateSession();

	void host();
	void invite();
	void join();
	void reconnect();
	void reconnectWith(bool downloaded);
	void browse();
	void leave();
#ifndef __EMSCRIPTEN__
	void checkForUpdates();
#endif

	void toggleFullscreen();
	void setShowAnnotations(bool show);
	void setShowLaserTrails(bool show);

	void selectTool(QAction *tool);

	static void about();
	static void homepage();
	static void donate();

	//! Create a blank new document
	void newDocument(const QSize &size, const QColor &background);

	void dropImage(const QImage &image);
	void dropUrl(const QUrl &url);
	void handleCanvasShortcutAction(const QString &name);
	void handleHudAction(const HudAction &action, const QPoint &globalPos);
	void handleToggleAction(const HudAction &action);
	void handleTouchTapAction(int action);

	void savePreResetImageAs();
	void showCompatibilityModeWarning();
	void discardPreResetImage();
	void showProjectRecordingSettings();

private slots:
	void showSystemInfo();
	void toggleRecording();
	void toggleProfile();
	void toggleTabletEventLog();

	void exportTemplate();
	void updateFlipbookState();

	void showResetNoticeDialog(const drawdance::CanvasState &canvasState);
	void updateCatchupProgress(int percent);
	void updateStreamResetProgress(int percent);

	void onOperatorModeChange(bool op);
	void onFeatureAccessChange(DP_Feature feature, bool canUse);
	void onFeatureLimitChanged(DP_FeatureLimit featureLimit, int value);
	void onUndoDepthLimitSet(int undoDepthLimit);

	void onServerConnected();
	void onServerLogin(bool join, const QString &joinPassword);
	void onServerDisconnected(
		const QString &message, const QString &errorcode, bool localDisconnect,
		bool anyMessageReceived);
	void
	onServerDisconnectedAgain(const QString &message, const QString &errorcode);
	void onCompatibilityModeChanged(bool compatibilityMode);
	void onNsfmChanged(bool nsfm);

	void triggerUpdateLockState();
	void triggerUpdateLockStateOnSelectionChange();
	void updateLockState();
	void setRecorderStatus(bool on);

	void loadShortcuts(const QVariantMap &shortcuts);
	void setBrushSlotCount(int count);

	void setNormalLayerViewMode();
	void autoSetFrameViewMode();
	void toggleLayerViewMode();
	void updateLayerViewMode();
	void restoreViewMode(int viewMode, bool revealCensored);

	void copyText();
	void paste();
	void pasteCentered();
	void pasteFile();
	void pasteFilePath(const QString &path);
	void pasteImage(
		const QImage &image, const QPoint *point = nullptr, bool force = false);

	void clearOrDelete();

	void resizeCanvas(int expandDirection);
	void updateBackgroundActions();
	void changeCanvasBackground();
	void changeLocalCanvasBackground();
	void clearLocalCanvasBackground();

	void showLayoutsDialog();
	void showUserInfoDialog(int userId);
	void showBrushSettingsDialogBrush();
	void showBrushSettingsDialogPreset();

	void showAlterSelectionDialog();
	void alterSelection(int expand, int kernel, int feather, bool fromEdge);
	void selectionToCrop();
	void layerBoundsToCrop();
	void previousToCrop();
	void useCropArea(QRect area);
	void copyCrop();
	void pasteCrop();
	bool pasteCropFrom(const QMimeData *mimeData);
	void triggerCropAction(const QString &actionName, bool onCursor);
	void changeUndoDepthLimit();

	void updateDevToolsActions();
	void setArtificialLag();
	void setArtificialDisconnect();
#ifndef __EMSCRIPTEN__
	void toggleDebugDump();
#endif
	void openDebugDump();
#ifndef __EMSCRIPTEN__
	dialogs::ProjectEditDialog *showProjectEditDialog();
	void openEditedProject(const QString &path);
#endif
	void showProjectPlaybackDialog(
		const QString &basename, const QString &loadPath,
		QTemporaryFile *tempFile, bool looksLikeProject);
#ifdef DRAWPILE_PROJECT_INFO_DIALOG
	void openProjectInfo();
#endif
	void openInputDebugDialog();
	void causeCrash();

	void updateTemporaryToolSwitch();
	void toolChanged(tools::Tool::Type tool);
	void updateFreehandToolButton(int brushMode);
	void handleFreehandToolButtonClicked();

	void updateSelectTransformActions();
	void updateSelectionMaskVisibility();

	void setFreezeDocks(bool freeze);
	void setDocksHidden(bool hidden);
	void setDockArrangeMode(bool arrange);
	QAction *finishArrangingDocks();
	void updateSideTabDocks();
	void setNotificationsMuted(bool muted);
	void setToolState(int toolState);

	void updateTitle();

	void onCanvasChanged(canvas::CanvasModel *canvas);
	void onCanvasSaveStarted();
	void onCanvasSaved(const QString &errorMessage, qint64 elapsedMsec);
	void onAnimationExported(const QString &errorMessage, qint64 elapsedMsec);
#ifdef __EMSCRIPTEN__
	void onCanvasDownloadStarted();
	void onCanvasDownloadReady(
		const QString &defaultName, const QByteArray &bytes,
		qint64 elapsedMsec);
	void onCanvasDownloadError(const QString &errorMessage);
	void offerDownload(const QString &defaultName, const QByteArray &bytes);
	void finishDownload();
#endif
	void onTemplateExported(const QString &errorMessage);

	bool eventFilter(QObject *object, QEvent *event) override;

protected:
	void resizeEvent(QResizeEvent *event) override;
	void closeEvent(QCloseEvent *event) override;
	bool event(QEvent *event) override;

private:
	enum class ReplacementCriterion {
		Dirty = (1 << 0),
		Connected = (1 << 1),
		Recording = (1 << 2),
		Playback = (1 << 3),
	};
	Q_DECLARE_FLAGS(ReplacementCriteria, ReplacementCriterion)

	ReplacementCriteria getReplacementCriteria() const;
	void
	questionOpenFileWindowReplacement(const std::function<void(bool)> &block);
	void questionWindowReplacement(
		const QString &title, const QString &action,
		const std::function<void(bool)> &block);
	void prepareWindowReplacement();
	void createNewWindow(const std::function<void(MainWindow *)> &block);
	void loadBlankDocument(const QSize &size, const QColor &background);

	void loadCanvasStateFromFile(
		const QString &loadPath, const QString &basename,
		QTemporaryFile *tempFile, bool resume, bool guessPlayer);

	void loadRecordingFromFile(
		const QString &loadPath, const QString &basename,
		QTemporaryFile *tempFile, unsigned int playerFlags);

	void connectStartDialog(dialogs::StartDialog *dlg);
	void setStartDialogActions(dialogs::StartDialog *dlg);
	void closeStartDialog(dialogs::StartDialog *dlg, bool join);
	QWidget *getStartDialogOrThis();

	void showBrushSettingsDialog(bool openOnPresetPage);

	void reconnectToSession(bool forceSameWindow);
	void connectToSession(
		const QUrl &url, const QString &autoRecordFilename, int connectStrategy,
		bool forceSameWindow);
	void importAnimation(int source);
	void showAnimationExportDialog(bool fromFlipbook);
	void exportAnimation(
#ifndef __EMSCRIPTEN__
		const QString &path,
#endif
		const QString &ffmpegPath, const QString &encoderKey, int format,
		int loops, const QVector<int> &frameIndexes, double framerate,
		const QRect &crop, double scalePercent, bool scaleSmooth);

	ActionBuilder makeAction(const char *name, const QString &text = QString{});
	QAction *getAction(const QString &name);
	QAction *searchAction(const QString &name);

	void addBrushShortcut(
		const QString &name, const QString &text, const QKeySequence &shortcut);
	void changeBrushShortcut(const QString &name, const QString &text);
	void removeBrushShortcut(const QString &name);
	void triggerBrushShortcut(QAction *action);

	//! Add a new entry to recent files list, source references Recents::Source.
	void addRecentFile(const QString &file, int source);

	//! Enable or disable drawing tools
	void setDrawingToolsEnabled(bool enable);

	void aboutToShowMenu();
	void aboutToHideMenu();
#if !defined(Q_OS_ANDROID) && !defined(__EMSCRIPTEN__)
	void updateExportPath(const QString &path);
#endif

	//! Display an error message
	void showErrorMessage(const QString &message);
	void
	showErrorMessageWithDetails(const QString &message, const QString &details);
	void showElapsedStatusMessage(const QString &message, qint64 elapsedMsec);
	void showLoadResultMessage(DP_LoadResult result);
	void showResetImageTooLargeErrorMessage(int maxSize, bool autoReset);
	void handleAmbiguousShortcut(QShortcutEvent *shortcutEvent);

	void startRecording();
	void stopProjectRecording();
	void toggleProjectRecording(bool enabled);
	void requestProjectSnapshot();
	void onProjectRecordingStarted();
	void onProjectRecordingStopped(bool notify);
	void setProjectRecordingSizeLimitInBytes(size_t sizeLimitInBytes);
	void showProjectRecordingSizeLimitWarning(
		size_t sizeInBytes, size_t sizeLimitInBytes);
	void showProjectRecordingError(const QString &message);
	void updateProjectActions();
#ifdef DRAWPILE_PROJECT_DIALOG
	void requestProjectOverview();
#endif
#ifdef DRAWPILE_TIMELAPSE_DIALOG
	void requestTimelapseDialog();
#endif
#ifdef DRAWPILE_REPAIR_DIALOG
	void repairProject();
	void repairProjectPath(const QString &path);
#endif

	void showSelectionMaskColorPicker();

	void showInputSettingsDialogStabilizerPage();
	dialogs::InputSettingsDialog *showInputSettingsDialog();

	void readSettings(bool windowpos = true);
	void restoreSettings(config::Config *cfg);
	void initSmallScreenState();
	void initDefaultDocks();
	void setDefaultDockSizes();
	void saveSplitterState();
	void saveWindowState();

	void requestUserInfo(int userId);
	void sendUserInfo(int userId);
	void requestCurrentBrush(int userId);
	void sendCurrentBrush(int userId, const QString &correlator);
	void receiveCurrentBrush(int userId, const QJsonObject &info);
	bool getUserById(int userId, canvas::User &outUser);

	void fillArea(const QColor &color, int blendMode, float opacity);
	void fillAreaWithBlendMode(int blendMode);

	void createDocks();
	void resetDefaultDocks();
	void resetDefaultToolbars();
	void restoreDefaultStateWith(const QList<QDockWidget *> &dockWidgets);
	void setupActions();
	void setupBrushShortcuts();
	void setupHud();
	void setActionBarSetting(int actionBar);
	void disableActionBar();
	void setActionBarEnabled(bool enabled, bool updateSetting);
	void setActionBarLocation(int location);
	void onActionBarLocationActionTriggered(QAction *action);
	void setFreehandRightClickAction(int freehandRightClickAction);
	void onFreehandRightClickActionTriggered(QAction *action);
	void updateInterfaceModeActions();
	void reenableUpdates();
	void keepCanvasPosition(const std::function<void()> &block);
	void reactToResize();

#if defined(Q_OS_ANDROID) && defined(KRITA_QT_SCREEN_DENSITY_ADJUSTMENT)
	void handleAndroidScalingDialogShown();
	void handleAndroidScalingDialogDismissed();
#endif
	void showSmallScreenModePreview();

	void setToolBarConfig(const QVariantHash &cfg);
	void showToolBarConfigDialog();

	static bool isInitialSmallScreenMode();
	void setLeftyMode(bool leftyMode);
	void updateInterfaceMode();
	bool shouldUseSmallScreenMode();
	void switchInterfaceMode(bool smallScreenMode);
	void updateSmallScreenToolBarVisibility();
	bool shouldShowDialogMaximized() const;
	bool isAnyDockVisible() const;
	void sendNoneToggleAction();
	void sendToggleAction(int type);

	void startIntendedDockStateDebounce();
	void updateIntendedDockState();
	void updateIntendedDockStateWith(bool force);
	bool canRememberDockStateFromWindow() const;
	void restoreIntendedDockState();
	void startRefitWindowDebounce();
	void refitWindow();

	void deactivateAllDocks();
	void prepareDockTabUpdate();
	void updateDockTabs();
	void forceUpdateDockTabs();

#ifndef __EMSCRIPTEN__
	bool saveAsType(int saveImageType, bool force);
	void setPreferredSaveFormat(const QString &format);
#endif

	void setDonationLinkEnabled(bool enabled);
	QString makeContributionInfoText();

#ifdef DP_HAVE_ACTIVITYBROADCAST
	void showActivityBroadcastDialog();
#endif

	static QString extractLoadPath(
		const QString &path, const QTemporaryFile *tempFile,
		QString *outBasename = nullptr);

	bool m_singleSession;
	bool m_smallScreenMode;
	bool m_leftyMode = false;
	bool m_updatingInterfaceMode;
	QByteArray m_desktopModeState;
	QDeadlineTimer m_lastDisconnectNotificationTimer;

	QTimer m_saveWindowDebounce;
	QTimer m_saveSplitterDebounce;
	QTimer m_updateIntendedDockStateDebounce;
	QTimer m_restoreIntendedDockStateDebounce;
#ifdef SINGLE_MAIN_WINDOW
	QTimer m_refitWindowDebounce;
	bool m_refitting = false;
#endif
#if defined(Q_OS_ANDROID) && defined(KRITA_QT_SCREEN_DENSITY_ADJUSTMENT)
	bool m_androidScalingSettingsDialog = false;
	bool m_androidScalingStartDialog = false;
#endif
	QMap<QString, bool> m_actionsConfig;

	QSplitter *m_splitter;
	int m_splitterOriginalHandleWidth;

	docks::ToolSettings *m_dockToolSettings;
	docks::BrushPalette *m_dockBrushPalette;
	docks::InputSettings *m_dockInput;
	docks::LayerList *m_dockLayers;
	docks::ColorPaletteDock *m_dockColorPalette;
	docks::ColorSpinnerDock *m_dockColorSpinner;
	docks::ColorSliderDock *m_dockColorSliders;
	docks::ColorCircleDock *m_dockColorCircle;
	docks::Navigator *m_dockNavigator;
	docks::OnionSkinsDock *m_dockOnionSkins;
	docks::Timeline *m_dockTimeline;
	docks::ReferenceDock *m_dockReference;
	QToolBar *m_toolBarFile;
	QToolBar *m_toolBarEdit;
	QToolBar *m_toolBarDraw;
	QWidget *m_smallScreenLeftSpacer = nullptr;
	QWidget *m_smallScreenRightSpacer = nullptr;
	QAction *m_freehandAction;
	QToolButton *m_freehandButton = nullptr;
	QByteArray m_intendedDockState;
	QByteArray m_hiddenDockState;
	widgets::ChatBox *m_chatbox;
	widgets::DualColorButton *m_dualColorButton;

	view::Lock *m_viewLock;
	widgets::CanvasFrame *m_canvasFrame;
	view::CanvasWrapper *m_canvasView;

	widgets::ViewStatusBar *m_viewStatusBar;
	widgets::NetStatus *m_netstatus;
	widgets::ViewStatus *m_viewstatus;
	QToolButton *m_statusChatButton;
	widgets::ProjectRecordingStatusButton *m_statusAutoRecordButton = nullptr;

	QPointer<dialogs::ProjectPlaybackDialog> m_projectPlaybackDialog;
	QPointer<dialogs::DumpPlaybackDialog> m_dumpPlaybackDialog;
	dialogs::SessionSettingsDialog *m_sessionSettings;
	dialogs::ServerLogDialog *m_serverLogDialog;
	dialogs::Flipbook::State m_flipbookState;
	int m_animationExportLoops = 1;
	double m_animationExportScalePercent = 100.0;
	bool m_animationExportScaleSmooth = true;

#ifndef __EMSCRIPTEN__
	QMenu *m_recentMenu;
#endif
	QAction *m_lastLayerViewMode;
	QAction *m_layerViewNormal;
	QAction *m_layerViewCurrentLayer;
	QAction *m_layerViewCurrentGroup;
	QAction *m_layerViewCurrentFrame;
	QMenu *m_actionBarLocationMenu = nullptr;

	QActionGroup
		*m_currentdoctools; // general tools that require no special permissions
	QActionGroup *m_admintools;	   // session operator actions
	QActionGroup *m_canvasbgtools; // tools related to canvas background feature
	QActionGroup *m_resizetools;   // tools related to canvas resizing feature
	QActionGroup *m_putimagetools; // Cut&Paste related tools
	QActionGroup *m_undotools;	   // undo&redo related tools
	QActionGroup *m_drawingtools;  // drawing tool selection
	QActionGroup *m_deselecttools; // shortcuts that switch tools and deselect
	QActionGroup *m_brushSlots;	   // tool slot shortcuts
	QActionGroup *m_dockToggles;   // dock visibility toggles
	QActionGroup *m_desktopModeActions;
	QActionGroup *m_smallScreenModeActions;
	QVector<QAction *> m_smallScreenEditActions;

	QMetaObject::Connection m_textCopyConnection;

#if !defined(SINGLE_MAIN_WINDOW) && !defined(Q_OS_MACOS)
	// Remember window state to return from fullscreen mode
	QRect m_fullscreenOldGeometry;
	bool m_fullscreenOldMaximized = false;
#endif

	int m_temporaryToolSwitchMs = -1;
	QElapsedTimer m_toolChangeTime; // how long the user has held down the tool
									// change button
	ShortcutDetector *m_tempToolSwitchShortcut;
	bool m_wasSessionLocked;
	bool m_notificationsMuted;
	bool m_initialCatchup;
	bool m_toolStateNormal;
	bool m_dockTabUpdatePending = false;
	bool m_updatingDockState = false;
	bool m_resizeReactionPending = false;
	bool m_restoringDockState = false;
	bool m_lockStateUpdatePending = false;
	bool m_reconnectAfterSave = false;
	bool m_actionBarEnabled = true;

	Document *m_doc;
	MainActions *m_ma;
#ifndef __EMSCRIPTEN__
	enum { RUNNING, DISCONNECTING, SAVING } m_exitAction;
#endif

	drawdance::CanvasState m_preResetCanvasState;

	int m_brushRequestUserId = -1;
	QString m_brushRequestCorrelator;
	QElapsedTimer m_brushRequestTime;
};

#endif
