// SPDX-License-Identifier: GPL-3.0-or-later
extern "C" {
#include <dpengine/project.h>
}
#include "cmake-config/config.h"
#include "desktop/actions/cropactions.h"
#include "desktop/chat/chatbox.h"
#include "desktop/dialogs/abusereport.h"
#include "desktop/dialogs/animationexportdialog.h"
#include "desktop/dialogs/animationimportdialog.h"
#include "desktop/dialogs/brushsettingsdialog.h"
#include "desktop/dialogs/colordialog.h"
#include "desktop/dialogs/dumpplaybackdialog.h"
#include "desktop/dialogs/inputdebugdialog.h"
#include "desktop/dialogs/inputsettingsdialog.h"
#include "desktop/dialogs/invitedialog.h"
#include "desktop/dialogs/layoutsdialog.h"
#include "desktop/dialogs/logindialog.h"
#include "desktop/dialogs/projectplaybackdialog.h"
#include "desktop/dialogs/projectrecordingsettingsdialog.h"
#include "desktop/dialogs/resetdialog.h"
#include "desktop/dialogs/resizedialog.h"
#include "desktop/dialogs/selectionalterdialog.h"
#include "desktop/dialogs/serverlogdialog.h"
#include "desktop/dialogs/sessionsettings.h"
#include "desktop/dialogs/sessionundodepthlimitdialog.h"
#include "desktop/dialogs/settingsdialog.h"
#include "desktop/dialogs/startdialog.h"
#include "desktop/dialogs/systeminfodialog.h"
#include "desktop/dialogs/tablettester.h"
#include "desktop/dialogs/toolbarconfigdialog.h"
#include "desktop/dialogs/touchtestdialog.h"
#include "desktop/dialogs/userinfodialog.h"
#include "desktop/docks/brushpalettedock.h"
#include "desktop/docks/colorcircle.h"
#include "desktop/docks/colorpalette.h"
#include "desktop/docks/colorsliders.h"
#include "desktop/docks/colorspinner.h"
#include "desktop/docks/layerlistdock.h"
#include "desktop/docks/navigator.h"
#include "desktop/docks/onionskins.h"
#include "desktop/docks/reference.h"
#include "desktop/docks/timeline.h"
#include "desktop/docks/titlewidget.h"
#include "desktop/docks/toolsettingsdock.h"
#include "desktop/filewrangler.h"
#include "desktop/main.h"
#include "desktop/mainwindow.h"
#include "desktop/notifications.h"
#include "desktop/scene/actionbaritem.h"
#include "desktop/scene/hudhandler.h"
#include "desktop/tabletinput.h"
#include "desktop/toolwidgets/annotationsettings.h"
#include "desktop/toolwidgets/brushsettings.h"
#include "desktop/toolwidgets/colorpickersettings.h"
#include "desktop/toolwidgets/cropsettings.h"
#include "desktop/toolwidgets/fillsettings.h"
#include "desktop/toolwidgets/gradientsettings.h"
#include "desktop/toolwidgets/inspectorsettings.h"
#include "desktop/toolwidgets/lasersettings.h"
#include "desktop/toolwidgets/lassofillsettings.h"
#include "desktop/toolwidgets/liquifysettings.h"
#include "desktop/toolwidgets/rotationsettings.h"
#include "desktop/toolwidgets/selectionsettings.h"
#include "desktop/toolwidgets/transformsettings.h"
#include "desktop/toolwidgets/zoomsettings.h"
#include "desktop/utils/actionbuilder.h"
#include "desktop/utils/connections.h"
#include "desktop/utils/qtguicompat.h"
#include "desktop/utils/recents.h"
#include "desktop/utils/widgetutils.h"
#include "desktop/view/canvaswrapper.h"
#include "desktop/view/lock.h"
#include "desktop/widgets/canvasframe.h"
#include "desktop/widgets/dualcolorbutton.h"
#include "desktop/widgets/largeiconmenu.h"
#include "desktop/widgets/netstatus.h"
#include "desktop/widgets/nonaltstealingmenubar.h"
#include "desktop/widgets/projectrecordingstatusbutton.h"
#include "desktop/widgets/viewstatus.h"
#include "desktop/widgets/viewstatusbar.h"
#include "libclient/canvas/blendmodes.h"
#include "libclient/canvas/canvasmodel.h"
#include "libclient/canvas/documentmetadata.h"
#include "libclient/canvas/layerlist.h"
#include "libclient/canvas/paintengine.h"
#include "libclient/canvas/selectionmodel.h"
#include "libclient/canvas/transformmodel.h"
#include "libclient/canvas/userlist.h"
#include "libclient/config/config.h"
#include "libclient/document.h"
#include "libclient/drawdance/eventlog.h"
#include "libclient/drawdance/perf.h"
#include "libclient/export/animationsaverrunnable.h"
#include "libclient/import/canvasloaderrunnable.h"
#include "libclient/import/loadresult.h"
#include "libclient/io/clipboard.h"
#include "libclient/io/files.h"
#include "libclient/io/pathinfo.h"
#include "libclient/net/client.h"
#include "libclient/net/login.h"
#include "libclient/parentalcontrols/parentalcontrols.h"
#include "libclient/tools/crop.h"
#include "libclient/tools/toolcontroller.h"
#include "libclient/utils/customshortcutmodel.h"
#include "libclient/utils/images.h"
#include "libclient/utils/logging.h"
#include "libclient/utils/scopedoverridecursor.h"
#include "libclient/utils/selectionalteration.h"
#include "libclient/utils/shortcutdetector.h"
#include "libclient/utils/strings.h"
#include "libclient/utils/wasmpersistence.h"
#include "libclient/view/enums.h"
#include "libshared/net/netutils.h"
#include "libshared/util/networkaccess.h"
#include "libshared/util/paths.h"
#include "libshared/util/whatismyip.h"
#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QFile>
#include <QIcon>
#include <QImageReader>
#include <QImageWriter>
#include <QInputDialog>
#include <QJsonDocument>
#include <QKeySequence>
#include <QLabel>
#include <QMenuBar>
#include <QMessageBox>
#include <QMimeData>
#include <QPointer>
#include <QProgressDialog>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QScreen>
#include <QSettings>
#include <QShortcutEvent>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStatusBar>
#include <QStyle>
#include <QTabBar>
#include <QTemporaryFile>
#include <QTextEdit>
#include <QThreadPool>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QWindow>
#include <functional>
#ifdef DRAWPILE_PROJECT_DIALOG
#	include "desktop/dialogs/projectdialog.h"
#endif
#ifdef DRAWPILE_PROJECT_INFO_DIALOG
#	include "desktop/dialogs/projectinfodialog.h"
#endif
#ifdef DRAWPILE_TIMELAPSE_DIALOG
#	include "desktop/dialogs/timelapsedialog.h"
#endif
#ifdef DRAWPILE_REPAIR_DIALOG
#	include "desktop/dialogs/projectrepairdialog.h"
#endif
#ifdef Q_OS_WIN
#	include "desktop/bundled/kis_tablet/kis_tablet_support_win.h"
#endif
#ifdef __EMSCRIPTEN__
#	include "libclient/wasmsupport.h"
#else
#	include "desktop/dialogs/projecteditdialog.h"
#	include "desktop/dialogs/choicedialog.h"
#endif
#ifdef DP_HAVE_BUILTIN_SERVER
#	include "libclient/server/builtinserver.h"
#endif
#if DP_HAVE_ACTIVITYBROADCAST
#	include "desktop/dialogs/activitybroadcastdialog.h"
#	include "libclient/io/activitybroadcast.h"
#endif
#ifdef Q_OS_MACOS
static constexpr auto CTRL_KEY = Qt::META;
#	include "desktop/widgets/macmenu.h"
#else
static constexpr auto CTRL_KEY = Qt::CTRL;
#endif

using std::placeholders::_1;
using std::placeholders::_2;
using std::placeholders::_3;
static constexpr int DEBOUNCE_MS = 250;

// clang-format off

MainWindow::MainWindow(bool restoreWindowPosition, bool singleSession)
	: QMainWindow(),
	  m_singleSession(singleSession),
	  m_smallScreenMode(isInitialSmallScreenMode()),
	  m_updatingInterfaceMode(true),
	  m_splitter(nullptr),
	  m_dockToolSettings(nullptr),
	  m_dockBrushPalette(nullptr),
	  m_dockInput(nullptr),
	  m_dockLayers(nullptr),
	  m_dockColorPalette(nullptr),
	  m_dockColorCircle(nullptr),
	  m_dockNavigator(nullptr),
	  m_dockOnionSkins(nullptr),
	  m_dockTimeline(nullptr),
	  m_dockReference(nullptr),
	  m_chatbox(nullptr),
	  m_viewLock(nullptr),
	  m_canvasView(nullptr),
	  m_viewStatusBar(nullptr),
	  m_netstatus(nullptr),
	  m_viewstatus(nullptr),
	  m_statusChatButton(nullptr),
	  m_projectPlaybackDialog(nullptr),
	  m_dumpPlaybackDialog(nullptr),
	  m_sessionSettings(nullptr),
	  m_serverLogDialog(nullptr),
#ifndef __EMSCRIPTEN__
	  m_recentMenu(nullptr),
#endif
	  m_lastLayerViewMode(nullptr),
	  m_currentdoctools(nullptr),
	  m_admintools(nullptr),
	  m_canvasbgtools(nullptr),
	  m_resizetools(nullptr),
	  m_putimagetools(nullptr),
	  m_undotools(nullptr),
	  m_drawingtools(nullptr),
	  m_brushSlots(nullptr),
	  m_dockToggles(nullptr),
	  m_tempToolSwitchShortcut(nullptr),
	  m_wasSessionLocked(false),
	  m_notificationsMuted(false),
	  m_initialCatchup(false),
	  m_toolStateNormal(true),
	  m_doc(nullptr)
#ifndef __EMSCRIPTEN__
	  , m_exitAction(RUNNING)
#endif
{
	// Avoid flickering of intermediate states.
	setUpdatesEnabled(false);
	// Animations are slow, ugly and cause crashes on Android and the browser.
	setAnimated(false);

	m_saveSplitterDebounce.setSingleShot(true);
	m_saveWindowDebounce.setSingleShot(true);
	m_updateIntendedDockStateDebounce.setSingleShot(true);
	m_restoreIntendedDockStateDebounce.setSingleShot(true);
	m_saveSplitterDebounce.setInterval(DEBOUNCE_MS);
	m_saveWindowDebounce.setInterval(DEBOUNCE_MS);
	m_updateIntendedDockStateDebounce.setInterval(DEBOUNCE_MS);
	m_restoreIntendedDockStateDebounce.setInterval(50);
#ifdef SINGLE_MAIN_WINDOW
	m_refitWindowDebounce.setSingleShot(true);
	m_refitWindowDebounce.setInterval(DEBOUNCE_MS);
#endif

	// The document (initially empty)
	DrawpileApp *app = &dpApp();
	config::Config *cfg = app->config();
	m_doc = new Document(app->canvasImplementation(), app->config(), this);

	// Set up the main window widgets
	// The central widget consists of a custom status bar and a splitter
	// which includes the chat box and the main view.
	// We don't use the normal QMainWindow statusbar to save some vertical space for the docks.
	QWidget *centralwidget = new QWidget;
	QVBoxLayout *mainwinlayout = new QVBoxLayout(centralwidget);
	mainwinlayout->setContentsMargins(0, 0, 0 ,0);
	// clang-format on
	mainwinlayout->setSpacing(0);
	setCentralWidget(centralwidget);

	// Work area is split between the canvas view and the chatbox
	m_splitter = new QSplitter(Qt::Vertical, centralwidget);
	m_splitterOriginalHandleWidth = m_splitter->handleWidth();

	mainwinlayout->addWidget(m_splitter);

	// Create custom status bar
	m_viewStatusBar = new widgets::ViewStatusBar;
	m_viewStatusBar->setSizeGripEnabled(false);
	mainwinlayout->addWidget(m_viewStatusBar);

	// Create status indicator widgets
	m_viewstatus = new widgets::ViewStatus(this);
	m_viewstatus->setHidden(m_smallScreenMode);
	m_viewStatusBar->addPermanentWidget(m_viewstatus);

	m_netstatus = new widgets::NetStatus(this);
	m_viewStatusBar->addPermanentWidget(m_netstatus);

	// Statusbar chat button: this is normally hidden and only shown
	// when there are unread chat messages.
	m_statusChatButton = new QToolButton(this);
	m_statusChatButton->setToolButtonStyle(Qt::ToolButtonIconOnly);
	m_statusChatButton->setAutoRaise(true);
	m_statusChatButton->setIcon(
		QIcon::fromTheme(QStringLiteral("drawpile_chat")));
	utils::setWidgetRetainSizeWhenHidden(m_statusChatButton, true);
	m_statusChatButton->hide();
	m_viewStatusBar->addPermanentWidget(m_statusChatButton);

	m_statusAutoRecordButton = new widgets::ProjectRecordingStatusButton(this);
	m_viewStatusBar->addPermanentWidget(m_statusAutoRecordButton);

	m_viewLock = new view::Lock(this);

	int SPLITTER_WIDGET_IDX = 0;

	// Create canvas view (first splitter item)
	m_canvasView =
		view::CanvasWrapper::instantiate(app->canvasImplementation(), this);
	m_canvasView->setShowToggleItems(m_smallScreenMode, m_leftyMode);

	m_canvasFrame = new widgets::CanvasFrame(m_canvasView->viewWidget());
	m_splitter->addWidget(m_canvasFrame);
	m_splitter->setCollapsible(SPLITTER_WIDGET_IDX++, false);

	// Create the chatbox
	m_chatbox = new widgets::ChatBox(m_doc, m_smallScreenMode, this);
	m_splitter->addWidget(m_chatbox);

	connect(
		m_chatbox, &widgets::ChatBox::reattachNowPlease, this, [this, cfg]() {
			m_splitter->addWidget(m_chatbox);
			QByteArray state = cfg->getLastWindowViewState();
			bool haveSplitterState =
				!state.isEmpty() && m_splitter->restoreState(state);
			if(!haveSplitterState || m_chatbox->isCollapsed()) {
				int h = height();
				m_splitter->setSizes({h * 2 / 3, h / 3});
			}
		});

	// Nice initial division between canvas and chat
	{
		const int h = height();
		m_splitter->setSizes(QList<int>() << (h * 2 / 3) << (h / 3));
	}

	m_dualColorButton = new widgets::DualColorButton(this);

	// Create docks
	createDocks();
	resetDefaultDocks();

	// Crete persistent dialogs
	m_sessionSettings = new dialogs::SessionSettingsDialog(m_doc, this);
	m_serverLogDialog = new dialogs::ServerLogDialog(this);
	m_serverLogDialog->setModel(m_doc->serverLog());
	// clang-format off

	// Document <-> Main window connections
	connect(m_doc, &Document::canvasChanged, this, &MainWindow::onCanvasChanged);
	connect(m_doc, &Document::canvasSaveStarted, this, &MainWindow::onCanvasSaveStarted);
	connect(m_doc, &Document::canvasSaved, this, &MainWindow::onCanvasSaved);
#ifdef __EMSCRIPTEN__
	connect(m_doc, &Document::canvasDownloadStarted, this, &MainWindow::onCanvasDownloadStarted);
	connect(m_doc, &Document::canvasDownloadReady, this, &MainWindow::onCanvasDownloadReady);
	connect(m_doc, &Document::canvasDownloadError, this, &MainWindow::onCanvasDownloadError);
#endif
	connect(m_doc, &Document::templateExported, this, &MainWindow::onTemplateExported);
	connect(m_doc, &Document::dirtyCanvas, this, &MainWindow::setWindowModified);
	connect(m_doc, &Document::sessionTitleChanged, this, &MainWindow::updateTitle);
	connect(m_doc, &Document::currentPathChanged, this, &MainWindow::updateTitle);
#if !defined(Q_OS_ANDROID) && !defined(__EMSCRIPTEN__)
	connect(
		m_doc, &Document::exportPathChanged, this,
		&MainWindow::updateExportPath);
#endif
	connect(
		m_doc, &Document::projectPathChanged, this,
		&MainWindow::updateProjectActions);
	connect(m_doc, &Document::recorderStateChanged, this, &MainWindow::setRecorderStatus);
	connect(m_doc, &Document::sessionResetState, this, &MainWindow::showResetNoticeDialog, Qt::QueuedConnection);
	// clang-format on
	connect(
		m_doc, &Document::permissionDenied, this,
		&MainWindow::showPermissionDeniedMessage);

	connect(
		m_doc, &Document::resetImageTooLarge, this,
		&MainWindow::showResetImageTooLargeErrorMessage, Qt::QueuedConnection);

	// Tool dock connections
	m_tempToolSwitchShortcut = new ShortcutDetector(this);

	m_canvasView->connectCanvasFrame(m_canvasFrame);
	m_canvasView->connectDocument(m_doc);
	m_canvasView->connectMainWindow(this);
	m_canvasView->connectLayers(m_dockLayers);
	m_canvasView->connectNavigator(m_dockNavigator);
	m_canvasView->connectLock(m_viewLock);
	m_canvasView->connectViewStatus(m_viewstatus);
	m_canvasView->connectViewStatusBar(m_viewStatusBar);
	m_canvasView->connectToolSettings(m_dockToolSettings);
	m_dockLayers->setTimeline(m_dockTimeline);
	// clang-format off

	connect(m_dockLayers, &docks::LayerList::layerSelected, this, &MainWindow::triggerUpdateLockState);
	connect(m_dockLayers, &docks::LayerList::activeLayerVisibilityChanged, this, &MainWindow::triggerUpdateLockState);

	connect(m_dockToolSettings, &docks::ToolSettings::toolChanged, this, &MainWindow::toolChanged);
	connect(m_dockToolSettings, &docks::ToolSettings::activeBrushChanged, this, &MainWindow::triggerUpdateLockState);
	connect(
		m_dockToolSettings, &docks::ToolSettings::requiresSelectionChanged,
		this, &MainWindow::triggerUpdateLockState);
	connect(
		m_dockToolSettings, &docks::ToolSettings::showMessageRequested, this,
		[this](const QString &message) {
			m_canvasView->showPopupNotice(message);
		});

	// Color docks
	connect(m_dockToolSettings, &docks::ToolSettings::foregroundColorChanged, m_dockColorPalette, &docks::ColorPaletteDock::setColor);
	connect(m_dockToolSettings, &docks::ToolSettings::foregroundColorChanged, m_dockColorSpinner, &docks::ColorSpinnerDock::setColor);
	connect(m_dockToolSettings, &docks::ToolSettings::foregroundColorChanged, m_dockColorSliders, &docks::ColorSliderDock::setColor);
	connect(m_dockToolSettings, &docks::ToolSettings::foregroundColorChanged, m_dockColorCircle, &docks::ColorCircleDock::setColor);
	connect(m_dockToolSettings, &docks::ToolSettings::lastUsedColorsChanged, m_dockColorPalette, &docks::ColorPaletteDock::setLastUsedColors);
	connect(m_dockToolSettings, &docks::ToolSettings::lastUsedColorsChanged, m_dockColorSpinner, &docks::ColorSpinnerDock::setLastUsedColors);
	connect(m_dockToolSettings, &docks::ToolSettings::lastUsedColorsChanged, m_dockColorSliders, &docks::ColorSliderDock::setLastUsedColors);
	connect(m_dockToolSettings, &docks::ToolSettings::lastUsedColorsChanged, m_dockColorCircle, &docks::ColorCircleDock::setLastUsedColors);
	connect(m_dockColorPalette, &docks::ColorPaletteDock::colorSelected, m_dockToolSettings, &docks::ToolSettings::setForegroundColor);
	connect(m_dockColorSpinner, &docks::ColorSpinnerDock::colorSelected, m_dockToolSettings, &docks::ToolSettings::setForegroundColor);
	connect(m_dockColorSliders, &docks::ColorSliderDock::colorSelected, m_dockToolSettings, &docks::ToolSettings::setForegroundColor);
	connect(m_dockColorCircle, &docks::ColorCircleDock::colorSelected, m_dockToolSettings, &docks::ToolSettings::setForegroundColor);
	connect(m_dockReference, &docks::ReferenceDock::colorPicked, m_dockToolSettings, &docks::ToolSettings::setForegroundColor);
	connect(
		m_dockToolSettings, &docks::ToolSettings::colorAdjustRequested,
		m_dockColorSliders, &docks::ColorSliderDock::adjustColor);

	// Dual color button
	connect(
		m_dockToolSettings, &docks::ToolSettings::foregroundColorChanged,
		m_dualColorButton, &widgets::DualColorButton::setForegroundColor);
	connect(
		m_dockToolSettings, &docks::ToolSettings::backgroundColorChanged,
		m_dualColorButton, &widgets::DualColorButton::setBackgroundColor);
	connect(
		m_dualColorButton, &widgets::DualColorButton::foregroundClicked,
		m_dockToolSettings, &docks::ToolSettings::changeForegroundColor);
	connect(
		m_dualColorButton, &widgets::DualColorButton::backgroundClicked,
		m_dockToolSettings, &docks::ToolSettings::changeBackgroundColor);
	connect(
		m_dualColorButton, &widgets::DualColorButton::swapClicked,
		m_dockToolSettings, &docks::ToolSettings::swapColors);
	connect(
		m_dualColorButton, &widgets::DualColorButton::resetClicked,
		m_dockToolSettings, &docks::ToolSettings::resetColors);

	// Network client <-> UI connections
	connect(
		m_doc, &Document::catchupProgress, this,
		&MainWindow::updateCatchupProgress);
	connect(
		m_doc, &Document::catchupProgress, m_netstatus,
		&widgets::NetStatus::setCatchupProgress);
	connect(
		m_doc, &Document::streamResetProgress, this,
		&MainWindow::updateStreamResetProgress);

	connect(
		m_doc->client(), &net::Client::serverStatusUpdate, m_viewStatusBar,
		&widgets::ViewStatusBar::setSessionHistorySize);
	connect(
		m_doc->client(), &net::Client::lagMeasured, m_viewStatusBar,
		&widgets::ViewStatusBar::setLatency);

	connect(m_chatbox, &widgets::ChatBox::message, m_doc->client(), &net::Client::sendMessage);
	connect(m_dockTimeline, &docks::Timeline::timelineEditCommands, m_doc->client(), &net::Client::sendCommands);

	connect(m_serverLogDialog, &dialogs::ServerLogDialog::opCommand, m_doc->client(), &net::Client::sendMessage);
	connect(m_dockLayers, &docks::LayerList::layerCommands, m_doc->client(), &net::Client::sendCommands);

	connect(m_doc->client(), &net::Client::userInfoRequested, this, &MainWindow::sendUserInfo);
	connect(m_doc->client(), &net::Client::currentBrushRequested, this, &MainWindow::sendCurrentBrush);
	connect(m_doc->client(), &net::Client::currentBrushReceived, this, &MainWindow::receiveCurrentBrush);

	connect(m_doc->client(), &net::Client::bansImported, m_sessionSettings, &dialogs::SessionSettingsDialog::bansImported);
	connect(m_doc->client(), &net::Client::bansExported, m_sessionSettings, &dialogs::SessionSettingsDialog::bansExported);
	connect(m_doc->client(), &net::Client::bansImpExError, m_sessionSettings, &dialogs::SessionSettingsDialog::bansImpExError);
	connect(m_sessionSettings, &dialogs::SessionSettingsDialog::requestBanImport, m_doc->client(), &net::Client::requestBanImport);
	connect(m_sessionSettings, &dialogs::SessionSettingsDialog::requestBanExport, m_doc->client(), &net::Client::requestBanExport);
	connect(m_sessionSettings, &dialogs::SessionSettingsDialog::requestUpdateAuthList, m_doc->client(), &net::Client::requestUpdateAuthList);

	// Tool controller <-> UI connections
	// clang-format on
	connect(
		m_doc->toolCtrl(), &tools::ToolController::colorUsed,
		m_dockToolSettings, &docks::ToolSettings::addLastUsedColor);
	connect(
		m_doc->toolCtrl(), &tools::ToolController::currentBrushUsed,
		m_dockToolSettings->brushSettings(),
		&tools::BrushSettings::addCurrentPresetToHistory);
	connect(
		m_doc->toolCtrl(), &tools::ToolController::actionCancelled,
		m_dockToolSettings->colorPickerSettings(),
		&tools::ColorPickerSettings::cancelPickFromScreen);
	connect(
		m_dockToolSettings, &docks::ToolSettings::foregroundColorChanged,
		m_dockToolSettings->colorPickerSettings(),
		&tools::ColorPickerSettings::setCurrentColor);
	connect(
		m_doc->toolCtrl(), &tools::ToolController::toolStateChanged, this,
		&MainWindow::setToolState, Qt::QueuedConnection);
	connect(
		m_doc->toolCtrl(), &tools::ToolController::statusTextRequested,
		m_viewStatusBar, &widgets::ViewStatusBar::showToolMessage);
	connect(
		m_doc->toolCtrl(), &tools::ToolController::cropRequested, this,
		&MainWindow::triggerCropAction);
	// clang-format off

	connect(m_dockLayers, &docks::LayerList::layerSelected, m_doc->toolCtrl(), &tools::ToolController::setActiveLayer);
	connect(
		m_dockLayers, &docks::LayerList::layerSelectionChanged,
		m_doc->toolCtrl(), &tools::ToolController::setSelectedLayers);
	connect(m_dockLayers, &docks::LayerList::layerSelected, m_dockTimeline, &docks::Timeline::setCurrentLayer);
	connect(m_dockTimeline, &docks::Timeline::layerSelected, m_dockLayers, &docks::LayerList::selectLayer);
	// clang-format on
	connect(
		m_dockTimeline, &docks::Timeline::blankLayerSelected, m_dockLayers,
		&docks::LayerList::clearLayerSelection);
	connect(
		m_dockTimeline, &docks::Timeline::layersChecked, m_dockLayers,
		&docks::LayerList::setCheckedLayers);
	// clang-format off
	connect(m_doc->toolCtrl(), &tools::ToolController::activeAnnotationChanged,
			m_dockToolSettings->annotationSettings(), &tools::AnnotationSettings::setSelectionId);
	connect(
		m_dockToolSettings->annotationSettings(),
		&tools::AnnotationSettings::selectionIdChanged, this,
		&MainWindow::updateSelectTransformActions);
	// clang-format on
	connect(
		m_dockToolSettings->annotationSettings(),
		&tools::AnnotationSettings::showAnnotationsRequested, this, [this] {
			QAction *showannotations = getAction("showannotations");
			if(!showannotations->isChecked()) {
				showannotations->toggle();
			}
		});
	// clang-format off
	connect(
		m_dockLayers, &docks::LayerList::layerSelected, m_chatbox,
		&widgets::ChatBox::setCurrentLayer);
	connect(
		m_dockToolSettings->brushSettings(),
		&tools::BrushSettings::editBrushRequested, this,
		&MainWindow::showBrushSettingsDialogBrush);
	connect(
		m_dockToolSettings->brushSettings(),
		&tools::BrushSettings::stabilizerSettingsRequested, this,
		&MainWindow::showInputSettingsDialogStabilizerPage);
	connect(
		m_dockToolSettings->selectionSettings(),
		&tools::SelectionSettings::stabilizerSettingsRequested, this,
		&MainWindow::showInputSettingsDialogStabilizerPage);
	connect(
		m_dockToolSettings->lassoFillSettings(),
		&tools::LassoFillSettings::stabilizerSettingsRequested, this,
		&MainWindow::showInputSettingsDialogStabilizerPage);
	connect(
		m_dockBrushPalette, &docks::BrushPalette::editBrushRequested, this,
		&MainWindow::showBrushSettingsDialogPreset);
	// clang-format on
	connect(
		m_dockToolSettings->laserPointerSettings(),
		&tools::LaserPointerSettings::showLaserTrailsRequested, this, [this] {
			QAction *showlasers = getAction("showlasers");
			if(!showlasers->isChecked()) {
				showlasers->toggle();
			}
		});
	// clang-format off

	// Network status changes
	connect(m_doc, &Document::serverConnected, this, &MainWindow::onServerConnected);
	connect(m_doc, &Document::serverLoggedIn, this, &MainWindow::onServerLogin);
	connect(m_doc, &Document::serverDisconnected, this, &MainWindow::onServerDisconnected);
	connect(m_doc, &Document::serverDisconnectedAgain, this, &MainWindow::onServerDisconnectedAgain);
	connect(m_doc, &Document::serverDisconnected, this, [this]() {
		m_viewStatusBar->setSessionHistorySize(-1);
		m_viewStatusBar->setLatency(-1);
	});
	connect(
		m_doc, &Document::compatibilityModeChanged, this,
		&MainWindow::onCompatibilityModeChanged);
	connect(
		m_doc, &Document::compatibilityModeChanged, m_dockToolSettings,
		&docks::ToolSettings::setCompatibilityMode);
	connect(m_doc, &Document::sessionNsfmChanged, this, &MainWindow::onNsfmChanged);

	connect(m_doc, &Document::serverConnected, m_netstatus, &widgets::NetStatus::connectingToHost);
	connect(m_doc, &Document::serverRedirected, m_netstatus, &widgets::NetStatus::connectingToHost);
	connect(m_doc, &Document::serverSocketTypeChanged, m_netstatus, &widgets::NetStatus::setSocketType);
	connect(m_doc->client(), &net::Client::serverDisconnecting, m_netstatus, &widgets::NetStatus::hostDisconnecting);
	connect(m_doc, &Document::serverDisconnected, m_netstatus, &widgets::NetStatus::hostDisconnected);
	connect(m_sessionSettings, &dialogs::SessionSettingsDialog::joinPasswordChanged, m_netstatus, &widgets::NetStatus::setJoinPassword);
	// clang-format on
	connect(
		m_doc, &Document::sessionHasPasswordChanged, m_netstatus,
		&widgets::NetStatus::setHaveJoinPassword);
	connect(
		m_doc, &Document::sessionPasswordChanged, m_netstatus,
		&widgets::NetStatus::setJoinPassword);
	connect(
		m_doc, &Document::sessionOutOfSpaceChanged, this,
		&MainWindow::triggerUpdateLockState);
	connect(
		m_doc, &Document::preparingResetChanged, this,
		&MainWindow::triggerUpdateLockState);
	connect(
		this, &MainWindow::lockStateUpdateRequested, this,
		&MainWindow::updateLockState, Qt::QueuedConnection);
	// clang-format off

	connect(m_doc->client(), SIGNAL(bytesReceived(int)), m_netstatus, SLOT(bytesReceived(int)));
	connect(m_doc->client(), &net::Client::bytesSent, m_netstatus, &widgets::NetStatus::bytesSent);
	connect(m_doc->client(), &net::Client::lagMeasured, m_netstatus, &widgets::NetStatus::lagMeasured);

	// clang-format on
	connect(app, &DrawpileApp::focusCanvas, this, [this, cfg] {
		if(cfg->getDoubleTapAltToFocusCanvas()) {
			m_canvasView->viewWidget()->setFocus();
		}
	});

	// Create actions and menus
	setupActions();
	setDrawingToolsEnabled(false);
#if !defined(Q_OS_ANDROID) && !defined(__EMSCRIPTEN__)
	updateExportPath(m_doc->exportPath());
#endif
	m_dockToolSettings->triggerUpdate();

	// Restore settings and show the window
	updateTitle();
	readSettings(restoreWindowPosition);
	setupBrushShortcuts();
	setupHud();

	// Set status indicators
	updateLockState();
	setRecorderStatus(false);

	// Actually paint the window
	reenableUpdates();

#ifdef Q_OS_MACOS
	MacMenu::instance()->addWindow(this);
#endif

	setCorner(Qt::BottomRightCorner, Qt::RightDockWidgetArea);
	setCorner(Qt::TopRightCorner, Qt::RightDockWidgetArea);
	setCorner(Qt::BottomLeftCorner, Qt::LeftDockWidgetArea);
	setCorner(Qt::TopLeftCorner, Qt::LeftDockWidgetArea);

#ifdef SINGLE_MAIN_WINDOW
	app->deleteAllMainWindowsExcept(this);
#endif

	CFG_BIND_NOTIFY(cfg, InterfaceMode, this, MainWindow::updateInterfaceMode);
	CFG_BIND_SET(cfg, LeftyMode, this, MainWindow::setLeftyMode);
	CFG_BIND_SET(cfg, ToolBarConfig, this, MainWindow::setToolBarConfig);
	CFG_BIND_NOTIFY(
		cfg, TemporaryToolSwitch, this, MainWindow::updateTemporaryToolSwitch);
	CFG_BIND_NOTIFY(
		cfg, TemporaryToolSwitchMs, this,
		MainWindow::updateTemporaryToolSwitch);
	CFG_BIND_SET(cfg, ActionBar, this, MainWindow::setActionBarSetting);
	CFG_BIND_SET(
		cfg, ActionBarLocation, this, MainWindow::setActionBarLocation);
	CFG_BIND_SET(
		cfg, FreehandRightClickAction, this,
		MainWindow::setFreehandRightClickAction);
	CFG_BIND_ACTION(
		cfg, AutomaticAlphaPreserve, getAction("layerautomaticalphapreserve"));
	CFG_BIND_ACTION(cfg, LeftyMode, getAction("smallscreenleftymode"));
	CFG_BIND_SET(
		cfg, DonationLinksEnabled, this, MainWindow::setDonationLinkEnabled);
#ifndef __EMSCRIPTEN__
	CFG_BIND_SET(
		cfg, PreferredSaveFormat, this, MainWindow::setPreferredSaveFormat);
#endif
	CFG_BIND_SET(
		cfg, ShowViewModeNotices, m_viewLock,
		view::Lock::setShowViewModeNotices);
	CFG_BIND_ACTION(cfg, ShowViewModeNotices, getAction("layerviewnotices"));
	cfg->trySubmit();

	m_updatingInterfaceMode = false;
	updateInterfaceMode();

#ifdef SINGLE_MAIN_WINDOW
	connect(
		compat::widgetScreen(*this), &QScreen::availableGeometryChanged, this,
		&MainWindow::startRefitWindowDebounce);
#endif
	startRefitWindowDebounce();

	connect(
		this, &MainWindow::dockTabUpdateRequested, this,
		&MainWindow::updateDockTabs, Qt::QueuedConnection);
	emit dockTabUpdateRequested();

	connect(
		&m_updateIntendedDockStateDebounce, &QTimer::timeout, this,
		&MainWindow::updateIntendedDockState);
	connect(
		&m_restoreIntendedDockStateDebounce, &QTimer::timeout, this,
		&MainWindow::restoreIntendedDockState);
	connect(
		this, &MainWindow::resizeReactionRequested, this,
		&MainWindow::reactToResize, Qt::QueuedConnection);
#if defined(Q_OS_ANDROID) && defined(KRITA_QT_SCREEN_DENSITY_ADJUSTMENT)
	connect(
		app, &DrawpileApp::androidScalingDialogShown, this,
		&MainWindow::handleAndroidScalingDialogShown, Qt::QueuedConnection);
	connect(
		app, &DrawpileApp::androidScalingDialogDismissed, this,
		&MainWindow::handleAndroidScalingDialogDismissed, Qt::QueuedConnection);
#endif
	connect(
		this, &MainWindow::smallScreenPreviewRequested, this,
		&MainWindow::showSmallScreenModePreview, Qt::QueuedConnection);
	m_resizeReactionPending = false;
	m_updateIntendedDockStateDebounce.stop();
	m_restoreIntendedDockStateDebounce.stop();
	QTimer::singleShot(DEBOUNCE_MS, this, &MainWindow::updateIntendedDockState);

	int brushMode = int(m_dockToolSettings->brushSettings()->getBrushMode());
	updateFreehandToolButton(
		brushMode == int(tools::BrushSettings::UnknownMode)
			? int(tools::BrushSettings::NormalMode)
			: brushMode);

	updateProjectActions();

	if(m_smallScreenMode) {
		if(app->isAndroidScalingDialogShown()) {
			Q_EMIT smallScreenPreviewRequested();
		}
	} else if(!m_chatbox->isCollapsed()) {
		getAction("togglechat")->trigger();
	}

	DRAWPILE_FS_PERSIST();
}

MainWindow::~MainWindow()
{
#ifdef Q_OS_MACOS
	MacMenu::instance()->removeWindow(this);
#endif

	// Clear this out first so there will be no weird signals emitted
	// while the document is being torn down.
	m_canvasView->disposeScene();
	// clang-format off

	// Make sure all child dialogs are closed
	for(auto *child : findChildren<QDialog *>(QString(), Qt::FindDirectChildrenOnly)) {
		delete child;
	}

	dpAppConfig()->trySubmit();
	DRAWPILE_FS_PERSIST();
}

// clang-format on
QMenu *MainWindow::createPopupMenu()
{
	QMenu *menu = QMainWindow::createPopupMenu();
	menu->addSeparator();
	menu->addAction(getAction("toolbarconfig"));
	if(m_smallScreenMode) {
		menu->addAction(getAction("smallscreensidetoolbar"));
		menu->addAction(getAction("smallscreenbottomtoolbar"));
		menu->addAction(getAction("smallscreenleftymode"));
	}
	return menu;
}

void MainWindow::autoJoin(
	const QUrl &url, const QString &autoRecordPath, int connectStrategy)
{
	if(m_singleSession) {
		m_doc->client()->setSessionUrl(url);
		connectToSession(url, autoRecordPath, connectStrategy, false);
	} else {
		dialogs::StartDialog *dlg =
			showStartDialogOnPage(int(dialogs::StartDialog::Join));
		dlg->autoJoin(url, autoRecordPath, connectStrategy);
	}
}

void MainWindow::onCanvasChanged(canvas::CanvasModel *canvas)
{
	setNormalLayerViewMode();

	m_canvasView->setCanvas(canvas);
	m_flipbookState = dialogs::Flipbook::State();

	connect(
		this, &MainWindow::initialCatchupFinished, canvas,
		&canvas::CanvasModel::requestProjectRecordingMetadata);

	canvas::AclState *aclState = canvas->aclState();
	connect(
		aclState, &canvas::AclState::localOpChanged, this,
		&MainWindow::onOperatorModeChange);
	connect(
		aclState, &canvas::AclState::localLockChanged, this,
		&MainWindow::triggerUpdateLockState);
	connect(
		aclState, &canvas::AclState::resetLockChanged, this,
		&MainWindow::triggerUpdateLockState);
	connect(
		aclState, &canvas::AclState::featureAccessChanged, this,
		&MainWindow::onFeatureAccessChange);
	connect(
		aclState, &canvas::AclState::ownFeatureLimitChanged, this,
		&MainWindow::onFeatureLimitChanged);

	canvas::PaintEngine *paintEngine = canvas->paintEngine();
	connect(
		paintEngine, &canvas::PaintEngine::undoDepthLimitSet, this,
		&MainWindow::onUndoDepthLimitSet);
	tools::ToolController *toolCtrl = m_doc->toolCtrl();
	connect(
		toolCtrl, &tools::ToolController::selectionEditActiveChanged,
		paintEngine, &canvas::PaintEngine::setSelectionEditActive);
	connect(
		toolCtrl, &tools::ToolController::cropAreaChanged, canvas,
		&canvas::CanvasModel::setCropArea);
	connect(
		toolCtrl, &tools::ToolController::cropAreaChanged, this,
		&MainWindow::updateSelectTransformActions);

	connect(canvas, &canvas::CanvasModel::chatMessageReceived, this, [this]() {
		// Show a "new message" indicator when the chatbox is collapsed
		QList<int> sizes = m_splitter->sizes();
		if(sizes.length() > 1 && sizes.at(1) == 0) {
			m_statusChatButton->show();
		}
	});

	connect(
		canvas, &canvas::CanvasModel::layerAutoselectRequest, m_dockLayers,
		&docks::LayerList::autoSelectLayer);
	connect(
		canvas, &canvas::CanvasModel::colorPicked, m_dockToolSettings,
		&docks::ToolSettings::setForegroundColor);
	connect(
		canvas, &canvas::CanvasModel::colorPickFinished,
		m_dockToolSettings->colorPickerSettings(),
		&tools::ColorPickerSettings::addColor);
	connect(
		canvas, &canvas::CanvasModel::canvasInspected,
		m_dockToolSettings->inspectorSettings(),
		&tools::InspectorSettings::onCanvasInspected);
	connect(
		canvas, &canvas::CanvasModel::previewAnnotationRequested, toolCtrl,
		&tools::ToolController::setActiveAnnotation);

	connect(
		m_dockLayers, &docks::LayerList::fillSourceSet, canvas->layerlist(),
		&canvas::LayerListModel::setFillSourceLayerId);
	connect(
		canvas->layerlist(), &canvas::LayerListModel::fillSourceSet,
		m_dockLayers, &docks::LayerList::updateFillSourceLayerId);
	connect(
		canvas->layerlist(), &canvas::LayerListModel::fillSourceSet,
		m_dockToolSettings->fillSettings(),
		&tools::FillSettings::updateFillSourceLayerId);
	connect(
		canvas->layerlist(), &canvas::LayerListModel::fillSourceSet, this,
		&MainWindow::triggerUpdateLockState);
	connect(
		canvas->selection(), &canvas::SelectionModel::selectionChanged, this,
		&MainWindow::updateSelectTransformActions);
	connect(
		canvas->selection(), &canvas::SelectionModel::selectionChanged, this,
		&MainWindow::triggerUpdateLockStateOnSelectionChange);
	connect(
		canvas->transform(), &canvas::TransformModel::transformChanged, this,
		&MainWindow::updateSelectTransformActions);
	connect(
		canvas, &canvas::CanvasModel::cropAreaChanged, this,
		&MainWindow::updateSelectTransformActions);
	connect(
		canvas->selection(), &canvas::SelectionModel::selectionChanged,
		m_dockToolSettings->fillSettings(),
		&tools::FillSettings::updateSelection);

	connect(
		canvas, &canvas::CanvasModel::userJoined, this,
		[this](int, const QString &name) {
			m_viewStatusBar->showMessage(tr("🙋 %1 joined!").arg(name), 2000);
		});

	connect(
		m_serverLogDialog, &dialogs::ServerLogDialog::inspectModeChanged,
		canvas, [this, canvas](unsigned int contextId) {
			canvas->inspectCanvas(
				contextId,
				m_dockToolSettings->inspectorSettings()->isShowTiles());
		});
	connect(
		m_serverLogDialog, &dialogs::ServerLogDialog::inspectModeStopped,
		canvas, &canvas::CanvasModel::stopInspectingCanvas);

	updateLayerViewMode();

	m_dockLayers->setCanvas(canvas);
	m_serverLogDialog->setUserList(canvas->userlist());
	m_dockNavigator->setCanvasModel(canvas);
	m_dockTimeline->setCanvas(canvas);

	connect(
		m_dockTimeline, &docks::Timeline::frameSelected, paintEngine,
		&canvas::PaintEngine::setViewFrame);
	connect(
		m_dockTimeline, &docks::Timeline::trackHidden, paintEngine,
		&canvas::PaintEngine::setTrackVisibility);
	connect(
		m_dockTimeline, &docks::Timeline::trackOnionSkinEnabled, paintEngine,
		&canvas::PaintEngine::setTrackOnionSkin);
	connect(
		m_dockTimeline, &docks::Timeline::trackMoveLockEnabled, paintEngine,
		&canvas::PaintEngine::setTrackMoveLock);
	connect(
		m_dockTimeline, &docks::Timeline::frameViewModeRequested, this,
		&MainWindow::autoSetFrameViewMode);

	connect(
		m_dockOnionSkins, &docks::OnionSkinsDock::onionSkinsChanged,
		paintEngine, &canvas::PaintEngine::setOnionSkins);
	m_dockOnionSkins->triggerUpdate();

	connect(
		canvas, &canvas::CanvasModel::restoreLocalStateViewMode, this,
		&MainWindow::restoreViewMode);

	connect(
		canvas, &canvas::CanvasModel::projectRecordingStarted, this,
		&MainWindow::onProjectRecordingStarted);
	connect(
		canvas, &canvas::CanvasModel::projectRecordingStopped, this,
		&MainWindow::onProjectRecordingStopped);
	connect(
		canvas, &canvas::CanvasModel::projectRecordingSizeLimitWarning, this,
		&MainWindow::showProjectRecordingSizeLimitWarning);
	connect(
		canvas, &canvas::CanvasModel::projectRecordingErrorOccurred, this,
		&MainWindow::showProjectRecordingError);

	m_dockToolSettings->inspectorSettings()->setUserList(canvas->userlist());

	// Make sure the UI matches the default feature access level
	m_currentdoctools->setEnabled(true);
	setDrawingToolsEnabled(true);
	for(int i = 0; i < DP_FEATURE_COUNT; ++i) {
		DP_Feature f = DP_Feature(i);
		onFeatureAccessChange(f, aclState->canUseFeature(f));
	}
	for(int i = 0; i < DP_FEATURE_LIMIT_COUNT; ++i) {
		DP_FeatureLimit fl = DP_FeatureLimit(i);
		onFeatureLimitChanged(fl, aclState->featureLimit(fl));
	}
	onUndoDepthLimitSet(paintEngine->undoDepthLimit());
	paintEngine->setShowSelectionMask(
		getAction("showselectionmask")->isChecked());
	paintEngine->setSelectionEditActive(toolCtrl->isSelectionEditActive());
	getAction("resetsession")->setEnabled(true);
	getAction("autorecord")->setChecked(canvas->isProjectRecording());
	m_statusAutoRecordButton->setCanvas(canvas);

	QAction *retainProjectRecordings = searchAction("retainprojectrecordings");
	if(retainProjectRecordings) {
		retainProjectRecordings->setChecked(
			canvas->isRetainProjectRecordings());
		connect(
			canvas, &canvas::CanvasModel::retainProjectRecordingsChanged,
			retainProjectRecordings, &QAction::setChecked);
		connect(
			retainProjectRecordings, &QAction::triggered, canvas,
			&canvas::CanvasModel::setRetainProjectRecordings);
	}

	updateSelectTransformActions();
	onProjectRecordingStopped(false);

	if(!m_doc->client()->isConnected()) {
		Q_EMIT hostSessionEnabled(true);
	}
}

bool MainWindow::canReplace() const
{
	return !getReplacementCriteria();
}

#ifdef __EMSCRIPTEN__
bool MainWindow::shouldPreventUnload() const
{
	return m_singleSession ? m_doc->client()->isLoggedIn() : !canReplace();
}

void MainWindow::handleMouseLeave()
{
	m_canvasView->clearKeys();
	dpAppConfig()->trySubmit();
	DRAWPILE_FS_PERSIST();
}
#endif

MainWindow::ReplacementCriteria MainWindow::getReplacementCriteria() const
{
	ReplacementCriteria rc;
	if(m_doc->isDirty()) {
		rc.setFlag(ReplacementCriterion::Dirty);
	}
	if(m_doc->client()->isConnected()) {
		rc.setFlag(ReplacementCriterion::Connected);
	}
	if(m_doc->isRecording()) {
		rc.setFlag(ReplacementCriterion::Recording);
	}
	if(m_projectPlaybackDialog || m_dumpPlaybackDialog) {
		rc.setFlag(ReplacementCriterion::Playback);
	}
	return rc;
}

void MainWindow::questionOpenFileWindowReplacement(
	const std::function<void(bool)> &block)
{
	questionWindowReplacement(
		tr("Open"),
		tr("You're about to open a new file and close this window."), block);
}

void MainWindow::questionWindowReplacement(
	const QString &title, const QString &action,
	const std::function<void(bool)> &block)
{
#ifdef SINGLE_MAIN_WINDOW
	ReplacementCriteria rc = getReplacementCriteria();
	if(rc) {
		QStringList effects;
		if(rc.testFlag(ReplacementCriterion::Connected)) {
			//: This is an effect of what will happen when closing the window.
			//: It will potentially be put into a list with other effects.
			effects.append(tr("disconnect you from the session"));
		}
		if(rc.testFlag(ReplacementCriterion::Dirty)) {
			//: This is an effect of what will happen when closing the window.
			//: It will potentially be put into a list with other effects.
			effects.append(tr("lose any unsaved changes"));
		}
		if(rc.testFlag(ReplacementCriterion::Recording)) {
			//: This is an effect of what will happen when closing the window.
			//: It will potentially be put into a list with other effects.
			effects.append(tr("stop your recording"));
		}
		if(rc.testFlag(ReplacementCriterion::Playback)) {
			//: This is an effect of what will happen when closing the window.
			//: It will potentially be put into a list with other effects.
			effects.append(tr("discard your playback"));
		}
		QString message;
		switch(effects.size()) {
		case 1:
			message = tr("Doing so will %1.").arg(effects[0]);
			break;
		case 2:
			message =
				tr("Doing so will %1 and %2.").arg(effects[0], effects[1]);
			break;
		case 3:
			message = tr("Doing so will %1, %2 and %3.")
						  .arg(effects[0], effects[1], effects[2]);
			break;
		case 4:
			message = tr("Doing so will %1, %2, %3 and %4.")
						  .arg(effects[0], effects[1], effects[2], effects[3]);
			break;
		default:
			message = tr("Doing so will %1.")
						  .arg(QLocale().createSeparatedList(effects));
			break;
		}
		QWidget *parent = getStartDialogOrThis();
		QMessageBox *box = utils::makeQuestion(
			parent, title,
			QStringLiteral("<p>%1 %2</p><p>%3</p>")
				.arg(
					action.toHtmlEscaped(), message.toHtmlEscaped(),
					tr("Are you sure you want to continue?").toHtmlEscaped()));
		box->button(QMessageBox::Yes)->setText(tr("Yes, continue"));
		box->button(QMessageBox::No)->setText(tr("No, cancel"));
		connect(box, &QMessageBox::accepted, parent, std::bind(block, true));
		connect(box, &QMessageBox::rejected, parent, std::bind(block, false));
		utils::showMessageBox(box);
	} else {
		block(true);
	}
#else
	Q_UNUSED(title);
	Q_UNUSED(action);
	block(true);
#endif
}

void MainWindow::prepareWindowReplacement()
{
#ifndef __EMSCRIPTEN__
	if(windowState().testFlag(Qt::WindowFullScreen)) {
		toggleFullscreen();
	}
#endif
	saveWindowState();
	saveSplitterState();
	dpAppConfig()->trySubmit();
	DRAWPILE_FS_PERSIST();
}

void MainWindow::createNewWindow(const std::function<void(MainWindow *)> &block)
{
	// Create the new window at top-level in the event loop, otherwise we can
	// end up deleting ourselves from under us.
	QTimer::singleShot(0, this, [this, block] {
		MainWindow *win = new MainWindow(false);
		emit windowReplacementFailed(win);
		block(win);
	});
}

void MainWindow::loadBlankDocument(const QSize &size, const QColor &background)
{
	bool autoRecord = dpAppConfig()->getAutoRecordHost();
	m_doc->loadBlank(
		size, background,
		QApplication::translate("docks::LayerList", "Layer") +
			QStringLiteral(" 1"),
		QCoreApplication::translate("widgets::TimelineWidget", "Track") +
			QStringLiteral(" 1"),
		autoRecord);
}

void MainWindow::addRecentFile(const QString &file, int source)
{
	if(!file.isEmpty()) {
#ifndef __EMSCRIPTEN__
		utils::Recents &recents = dpApp().recents();
		recents.addFile(file);
#endif

		canvas::CanvasModel *canvas = m_doc->canvas();
		if(canvas && canvas->isProjectRecording()) {
			using Source = utils::Recents::Source;

			QString metadataName;
			switch(Source(source)) {
			case Source::Unknown:
			case Source::Open:
				// Not relevant.
				break;
			case Source::Save:
			case Source::SaveAs:
			case Source::SavePreResetImageAs:
			case Source::Download:
				metadataName = QStringLiteral("last_save");
				break;
			case Source::Export:
			case Source::ExportSelection:
			case Source::DownloadSelection:
				metadataName = QStringLiteral("last_export");
				break;
			}

			if(!metadataName.isEmpty()) {
				canvas->setProjectRecordingMetadataString(metadataName, file);
			}
		}
	}
}

/**
 * Set window title according to currently open file and session
 */
void MainWindow::updateTitle()
{
	QString name;
	if(m_doc->haveCurrentPath()) {
		name = io::PathInfo(m_doc->currentPath()).basenameWithoutExtension();
	} else {
		name = tr("Untitled");
	}

	if(m_doc->sessionTitle().isEmpty()) {
		setWindowTitle(QStringLiteral("%1[*]").arg(name));
	} else {
		setWindowTitle(
			QStringLiteral("%1[*] - %2").arg(name, m_doc->sessionTitle()));
	}

#ifdef Q_OS_MACOS
	MacMenu::instance()->updateWindow(this);
#endif
}

void MainWindow::setDrawingToolsEnabled(bool enable)
{
	bool actuallyEnabled = enable && m_doc->canvas();
	m_drawingtools->setEnabled(actuallyEnabled);
	m_deselecttools->setEnabled(actuallyEnabled);
	if(m_freehandButton) {
		m_freehandButton->setEnabled(actuallyEnabled);
	}
}

void MainWindow::aboutToShowMenu()
{
	canvas::CanvasModel *canvas = m_doc->canvas();
	canvas::AclState *aclState = canvas ? canvas->aclState() : nullptr;
	m_canvasbgtools->setEnabled(
		aclState && aclState->canUseFeature(DP_FEATURE_BACKGROUND));
	m_putimagetools->setEnabled(
		aclState && aclState->canUseFeature(DP_FEATURE_PUT_IMAGE));
	m_resizetools->setEnabled(
		aclState && aclState->canUseFeature(DP_FEATURE_RESIZE));
	m_undotools->setEnabled(
		aclState && aclState->canUseFeature(DP_FEATURE_UNDO));
}

void MainWindow::aboutToHideMenu()
{
	m_canvasbgtools->setEnabled(true);
	m_putimagetools->setEnabled(true);
	m_resizetools->setEnabled(true);
	m_undotools->setEnabled(true);
}

#if !defined(Q_OS_ANDROID) && !defined(__EMSCRIPTEN__)
void MainWindow::updateExportPath(const QString &path)
{
	QAction *action = getAction(QStringLiteral("exportdocumentagain"));
	if(path.isEmpty()) {
		action->setText(tr("Export Again"));
		action->setEnabled(false);
	} else {
		action->setText(
			tr("Export Again to %1").arg(io::PathInfo(path).basename()));
		action->setEnabled(!path.isEmpty() && !m_doc->isSaveInProgress());
	}
}
#endif
// clang-format off

/**
 * Load customized shortcuts
 */
void MainWindow::loadShortcuts(const QVariantMap &cfg)
{
	disconnect(m_textCopyConnection);
	const QKeySequence standardCopyShortcut { QKeySequence::Copy };

	for(auto *a : findChildren<QAction*>()) {
		const QString &name = a->objectName();
		if(!name.isEmpty() &&
		   !brushes::BrushPresetModel::looksLikeBrushShortcutObjectName(name)) {
			if(cfg.contains(name)) {
				const auto v = cfg.value(name);
				QList<QKeySequence> shortcuts;

				if(v.canConvert<QKeySequence>()) {
					QKeySequence shortcut = v.value<QKeySequence>();
					if(!shortcuts.contains(shortcut)) {
						shortcuts.append(shortcut);
					}
				} else {
					const auto list = v.toList();
					for(const auto &vv : list) {
						if(vv.canConvert<QKeySequence>()) {
							QKeySequence shortcut = vv.value<QKeySequence>();
							if(!shortcuts.contains(shortcut)) {
								shortcuts.append(shortcut);
							}
						}
					}
				}
				a->setShortcuts(shortcuts);

			} else {
				a->setShortcuts(CustomShortcutModel::getDefaultShortcuts(name));
			}

			if(a->shortcut() == standardCopyShortcut) {
				m_textCopyConnection = connect(a, &QAction::triggered, this, &MainWindow::copyText);
			}

			// If an action has a shortcut, show it in the tooltip
			a->setToolTip(
				a->shortcut().isEmpty()
					? QString()
					: utils::makeActionShortcutText(a->text(), a->shortcut()));

			a->setAutoRepeat(a->property("shortcutAutoRepeats").toBool());
		}
	}

	// Update enabled status of certain actions
	QAction *uncensorAction = getAction("layerviewuncensor");
	const bool canUncensor = !parentalcontrols::isLayerUncensoringBlocked();
	uncensorAction->setEnabled(canUncensor);
	if(!canUncensor) {
		uncensorAction->setChecked(false);
		updateLayerViewMode();
	}

	for(dialogs::StartDialog *dlg : findChildren<dialogs::StartDialog *>(QString{}, Qt::FindDirectChildrenOnly)) {
		setStartDialogActions(dlg);
	}

	for(dialogs::Flipbook *fp : findChildren<dialogs::Flipbook *>(QString{}, Qt::FindDirectChildrenOnly)) {
		fp->setRefreshShortcuts(getAction("showflipbook")->shortcuts());
	}

	updateFreehandToolButton(
		int(m_dockToolSettings->brushSettings()->getBrushMode()));
}

// clang-format on
void MainWindow::setBrushSlotCount(int count)
{
	tools::BrushSettings *brushSettings = m_dockToolSettings->brushSettings();
	brushSettings->setBrushSlotCount(count);
	int brushSlotCount = brushSettings->brushSlotCount();

	QVector<QPair<QString, bool>> nameDisabledPairs;
	nameDisabledPairs.reserve(19);

	for(int i = 0; i < 10; ++i) {
		QString name = QStringLiteral("quicktoolslot-%1").arg(i);
		bool enabled = i <= brushSlotCount;
		nameDisabledPairs.append({name, !enabled});

		QAction *q = findChild<QAction *>(name);
		if(q) {
			if(enabled) {
				addAction(q);
			} else {
				removeAction(q);
			}
		} else {
			qWarning("Tool slot action %d not found", i);
		}
	}

	for(int i = 0; i < 9; ++i) {
		QString name = QStringLiteral("swapslot%1").arg(i);
		bool enabled = i < brushSlotCount;
		nameDisabledPairs.append({name, !enabled});

		QAction *s = findChild<QAction *>(name);
		if(s) {
			if(enabled) {
				addAction(s);
			} else {
				removeAction(s);
			}
		} else {
			qWarning("Swap slot action %d not found", i);
		}
	}

	CustomShortcutModel::changeDisabledActionNames(nameDisabledPairs);
	emit dpApp().shortcutsChanged();
}

void MainWindow::setNormalLayerViewMode()
{
	if(!m_layerViewNormal->isChecked()) {
		m_layerViewNormal->trigger();
	}
}

void MainWindow::autoSetFrameViewMode()
{
	if(!m_layerViewCurrentFrame->isChecked() &&
	   m_dockTimeline->isActuallyVisible()) {
		m_layerViewCurrentFrame->trigger();
		m_canvasView->showPopupNotice(
			tr("Switched to frame view mode.\n"
			   "You can exit it via the View menu or the timeline."));
	}
}


void MainWindow::toggleLayerViewMode()
{
	if(!m_doc->canvas())
		return;
	// If any of the special view modes is triggered again, we want to toggle
	// back to the normal view mode. This allows the user to e.g. switch between
	// single layer and normal mode by mashing the same shortcut. Otherwise
	// pressing the shortcut again would have no useful effect anyway.
	QAction *actions[] = {
		m_layerViewCurrentLayer,
		m_layerViewCurrentGroup,
		m_layerViewCurrentFrame,
	};
	for(QAction *action : actions) {
		if(action->isChecked() && m_lastLayerViewMode == action) {
			m_layerViewNormal->setChecked(true);
			break;
		}
	}
	updateLayerViewMode();
}

void MainWindow::updateLayerViewMode()
{
	if(m_doc->canvas()) {
		bool censor = !getAction("layerviewuncensor")->isChecked();

		DP_ViewMode mode;
		QAction *action;
		if((action = m_layerViewCurrentLayer)->isChecked()) {
			mode = DP_VIEW_MODE_LAYER;
		} else if((action = m_layerViewCurrentGroup)->isChecked()) {
			mode = DP_VIEW_MODE_GROUP;
		} else if((action = m_layerViewCurrentFrame)->isChecked()) {
			mode = DP_VIEW_MODE_FRAME;
		} else {
			action = m_layerViewNormal;
			mode = DP_VIEW_MODE_NORMAL;
		}
		m_lastLayerViewMode = action;

		m_doc->canvas()->paintEngine()->setViewMode(mode, censor);
		triggerUpdateLockState();
	}
}

void MainWindow::restoreViewMode(int viewMode, bool revealCensored)
{
	if(m_doc->canvas()) {
		getAction("layerviewuncensor")->setChecked(revealCensored);
		switch(viewMode) {
		case int(DP_VIEW_MODE_NORMAL):
			m_layerViewNormal->setChecked(true);
			break;
		case int(DP_VIEW_MODE_LAYER):
			m_layerViewCurrentLayer->setChecked(true);
			break;
		case int(DP_VIEW_MODE_GROUP):
			m_layerViewCurrentGroup->setChecked(true);
			break;
		case int(DP_VIEW_MODE_FRAME):
			m_layerViewCurrentFrame->setChecked(true);
			break;
		default:
			qWarning("Can't restore unknown view mode %d", viewMode);
			break;
		}
		updateLayerViewMode();
	}
}
// clang-format off

/**
 * Read and apply mainwindow related settings.
 */
void MainWindow::readSettings(bool windowpos)
{
	config::Config *cfg = dpAppConfig();

	auto setEraserAction = [=](int action) {
#if defined(__EMSCRIPTEN__) || defined(Q_OS_ANDROID)
		m_canvasView->setEnableEraserOverride(
			action == int(tools::EraserAction::Override));
#else
		if(action == int(tools::EraserAction::Switch)) {
			connect(
				&dpApp(), &DrawpileApp::eraserNear, m_dockToolSettings,
				&docks::ToolSettings::switchToEraserSlot, Qt::UniqueConnection);
		} else {
			disconnect(
				&dpApp(), &DrawpileApp::eraserNear, m_dockToolSettings,
				&docks::ToolSettings::switchToEraserSlot);
		}
		if(action == int(tools::EraserAction::Override)) {
			connect(
				&dpApp(), &DrawpileApp::eraserNear, m_dockToolSettings,
				&docks::ToolSettings::switchToEraserMode, Qt::UniqueConnection);
		} else {
			disconnect(
				&dpApp(), &DrawpileApp::eraserNear, m_dockToolSettings,
				&docks::ToolSettings::switchToEraserMode);
		}
#endif
	};
	CFG_BIND_SET_FN(cfg, TabletEraserAction, this, setEraserAction);

	// clang-format on
	tools::BrushSettings *brushSettings = m_dockToolSettings->brushSettings();
	CFG_BIND_SET(
		cfg, ShareBrushSlotColor, brushSettings,
		tools::BrushSettings::setShareBrushSlotColor);
	CFG_BIND_SET(
		cfg, BrushPresetsAttach, brushSettings,
		tools::BrushSettings::setBrushPresetsAttach);

	// Restore previously used window size and position
	resize(cfg->getLastWindowSize());
	if(windowpos) {
		utils::moveIfOnScreen(this, cfg->getLastWindowPosition());
	}

	// Show self
	utils::showWindow(this, cfg->getLastWindowMaximized(), true);

	// The following state restoration requires the window to be resized, but Qt
	// does that lazily on the next event loop iteration. So we forcefully flush
	// the event loop here to actually get the window resized before continuing.
	dpApp().processEvents();

	if(m_smallScreenMode) {
		initSmallScreenState();
	} else {
		restoreSettings(cfg);
	}

	connect(m_splitter, &QSplitter::splitterMoved, this, [=] {
		m_saveSplitterDebounce.start();
	});

	// Restore remembered actions
	m_actionsConfig = cfg->getLastWindowActions();
	for(QAction *act : actions()) {
		if(act->isCheckable() && act->property("remembered").toBool()) {
			act->setChecked(m_actionsConfig.value(
				act->objectName(), act->property("defaultValue").toBool()));
			connect(
				act, &QAction::toggled, this, [this, act, cfg](bool checked) {
					m_actionsConfig[act->objectName()] = checked;
					cfg->setLastWindowActions(m_actionsConfig);
				});
		}
	}

	if(m_smallScreenMode) {
		setFreezeDocks(true);
		setDockOptions(dockOptions() | QMainWindow::VerticalTabs);
	}

	// Customize shortcuts
	CFG_BIND_SET(cfg, Shortcuts, this, MainWindow::loadShortcuts);
	CFG_BIND_SET(cfg, BrushSlotCount, this, MainWindow::setBrushSlotCount);

#ifndef __EMSCRIPTEN__
	// Restore recent files
	if(!m_singleSession) {
		dpApp().recents().bindFileMenu(m_recentMenu);
	}
#endif

	connect(
		&m_saveWindowDebounce, &QTimer::timeout, this,
		&MainWindow::saveWindowState);
	connect(
		&m_saveSplitterDebounce, &QTimer::timeout, this,
		&MainWindow::saveSplitterState);
#ifdef SINGLE_MAIN_WINDOW
	connect(
		&m_refitWindowDebounce, &QTimer::timeout, this,
		&MainWindow::refitWindow);
#endif

	// QMainWindow produces no event when there is a change that would cause the
	// serialised state to be different, so we will just have to make some
	// guesses listening for relevant changes in the docked widgets.
	for(QWidget *w :
		findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly)) {
		if(w->inherits("QDockWidget") || w->inherits("QToolBar")) {
			w->installEventFilter(this);
		}
	}

	refitWindow();
	startRefitWindowDebounce();
}

void MainWindow::restoreSettings(config::Config *cfg)
{
	{
		const QByteArray lastWindowState = cfg->getLastWindowState();
		QScopedValueRollback<bool> rollback(m_restoringDockState, true);
		if(!lastWindowState.isEmpty()) {
			deactivateAllDocks();
			restoreState(lastWindowState);
		} else {
			initDefaultDocks();
		}
	}

	const QByteArray lastWindowViewState = cfg->getLastWindowViewState();
	if(!lastWindowViewState.isEmpty()) {
		m_splitter->restoreState(lastWindowViewState);
		m_splitter->setHandleWidth(m_splitterOriginalHandleWidth);
	}

	const QVariantMap docksConfig = cfg->getLastWindowDocks();
	for(docks::DockBase *dw : findChildren<docks::DockBase *>(
			QString(), Qt::FindDirectChildrenOnly)) {
		if(!dw->objectName().isEmpty()) {
			const QVariantMap dock =
				docksConfig.value(dw->objectName()).value<QVariantMap>();
			if(dock.value(QStringLiteral("undockable"), false).toBool()) {
				dw->setFloating(true);
				dw->setAllowedAreas(Qt::NoDockWidgetArea);
			}
			if(dock.value(QStringLiteral("titlebar"), false).toBool()) {
				dw->setDragSpaceEnabled(true);
			}
		}
	}
}

void MainWindow::initSmallScreenState()
{
	initDefaultDocks();
	for(QDockWidget *dw :
		findChildren<QDockWidget *>(QString(), Qt::FindDirectChildrenOnly)) {
		dw->hide();
	}
	m_splitter->setHandleWidth(0);
	m_chatbox->hide();
	m_toolBarDraw->show();
}

void MainWindow::initDefaultDocks()
{
	// More event loop flushing to get Qt to *actually* apply these sizes. It
	// gets horribly confused by hidden docks and the event loop must be woken
	// up numerous times to actually apply the sizes. This arrangement works,
	// I'd recommend not messing with it unless there's actually an issue.
	setDefaultDockSizes();
	dpApp().processEvents();
	m_dockTimeline->hide();
	m_dockOnionSkins->hide();
	dpApp().processEvents();
	setDefaultDockSizes();
	dpApp().processEvents();
}

void MainWindow::setDefaultDockSizes()
{
	int leftWidth = 320, leftHeight = 220;
	int rightWidth = 260, rightHeight = 220;
	int topHeight = 300;
	resizeDocks(
		{m_dockToolSettings, m_dockBrushPalette, m_dockColorSpinner,
		 m_dockColorSliders, m_dockColorPalette, m_dockColorCircle,
		 m_dockReference, m_dockLayers},
		{leftWidth, leftWidth, rightWidth, rightWidth, rightWidth, rightWidth,
		 rightWidth, rightWidth},
		Qt::Horizontal);
	resizeDocks(
		{m_dockToolSettings, m_dockColorSpinner, m_dockColorSliders,
		 m_dockColorPalette, m_dockColorCircle, m_dockReference, m_dockTimeline,
		 m_dockOnionSkins},
		{leftHeight, rightHeight, rightHeight, rightHeight, rightHeight,
		 rightHeight, topHeight, topHeight},
		Qt::Vertical);
}
// clang-format off

bool MainWindow::eventFilter(QObject *object, QEvent *event)
{
	switch (event->type()) {
	// This is a guessed list of events that might cause the QMainWindow state
	// to change, and it seems to work OK but may be wrong or excessive
	case QEvent::Show:
	case QEvent::Hide:
	case QEvent::Move:
	case QEvent::Resize:
	case QEvent::Close:
		m_saveWindowDebounce.start();
		startIntendedDockStateDebounce();
		startRefitWindowDebounce();
		break;
	case QEvent::Shortcut: {
		QShortcutEvent *shortcutEvent = static_cast<QShortcutEvent *>(event);
		if(shortcutEvent->isAmbiguous()) {
			handleAmbiguousShortcut(shortcutEvent);
			return true;
		}
		break;
	}
	default: {}
	}
	return QMainWindow::eventFilter(object, event);
}

// clang-format on
void MainWindow::handleAmbiguousShortcut(QShortcutEvent *shortcutEvent)
{
	const QKeySequence &keySequence = shortcutEvent->key();
	QVector<QAction *> actions;
	QStringList matchingShortcuts;

	{
		CustomShortcutModel shortcutsModel;
		shortcutsModel.loadShortcuts(dpAppConfig()->getShortcuts());
		for(const CustomShortcut &shortcut :
			shortcutsModel.getShortcutsMatching(keySequence)) {

			QAction *action =
				findChild<QAction *>(shortcut.name, Qt::FindDirectChildrenOnly);
			if(action) {
				actions.append(action);
			}

			matchingShortcuts.append(
				QString("<li>%1</li>").arg(shortcut.title.toHtmlEscaped()));
		}
	}

	dpApp().brushPresets()->presetModel()->getShortcutActions(
		[&](const QString &name, const QString &text,
			const QKeySequence &shortcut) {
			if(shortcut == keySequence) {
				QAction *action = searchAction(name);
				if(action) {
					actions.append(action);
					matchingShortcuts.append(
						QString("<li>%1</li>").arg(text.toHtmlEscaped()));
				}
			}
		});

	// Shortcuts may conflict with stuff like the main window menu bar. We can
	// resolve those pseudo.conflicts in the favor of our custom shortcuts.
	if(actions.size() == 1) {
		actions.first()->trigger();
		return;
	}

	matchingShortcuts.sort(Qt::CaseInsensitive);

	QString message =
		tr("<p>The shortcut '%1' is ambiguous, it matches:</p><ul>%2</ul>")
			.arg(keySequence.toString(QKeySequence::NativeText))
			.arg(matchingShortcuts.join(QString()));

	QMessageBox *box = utils::makeMessage(
		this, tr("Ambiguous Shortcut"), message, QString(),
		QMessageBox::Warning, QMessageBox::Close);

	QPushButton *fixButton = box->addButton(tr("Fix"), QMessageBox::ActionRole);

	connect(box, &QMessageBox::finished, box, [this, box, fixButton] {
		if(box->clickedButton() == fixButton) {
			showSettings()->initiateFixShortcutConflicts();
		}
	});
	utils::showMessageBox(box);
}

void MainWindow::stopProjectRecording()
{
	toggleProjectRecording(false);
}

void MainWindow::toggleProjectRecording(bool enabled)
{
	canvas::CanvasModel *canvas = m_doc->canvas();
	if(canvas && canvas->isProjectRecording() != enabled) {
		if(enabled) {
			int sourceType;
			if(m_doc->client()->isConnected()) {
				sourceType = DP_PROJECT_SOURCE_SESSION;
			} else if(m_doc->haveCurrentPath()) {
				sourceType = DP_PROJECT_SOURCE_FILE;
			} else {
				sourceType = DP_PROJECT_SOURCE_BLANK;
			}
			canvas->startProjectRecording(dpAppConfig(), sourceType);
		} else {
			QMessageBox *box = utils::makeQuestion(
				this, tr("Disable Autorecovery"),
				tr("Are you sure you want to disable autorecovery for this "
				   "session?"),
				tr("Unsaved data will be discarded and can't be recovered. You "
				   "will not be able to create a timelapse."));
			//: "Yes" button in the "do you want to turn off autosaving" dialog.
			box->button(QMessageBox::Yes)->setText(tr("Yes, disable"));
			//: "No" button in the "do you want to turn off autosaving" dialog.
			box->button(QMessageBox::No)->setText(tr("No, keep enabled"));
			connect(box, &QMessageBox::accepted, this, [this] {
				canvas::CanvasModel *currentCanvas = m_doc->canvas();
				if(currentCanvas) {
					currentCanvas->discardProjectRecording();
				}
			});
			connect(box, &QMessageBox::rejected, this, [this] {
				canvas::CanvasModel *currentCanvas = m_doc->canvas();
				bool isProjectRecording =
					currentCanvas && currentCanvas->isProjectRecording();
				getAction("autorecord")->setChecked(isProjectRecording);
			});
			utils::showMessageBox(box);
		}
	}
}

void MainWindow::requestProjectSnapshot()
{
	canvas::CanvasModel *canvas = m_doc->canvas();
	if(canvas && canvas->isProjectRecording()) {
		canvas->paintEngine()->enqueueProjectSnapshotRequest();
	}
}

void MainWindow::onProjectRecordingStarted()
{
	getAction("autorecord")->setChecked(true);
	updateProjectActions();
}

void MainWindow::onProjectRecordingStopped(bool notify)
{
	getAction("autorecord")->setChecked(false);
	updateProjectActions();
	m_canvasView->hideProjectSizeLimitWarning();
	if(notify) {
		m_canvasView->showPopupNotice(tr("Autorecovery deactivated"));
	}
}

void MainWindow::setProjectRecordingSizeLimitInBytes(size_t sizeLimitInBytes)
{
	m_canvasView->hideProjectSizeLimitWarning();
	canvas::CanvasModel *canvas = m_doc->canvas();
	if(canvas && canvas->isProjectRecording()) {
		canvas->setProjectRecordingSizeLimitInBytes(sizeLimitInBytes);
	}
}

void MainWindow::showProjectRecordingSizeLimitWarning(
	size_t sizeInBytes, size_t sizeLimitInBytes)
{
	int percent =
		qFloor(double(sizeInBytes) / double(sizeLimitInBytes) * 100.0);
	m_canvasView->showProjectSizeLimitWarning(
		tr("The autorecovery file has exceeded %1% of the %2 size limit. "
		   "Autorecovery will be disabled if the limit is reached.")
			.arg(
				QString::number(percent),
				strings::formatFileSize(qint64(sizeLimitInBytes))));
}

void MainWindow::showProjectRecordingError(const QString &message)
{
	QString objectName = QStringLiteral("projectrecordingerrormessagebox");
	if(!findChild<QMessageBox *>(objectName, Qt::FindDirectChildrenOnly)) {
		QMessageBox *box = utils::showWarning(
			this, tr("Autorecovery Error"),
			tr("Autorecovery error: %1").arg(message),
			tr("Autorecovery will be disabled for the current session. The "
			   "file will be left available for recovery. If you continue, you "
			   "will not be able to create a timelapse."));
		box->setObjectName(objectName);
		connect(box, &QMessageBox::finished, this, [this] {
			canvas::CanvasModel *canvas = m_doc->canvas();
			if(canvas) {
				canvas->unblockProjectRecordingErrors();
			}
		});
	}
}

void MainWindow::updateProjectActions()
{
#if defined(DRAWPILE_PROJECT_DIALOG) || defined(DRAWPILE_TIMELAPSE_DIALOG)
	bool isProjectRecording = m_doc->isProjectRecording();
	bool enabled = !m_doc->isSaveInProgress() &&
				   (!m_doc->projectPath().isEmpty() || isProjectRecording);
#endif
#ifdef DRAWPILE_PROJECT_DIALOG
	getAction(QStringLiteral("projectoverview"))->setEnabled(enabled);
#endif
#ifdef DRAWPILE_TIMELAPSE_DIALOG
	getAction(QStringLiteral("maketimelapse"))->setEnabled(enabled);
#endif
}

#ifdef DRAWPILE_PROJECT_DIALOG
void MainWindow::requestProjectOverview()
{
	QString objectName = QStringLiteral("projectdialog");
	dialogs::ProjectDialog *dlg = findChild<dialogs::ProjectDialog *>(
		objectName, Qt::FindDirectChildrenOnly);
	if(dlg) {
		dlg->activateWindow();
		dlg->raise();
	} else {
		dlg = new dialogs::ProjectDialog(this);
		dlg->setAttribute(Qt::WA_DeleteOnClose);
		dlg->setObjectName(objectName);

		m_doc->saveToTemporaryProjectFile(
			[this, dlgPtr = QPointer<dialogs::ProjectDialog>(dlg)](
				const QString &tempPath, const QString &errorMessage) {
				bool haveTempPath = !tempPath.isEmpty();
				if(dlgPtr) {
					if(haveTempPath) {
						dlgPtr->setTempPath(tempPath);
					} else {
						dlgPtr->close();
						utils::showWarning(
							this, tr("Save Failed"),
							tr("Error preparing project overview file."),
							errorMessage.isEmpty() ? tr("Unknown error.")
												   : errorMessage);
					}
				} else if(haveTempPath) {
					QFile::remove(tempPath);
				}
			});

		utils::showWindow(dlg);
	}
}
#endif

#ifdef DRAWPILE_TIMELAPSE_DIALOG
void MainWindow::requestTimelapseDialog()
{
	QString objectName = QStringLiteral("timelapsedialog");
	dialogs::TimelapseDialog *dlg = findChild<dialogs::TimelapseDialog *>(
		objectName, Qt::FindDirectChildrenOnly);
	if(dlg) {
		dlg->activateWindow();
		dlg->raise();
	} else {
		canvas::CanvasModel *canvas = m_doc->canvas();
		if(canvas) {
			canvas::PaintEngine *paintEngine = canvas->paintEngine();

			QRect crop;
			if(const canvas::TransformModel *transform = canvas->transform();
			   transform->isActive()) {
				crop = transform->dstQuad().boundingRect().toAlignedRect();
			} else if(canvas->hasCrop()) {
				crop = canvas->cropArea();
			} else if(
				canvas::SelectionModel *sel = canvas->selection();
				sel->isValid()) {
				crop = sel->bounds();
			}

			dlg = new dialogs::TimelapseDialog(
				paintEngine, crop, m_layerViewCurrentFrame->isChecked(),
				m_flipbookState.speedPercent, m_flipbookState.loopStart - 1,
				m_flipbookState.loopEnd - 1, this);
			dlg->setAttribute(Qt::WA_DeleteOnClose);
			dlg->setObjectName(objectName);

			m_doc->saveToTemporaryProjectFile(
				[this, dlgPtr = QPointer<dialogs::TimelapseDialog>(dlg)](
					const QString &tempPath, const QString &errorMessage) {
					bool haveTempPath = !tempPath.isEmpty();
					if(dlgPtr) {
						if(haveTempPath) {
							dlgPtr->setTempPath(tempPath);
						} else {
							dlgPtr->close();
							utils::showWarning(
								this, tr("Save Failed"),
								tr("Error preparing timelapse file."),
								errorMessage.isEmpty() ? tr("Unknown error.")
													   : errorMessage);
						}
					} else if(haveTempPath) {
						QFile::remove(tempPath);
					}
				});

			utils::showWindow(dlg);
		}
	}
}
#endif

#ifdef DRAWPILE_REPAIR_DIALOG
void MainWindow::repairProject()
{
	QString path = FileWrangler(getStartDialogOrThis()).getRepairOpenPath();
	if(!path.isEmpty()) {
		repairProjectPath(path);
	}
}

void MainWindow::repairProjectPath(const QString &path)
{
	dialogs::ProjectRepairDialog *dlg =
		new dialogs::ProjectRepairDialog(path, getStartDialogOrThis());
	dlg->setAttribute(Qt::WA_DeleteOnClose);
	connect(
		dlg, &dialogs::ProjectRepairDialog::openRequested, this,
		[this](const QString &pathToOpen) {
			openPath(pathToOpen);
		});
	dlg->show();
}
#endif

void MainWindow::showSelectionMaskColorPicker()
{
	QString objectName = QStringLiteral("selectionmaskcolordialog");
	color_widgets::ColorDialog *dlg = findChild<color_widgets::ColorDialog *>(
		objectName, Qt::FindDirectChildrenOnly);
	if(dlg) {
		dlg->activateWindow();
		dlg->raise();
	} else {
		config::Config *cfg = dpAppConfig();
		dlg = dialogs::newDeleteOnCloseColorDialog(
			cfg->getSelectionColor(), this);
		dlg->setPreviewDisplayMode(color_widgets::ColorPreview::SplitColor);
		dlg->setAlphaEnabled(false);
		dlg->setObjectName(objectName);

		color_widgets::ColorPreview *preview =
			dlg->findChild<color_widgets::ColorPreview *>(
				nullptr, Qt::FindChildrenRecursively);
		if(preview) {
			preview->setComparisonColor(
				config::Config::defaultSelectionColor());
		}

		connect(
			dlg, &color_widgets::ColorDialog::colorSelected, this,
			[cfg](const QColor &color) {
				cfg->setSelectionColor(color);
			});
		utils::showWindow(dlg, shouldShowDialogMaximized());
	}
}

void MainWindow::showInputSettingsDialogStabilizerPage()
{
	showInputSettingsDialog()->showStabilizerPage();
}

dialogs::InputSettingsDialog *MainWindow::showInputSettingsDialog()
{
	QString objectName = QStringLiteral("inputsettingsdialog");
	dialogs::InputSettingsDialog *dlg =
		findChild<dialogs::InputSettingsDialog *>(
			objectName, Qt::FindDirectChildrenOnly);
	if(dlg) {
		dlg->activateWindow();
		dlg->raise();
	} else {
		dlg = new dialogs::InputSettingsDialog(this);
		dlg->setAttribute(Qt::WA_DeleteOnClose);
		tools::BrushSettings *bs = m_dockToolSettings->brushSettings();
		dlg->setStabilizerFinishStrokes(bs->isStabilizerFinishStrokes());
		connect(
			dlg, &dialogs::InputSettingsDialog::stabilizerFinishStrokesChanged,
			bs, &tools::BrushSettings::setStabilizerFinishStrokes);
		connect(
			bs, &tools::BrushSettings::stabilizerFinishStrokesChanged, dlg,
			&dialogs::InputSettingsDialog::setStabilizerFinishStrokes);
		utils::showWindow(dlg, shouldShowDialogMaximized());
	}
	return dlg;
}

void MainWindow::saveSplitterState()
{
	if(!updatesEnabled()) {
		m_saveSplitterDebounce.start();
		return;
	}
	m_saveSplitterDebounce.stop();
	if(!m_smallScreenMode && !m_chatbox->isCollapsed() &&
	   !m_chatbox->isDetached()) {
		dpAppConfig()->setLastWindowViewState(m_splitter->saveState());
	}
}

void MainWindow::saveWindowState()
{
	if(!updatesEnabled()) {
		m_saveWindowDebounce.start();
		return;
	}
	m_saveWindowDebounce.stop();

	config::Config *cfg = dpAppConfig();
	cfg->setLastWindowPosition(normalGeometry().topLeft());
	cfg->setLastWindowSize(normalGeometry().size());
	if(!m_smallScreenMode) {
		cfg->setLastWindowMaximized(
			isMaximized() || windowState().testFlag(Qt::WindowFullScreen));
		cfg->setLastWindowState(
			m_hiddenDockState.isEmpty() ? saveState() : m_hiddenDockState);

		// TODO: This should be separate from window state and happen only when
		// dock states change
		QVariantMap docksConfig;
		for(const docks::DockBase *dw : findChildren<const docks::DockBase *>(
				QString(), Qt::FindDirectChildrenOnly)) {
			if(!dw->objectName().isEmpty()) {
				docksConfig[dw->objectName()] = QVariantMap{
					{QStringLiteral("undockable"),
					 dw->isFloating() &&
						 dw->allowedAreas() == Qt::NoDockWidgetArea},
					{QStringLiteral("titlebar"), dw->dragSpaceEnabled()},
				};
			}
		}
		cfg->setLastWindowDocks(docksConfig);
	}

	m_dockToolSettings->saveSettings();
}
// clang-format off

void MainWindow::requestUserInfo(int userId)
{
	net::Client *client = m_doc->client();
	QJsonObject info{{"type", "request_user_info"}};
	client->sendMessage(net::makeUserInfoMessage(
		client->myId(), userId, QJsonDocument{info}));
}

void MainWindow::sendUserInfo(int userId)
{
	// Android reports "linux" as the kernel type, which is not helpful.
#if defined(Q_OS_ANDROID)
	QString os = QSysInfo::productType();
#else
	QString os = QSysInfo::kernelType();
#endif
	QJsonObject info{
		{"type", "user_info"},
		{"app_version", QStringLiteral("%1 (%2)").arg(
			cmake_config::version(), QSysInfo::buildCpuArchitecture())},
		{"protocol_version", DP_PROTOCOL_VERSION},
		{"qt_version", QString::number(QT_VERSION_MAJOR)},
		{"os", os},
		{"tablet_input", tabletinput::current()},
		{"tablet_mode", m_canvasView->isTabletEnabled() ? "pressure" : "none"},
		{"touch_mode", m_canvasView->isTouchDrawEnabled() ? "draw"
			: m_canvasView->isTouchScrollEnabled() ? "scroll" : "none"},
		{"smoothing", m_doc->toolCtrl()->globalSmoothing()},
		{"pressure_curve", m_canvasView->pressureCurveAsString()},
	};
	net::Client *client = m_doc->client();
	client->sendMessage(net::makeUserInfoMessage(
		client->myId(), userId, QJsonDocument{info}));
}

// clang-format on
void MainWindow::requestCurrentBrush(int userId)
{
	m_brushRequestUserId = userId;
	m_brushRequestCorrelator = QUuid::createUuid().toString();
	m_brushRequestTime.start();
	QJsonObject info{
		{QStringLiteral("type"), QStringLiteral("request_current_brush")},
		{QStringLiteral("correlator"), m_brushRequestCorrelator},
	};
	net::Client *client = m_doc->client();
	client->sendMessage(
		net::makeUserInfoMessage(client->myId(), userId, QJsonDocument{info}));
}

void MainWindow::sendCurrentBrush(int userId, const QString &correlator)
{
	const brushes::ActiveBrush &brush =
		m_dockToolSettings->brushSettings()->currentBrush();
	QJsonObject info = {
		{QStringLiteral("type"), QStringLiteral("current_brush")},
		{QStringLiteral("correlator"), correlator},
	};
	if(brush.isConfidential()) {
		info.insert(QStringLiteral("confidential"), true);
	} else {
		info.insert(QStringLiteral("brush"), brush.toShareJson());
	}
	net::Client *client = m_doc->client();
	client->sendMessage(
		net::makeUserInfoMessage(client->myId(), userId, QJsonDocument{info}));
}

void MainWindow::receiveCurrentBrush(int userId, const QJsonObject &info)
{
	bool wasRequested = m_brushRequestUserId == userId &&
						m_brushRequestCorrelator ==
							info[QStringLiteral("correlator")].toString() &&
						m_brushRequestTime.isValid() &&
						!m_brushRequestTime.hasExpired(30000);
	if(wasRequested) {
		m_brushRequestUserId = -1;
		m_brushRequestCorrelator.clear();
		m_brushRequestTime.invalidate();
		QJsonValue v = info[QStringLiteral("brush")];
		if(v.isObject()) {
			canvas::User user;
			getUserById(userId, user);
			brushes::ActiveBrush brush =
				brushes::ActiveBrush::fromJson(v.toObject());

			brushes::BrushPresetModel *presetModel =
				dpApp().brushPresets()->presetModel();
			int presetId = presetModel->handleReceivedBrush(user.name, brush);

			tools::BrushSettings *bs = m_dockToolSettings->brushSettings();
			std::optional<brushes::Preset> preset;
			if(presetId > 0) {
				preset = presetModel->searchPresetBrushData(presetId);
			}

			if(preset.has_value()) {
				bs->setCurrentBrushPreset(preset.value());
			} else {
				bs->setCurrentBrushDetached(brush);
			}

		} else if(info.value(QStringLiteral("confidential")).toBool()) {
			m_chatbox->receiveSystemMessage(
				tr("The requested brush does not allow others to use it."));
		}
	}
}

bool MainWindow::getUserById(int userId, canvas::User &outUser)
{
	canvas::CanvasModel *canvas = m_doc->canvas();
	if(canvas) {
		std::optional<canvas::User> u =
			canvas->userlist()->getOptionalUserById(userId);
		if(u.has_value()) {
			outUser = u.value();
			return true;
		}
	}
	outUser = canvas::User{
		userId, tr("User #%1").arg(userId),
		{},		false,
		false,	false,
		false,	false,
		false,	false,
		false,	false,
		false,
	};
	return false;
}

void MainWindow::fillArea(const QColor &color, int blendMode, float opacity)
{
	switch(blendMode) {
	case DP_BLEND_MODE_ERASE:
	case DP_BLEND_MODE_LIGHT_TO_ALPHA:
	case DP_BLEND_MODE_DARK_TO_ALPHA:
		break;
	default:
		m_dockToolSettings->addLastUsedColor(color);
	}
	m_doc->fillArea(color, DP_BlendMode(blendMode), opacity);
}

void MainWindow::fillAreaWithBlendMode(int blendMode)
{
	fillArea(m_dockToolSettings->foregroundColor(), blendMode, 1.0f);
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
	QScopedValueRollback<bool> rollback(m_updatingDockState, true);
	QMainWindow::resizeEvent(event);
	if(!m_resizeReactionPending && !m_restoringDockState) {
		if(dpApp().isAndroidScalingDialogShown()) {
			reactToResize();
		} else {
			m_resizeReactionPending = true;
			emit resizeReactionRequested();
		}
	}
}

void MainWindow::reactToResize()
{
	m_resizeReactionPending = false;
	if(m_restoringDockState) {
		dpApp().takeAndroidScalingJustChanged();
	} else {
		QScopedValueRollback<bool> rollback(m_updatingDockState, true);
		updateInterfaceMode();
		restoreIntendedDockState();
		m_restoreIntendedDockStateDebounce.start();
	}
}

#if defined(Q_OS_ANDROID) && defined(KRITA_QT_SCREEN_DENSITY_ADJUSTMENT)
void MainWindow::handleAndroidScalingDialogShown()
{
	dialogs::SettingsDialog *settingsDlg =
		getStartDialogOrThis()->findChild<dialogs::SettingsDialog *>(
			QString(), Qt::FindDirectChildrenOnly);
	if(settingsDlg) {
		m_androidScalingSettingsDialog = true;
		settingsDlg->close();
	} else {
		m_androidScalingSettingsDialog = false;
	}

	dialogs::StartDialog *startDlg = findChild<dialogs::StartDialog *>(
		QStringLiteral("startdialog"), Qt::FindDirectChildrenOnly);
	if(startDlg) {
		m_androidScalingStartDialog = true;
		startDlg->close();
	} else {
		m_androidScalingStartDialog = false;
	}

	if(!m_hiddenDockState.isEmpty()) {
		setDocksHidden(false);
	}
	updateIntendedDockStateWith(true);
}

void MainWindow::handleAndroidScalingDialogDismissed()
{
	if(m_smallScreenMode) {
		sendNoneToggleAction();
	} else {
		m_restoreIntendedDockStateDebounce.start();
	}

	if(m_androidScalingStartDialog) {
		m_androidScalingStartDialog = false;
		showStartDialogOnPage(int(dialogs::StartDialog::Guess));
	}

	if(m_androidScalingSettingsDialog) {
		m_androidScalingSettingsDialog = false;
		dialogs::SettingsDialog *settingsDlg = showSettings();
		settingsDlg->activateUserInterfacePanel();
	}
}
#endif

void MainWindow::showSmallScreenModePreview()
{
	if(m_smallScreenMode && DrawpileApp::isAndroidScalingDialogShown() &&
	   !m_dockLayers->isVisible()) {
		sendToggleAction(int(HudAction::Type::ToggleLayer));
	}
}

void MainWindow::setToolBarConfig(const QVariantHash &cfg)
{
	delete m_freehandButton;
	m_freehandButton = nullptr;

	m_toolBarDraw->clear();

	dialogs::ToolBarConfigDialog::readConfig(
		cfg, QStringLiteral("draw"), m_drawingtools->actions(),
		[this](QAction *action, bool hidden) {
			if(!hidden) {
				if(action == m_freehandAction) {
					m_freehandButton = new QToolButton(this);
					m_freehandButton->setCheckable(true);
					m_freehandButton->setChecked(m_freehandAction->isChecked());
					updateFreehandToolButton(
						m_dockToolSettings->brushSettings()->getBrushMode());
					connect(
						m_freehandAction, &QAction::toggled, m_freehandButton,
						&QAbstractButton::setChecked);
					connect(
						m_freehandButton, &QAbstractButton::clicked, this,
						&MainWindow::handleFreehandToolButtonClicked);
					connect(
						m_dockToolSettings->brushSettings(),
						&tools::BrushSettings::brushModeChanged, this,
						&MainWindow::updateFreehandToolButton);
					m_toolBarDraw->addWidget(m_freehandButton);
				} else {
					m_toolBarDraw->addAction(action);
				}
			}
		});
}

void MainWindow::showToolBarConfigDialog()
{
	QString name = QStringLiteral("toolbarconfigdialog");
	dialogs::ToolBarConfigDialog *dlg =
		findChild<dialogs::ToolBarConfigDialog *>(
			name, Qt::FindDirectChildrenOnly);
	if(dlg) {
		dlg->activateWindow();
		dlg->raise();
	} else {
		config::Config *cfg = dpAppConfig();
		dlg = new dialogs::ToolBarConfigDialog(
			cfg->getToolBarConfig(), m_drawingtools->actions(), this);
		dlg->setAttribute(Qt::WA_DeleteOnClose);
		dlg->setObjectName(name);
		connect(dlg, &dialogs::ToolBarConfigDialog::accepted, this, [cfg, dlg] {
			QVariantHash toolBarConfig = cfg->getToolBarConfig();
			dlg->updateConfig(toolBarConfig);
			cfg->setToolBarConfig(toolBarConfig);
		});
		utils::showWindow(dlg);
	}
}
// clang-format off

/**
 * Confirm exit. A confirmation dialog is popped up if there are unsaved
 * changes or network connection is open.
 * @param event event info
 */
void MainWindow::closeEvent(QCloseEvent *event)
{
#ifdef __EMSCRIPTEN__
	event->ignore();
#else
	QApplication::restoreOverrideCursor();
	setEnabled(true);

	if(m_doc->isSaveInProgress()) {
		// Don't quit while save is in progress
		m_exitAction = SAVING;
		event->ignore();
		return;
	}

	if(canReplace() == false) {

		// First confirm disconnection
		if(m_doc->client()->isLoggedIn()) {
			QMessageBox box(
				QMessageBox::Information,
				tr("Exit Drawpile"),
				tr("You are still connected to a drawing session."),
				QMessageBox::NoButton, this);
			utils::disableNativeMessageBox(box);
#ifndef SINGLE_MAIN_WINDOW
			box.setWindowModality(Qt::WindowModal);
#endif

			const QPushButton *exitbtn = box.addButton(tr("Exit anyway"),
					QMessageBox::AcceptRole);
			box.addButton(tr("Cancel"),
					QMessageBox::RejectRole);

			box.exec();
			if(box.clickedButton() == exitbtn) {
				// Disconnect and wait a moment for things to settle so that
				// e.g. the builtin server gets a chance to shut down properly
				// and any pending drawing commands get executed.
				m_exitAction = DISCONNECTING;
				m_doc->client()->disconnectFromServer();
				setEnabled(false);
				QApplication::setOverrideCursor(Qt::WaitCursor);
			}
			event->ignore();
			return;
		}

		// Then confirm unsaved changes
		if(isWindowModified()) {
			QMessageBox box(QMessageBox::Question, tr("Exit Drawpile"),
					tr("There are unsaved changes. Save them before exiting?"),
					QMessageBox::NoButton, this);
			utils::disableNativeMessageBox(box);
			box.setInformativeText(makeContributionInfoText());
#ifndef SINGLE_MAIN_WINDOW
			box.setWindowModality(Qt::WindowModal);
#endif
			const QPushButton *savebtn = box.addButton(tr("Save"),
					QMessageBox::AcceptRole);
			box.addButton(tr("Discard"),
					QMessageBox::DestructiveRole);
			const QPushButton *cancelbtn = box.addButton(tr("Cancel"),
					QMessageBox::RejectRole);

			box.exec();
			bool cancel = false;
			// Save and exit, or cancel exit if couldn't save.
			if(box.clickedButton() == savebtn) {
				cancel = true;
				if(save()) {
					m_exitAction = SAVING;
				}
			}

			// Cancel exit
			if(box.clickedButton() == cancelbtn || cancel) {
				event->ignore();
				return;
			}
		}
	}

	exit();
#endif
}

// clang-format on
bool MainWindow::event(QEvent *event)
{
	switch(event->type()) {
	case QEvent::StatusTip:
		m_viewStatusBar->showMessage(
			static_cast<QStatusTipEvent *>(event)->tip());
		return true;
#ifdef Q_OS_ANDROID
	case QEvent::KeyPress:
		// When hitting the back key on Android, hide any open small screen mode
		// stuff in response before closing the window.
		if(m_smallScreenMode &&
		   static_cast<const QKeyEvent *>(event)->key() == Qt::Key_Back &&
		   (isAnyDockVisible() || m_chatbox->isVisible())) {
			QTimer::singleShot(0, this, &MainWindow::sendNoneToggleAction);
			event->accept();
			return true;
		}
		break;
#endif
	case QEvent::KeyRelease: {
		// Monitor key-up events to switch back from temporary tools/tool slots.
		// A short tap of the tool switch shortcut switches the tool permanently
		// as usual, but when holding it down, the tool is activated just
		// temporarily. The previous tool be switched back automatically when
		// the shortcut key is released. Note: for simplicity, we only support
		// tools with single key shortcuts.
		const QKeyEvent *e = static_cast<const QKeyEvent *>(event);
		if(m_temporaryToolSwitchMs >= 0 && !e->isAutoRepeat()) {
			if(m_toolChangeTime.elapsed() > m_temporaryToolSwitchMs) {
				if(m_tempToolSwitchShortcut->isShortcutSent() &&
				   e->modifiers() == Qt::NoModifier) {
					// Return from temporary tool change
					for(const QAction *act : m_drawingtools->actions()) {
						const QKeySequence &seq = act->shortcut();
						if(seq.count() == 1 &&
						   compat::keyPressed(*e) == seq[0]) {
							m_dockToolSettings->setPreviousTool();
							break;
						}
					}

					// Return from temporary tool slot change
					for(const QAction *act : m_brushSlots->actions()) {
						const QKeySequence &seq = act->shortcut();
						if(seq.count() == 1 &&
						   compat::keyPressed(*e) == seq[0]) {
							m_dockToolSettings->setPreviousTool();
							break;
						}
					}
				}
			}
			m_tempToolSwitchShortcut->reset();
		}
		break;
	}
	case QEvent::ShortcutOverride: {
		// QLineEdit doesn't seem to override the Return key shortcut,
		// so we have to do it ourself.
		const QKeyEvent *e = static_cast<QKeyEvent *>(event);
		if(e->key() == Qt::Key_Return) {
			QWidget *focus = QApplication::focusWidget();
			if(focus && focus->inherits("QLineEdit")) {
				event->accept();
				return true;
			}
		}
		break;
	}
	case QEvent::Move:
	case QEvent::Resize:
	case QEvent::WindowStateChange:
		m_saveWindowDebounce.start();
		break;
	case QEvent::ActivationChange:
		if(m_saveSplitterDebounce.isActive()) {
			saveSplitterState();
		}
		if(m_saveWindowDebounce.isActive()) {
			saveWindowState();
		}
		m_canvasView->clearKeys();
		dpAppConfig()->trySubmit();
		DRAWPILE_FS_PERSIST();
		break;
	default:
		break;
	}

	return QMainWindow::event(event);
}

dialogs::StartDialog *MainWindow::showStartDialogOnPage(int page)
{
	dialogs::StartDialog *dlg =
		new dialogs::StartDialog(m_smallScreenMode, this);
	dlg->setObjectName(QStringLiteral("startdialog"));
	dlg->setAttribute(Qt::WA_DeleteOnClose);
	connectStartDialog(dlg);
	dlg->showPage(dialogs::StartDialog::Entry(page));
	utils::showWindow(dlg, shouldShowDialogMaximized());
	return dlg;
}

void MainWindow::showPopupMessage(const QString &message)
{
	m_netstatus->showMessage(message);
}

void MainWindow::showPermissionDeniedMessage(int feature)
{
	QString message;
	switch(feature) {
	case DP_FEATURE_PUT_IMAGE:
		message =
			//: "Delete" refers to Edit > Delete, which erases the contents of a
			//: selection and the default shortcut is the delete key.
			tr("You don't have permission to cut, paste, fill or delete.");
		break;
	case DP_FEATURE_RESIZE:
		message = tr("You don't have permission to resize the canvas.");
		break;
	case DP_FEATURE_BACKGROUND:
		message =
			tr("You don't have permission to change the session background.");
		break;
	case DP_FEATURE_CREATE_ANNOTATION:
		message = tr("You don't have permission to create annotations.");
		break;
	case DP_FEATURE_UNDO:
		message = tr("You don't have permission to undo or redo.");
		break;
	default:
		qWarning("Unhandled denied permission %d", feature);
		message = tr("You don't have permission to do that.");
		break;
	}
	m_canvasView->showPopupNotice(message);
}

void MainWindow::loadCanvasStateFromFile(
	const QString &loadPath, const QString &basename, QTemporaryFile *tempFile,
	bool resume, bool guessPlayer)
{
	QApplication::setOverrideCursor(Qt::WaitCursor);
	QProgressDialog *progressDialog = new QProgressDialog(this);
	progressDialog->setRange(0, 0);
	progressDialog->setCancelButton(nullptr);
	if(resume) {
		progressDialog->setLabelText(tr("Resuming…"));
		progressDialog->show();
	} else {
		progressDialog->setLabelText(tr("Opening file…"));
		progressDialog->setMinimumDuration(500);
	}

	setEnabled(false);

	CanvasLoaderRunnable *loader =
		new CanvasLoaderRunnable(loadPath, guessPlayer, this);
	loader->setAutoDelete(false);
	connect(
		loader, &CanvasLoaderRunnable::loadComplete, this,
		[this, basename, tempFile, resume, loader, progressDialog](
			const QString &error, const QString &detail, qint64 elapsedMsec) {
			setEnabled(true);
			delete progressDialog;
			QApplication::restoreOverrideCursor();

			const drawdance::CanvasState &canvasState = loader->canvasState();
			if(canvasState.isNull()) {
				if(loader->looksLikeRecording()) {
					loadRecordingFromFile(
						loader->path(), basename, tempFile,
						loader->playerFlags());
				} else {
					delete tempFile;
#ifdef DRAWPILE_REPAIR_DIALOG
					if(loader->result() == DP_LOAD_RESULT_CORRUPTED) {
						QMessageBox *box = utils::makeMessage(
							this, tr("Error"), error,
							//: "It" refers to a corrupted file.
							tr("It may be possible to repair it."),
							QMessageBox::Warning,
							QMessageBox::Ok | QMessageBox::Cancel);
						box->button(QMessageBox::Ok)->setText(tr("Repair"));
						connect(
							box, &QMessageBox::accepted, this,
							std::bind(
								&MainWindow::repairProjectPath, this,
								loader->path()));
						box->show();
						return;
					}
#endif
					showErrorMessageWithDetails(error, detail);
				}
			} else {
				delete tempFile;
				showElapsedStatusMessage(
					//: %1 is minutes, %2 is seconds, %3 is milliseconds.
					tr("Canvas loaded in %1:%2.%3"), elapsedMsec);
				bool autoRecord = dpAppConfig()->getAutoRecordHost();
				if(resume) {
					long long resumeSessionId = loader->resumeSessionId();
					m_doc->resumeState(
						canvasState, loader->viewState(), loader->path(),
						autoRecord, resumeSessionId);
				} else {
					m_doc->loadState(
						canvasState, loader->path(), loader->type(), false,
						autoRecord, loader->sessionSourceParam(),
						loader->sessionSequenceId());
				}
			}

			loader->deleteLater();
		},
		Qt::QueuedConnection);

	QThreadPool::globalInstance()->start(loader);
}

void MainWindow::loadRecordingFromFile(
	const QString &loadPath, const QString &basename, QTemporaryFile *tempFile,
	unsigned int playerFlags)
{
	if(playerFlags & DP_LOAD_PLAYER_FLAG_INCOMPATIBLE) {
		utils::showCritical(
			this, tr("Incompatible Recording"),
			tr("This recording is incompatible, it cannot be opened with this "
			   "version of Drawpile."));

	} else if(playerFlags & DP_LOAD_PLAYER_FLAG_SESSION_TEMPLATE) {
		m_doc->loadSessionTemplateRecording(loadPath);
		delete tempFile;

	} else {
#ifdef __EMSCRIPTEN__
		showProjectPlaybackDialog(basename, loadPath, tempFile, false);
#else
		dialogs::ChoiceDialog *choiceDlg = new dialogs::ChoiceDialog(
			tr("Open Recording"),
			tr("What do you want to do with this recording?"),
			{
				{1, QIcon::fromTheme(QStringLiteral("document-import")),
				 tr("Convert"),
				 tr("Turn this recording into a project (dppr) file. Lets you "
					"make a timelapse of it afterwards.")},
				{2, QIcon::fromTheme(QStringLiteral("media-playback-start")),
				 tr("Play"),
				 tr("Directly opens this recording to let you play it back.")},
			},
			this);
		choiceDlg->setAttribute(Qt::WA_DeleteOnClose);
		if(tempFile) {
			tempFile->setParent(choiceDlg);
		}
		connect(
			choiceDlg, &dialogs::ChoiceDialog::choiceSelected, this,
			[this, basename, loadPath, tempFile](int id) {
				if(tempFile) {
					tempFile->setParent(nullptr);
				}

				if(id == 1) {
					showProjectEditDialog()->addInputPaths({loadPath});
				} else {
					showProjectPlaybackDialog(
						basename, loadPath, tempFile, false);
				}
			},
			Qt::DirectConnection);
		choiceDlg->show();
#endif
	}
}

// clang-format off

void MainWindow::connectStartDialog(dialogs::StartDialog *dlg)
{
	QString key = QStringLiteral("startdialogconnections");
	utils::Connections *previousConnections =
		dlg->findChild<utils::Connections *>(key);
	if(previousConnections) {
		previousConnections->clear();
		delete previousConnections;
	}

	utils::Connections *connections = new utils::Connections(key, dlg);
	connections->add(connect(dlg, &dialogs::StartDialog::openFile, this, &MainWindow::open));
	connections->add(connect(dlg, &dialogs::StartDialog::openRecent, this, std::bind(&MainWindow::openRecent, this, _1, nullptr)));
#ifdef DRAWPILE_REPAIR_DIALOG
	connections->add(connect(dlg, &dialogs::StartDialog::repairRecovery, this, &MainWindow::repairProjectPath));
#endif
	connections->add(connect(dlg, &dialogs::StartDialog::openRecovery, this, &MainWindow::openRecovery));
	connections->add(connect(dlg, &dialogs::StartDialog::layouts, this, &MainWindow::showLayoutsDialog));
	connections->add(connect(dlg, &dialogs::StartDialog::preferences, this, &MainWindow::showSettings));
	connections->add(connect(dlg, &dialogs::StartDialog::networkPreferences, this, &MainWindow::showNetworkSettings));
	connections->add(connect(dlg, &dialogs::StartDialog::serverPreferences, this, &MainWindow::showServerSettings));
	connections->add(connect(dlg, &dialogs::StartDialog::join, this, &MainWindow::joinSession));
	connections->add(connect(dlg, &dialogs::StartDialog::host, this, &MainWindow::hostSession));
	connections->add(connect(dlg, &dialogs::StartDialog::create, this, &MainWindow::newDocument));
	connections->add(connect(m_doc, &Document::canvasChanged, dlg, std::bind(&MainWindow::closeStartDialog, this, dlg, true)));
	connections->add(connect(m_doc, &Document::serverLoggedIn, dlg, std::bind(&MainWindow::closeStartDialog, this, dlg, _1)));
	connections->add(connect(this, &MainWindow::hostSessionEnabled, dlg, &dialogs::StartDialog::hostPageEnabled));
	connections->add(connect(this, &MainWindow::smallScreenModeChanged, dlg, &dialogs::StartDialog::setSmallScreenMode));
	connections->add(connect(this, &MainWindow::windowReplacementFailed, dlg, [dlg](MainWindow *win){
		if(win) {
			dlg->setParent(win, dlg->windowFlags());
			win->connectStartDialog(dlg);
			utils::showWindow(dlg, win->shouldShowDialogMaximized());
			dlg->activateWindow();
			dlg->raise();
		} else {
			dlg->deleteLater();
		}
	}));
	setStartDialogActions(dlg);
}

void MainWindow::setStartDialogActions(dialogs::StartDialog *dlg)
{
	QPair<dialogs::StartDialog::Entry, const char *> pairs[] = {
		{dialogs::StartDialog::Entry::Join, "joinsession"},
		{dialogs::StartDialog::Entry::Browse, "browsesession"},
		{dialogs::StartDialog::Entry::Host, "hostsession"},
		{dialogs::StartDialog::Entry::Create, "newdocument"},
		{dialogs::StartDialog::Entry::Open, "opendocument"},
		{dialogs::StartDialog::Entry::Layouts, "layouts"},
		{dialogs::StartDialog::Entry::Preferences, "preferences"},
	};
	dialogs::StartDialog::Actions actions{};
	for(const auto &[entry, action] : pairs) {
		actions.entries[entry] = getAction(action);
	}
	dlg->setActions(actions);
}

// clang-format on
void MainWindow::closeStartDialog(dialogs::StartDialog *dlg, bool reparent)
{
	if(!dlg->isClosing()) {
		dlg->setClosing(true);
		// Linux on Qt6 crashes when reparenting children of a dialog that's
		// about to close after hosting, so we don't reparent in that case and
		// just close the dialog. On the other hand, macOS on Qt6 crashes when
		// closing the dialog instead, so we always reparent there.
#ifdef Q_OS_MACOS
		reparent = true;
#endif
		if(reparent) {
			for(QDialog *child : dlg->findChildren<QDialog *>(
					QString(), Qt::FindDirectChildrenOnly)) {
				child->setParent(this, child->windowFlags());
				child->show();
			}
		}
		// Delay closing for a moment to work around Qt bugs. Sometimes it ends
		// up losing window handles or chasing null pointers here otherwise.
		QTimer::singleShot(100, dlg, [dlg] {
			dlg->close();
		});
	}
}

QWidget *MainWindow::getStartDialogOrThis()
{
	dialogs::StartDialog *dlg = findChild<dialogs::StartDialog *>(
		QStringLiteral("startdialog"), Qt::FindDirectChildrenOnly);
	if(dlg) {
		return dlg;
	} else {
		return this;
	}
}

void MainWindow::start()
{
	showStartDialogOnPage(int(dialogs::StartDialog::Entry::Guess));
}

/**
 * Show the "new document" dialog
 */
void MainWindow::showNew()
{
	showStartDialogOnPage(int(dialogs::StartDialog::Entry::Create));
}

void MainWindow::newDocument(const QSize &size, const QColor &background)
{
	questionWindowReplacement(
		tr("New"),
		tr("You're about to create a new canvas and close this window."),
		[this, size, background](bool ok) {
			if(ok) {
				if(canReplace()) {
					loadBlankDocument(size, background);
				} else {
					prepareWindowReplacement();
					bool newProcessStarted = dpApp().runInNewProcess(
						{QStringLiteral("--no-restore-window-position"),
						 QStringLiteral("--blank"),
						 QStringLiteral("%1x%2x%3")
							 .arg(size.width())
							 .arg(size.height())
							 .arg(background.name(QColor::HexArgb)
									  .remove('#'))});
					if(newProcessStarted) {
						emit windowReplacementFailed(nullptr);
					} else {
						createNewWindow([size, background](MainWindow *win) {
							win->loadBlankDocument(size, background);
						});
					}
				}
			}
		});
}

void MainWindow::openRecent(const QString &path, QTemporaryFile *tempFile)
{
	questionWindowReplacement(
		tr("Open Recent File"),
		tr("You're about to open a recent file and close this window."),
		[this, path, tempFile](bool ok) {
			if(ok) {
				openPath(path, tempFile);
			} else {
				delete tempFile;
			}
		});
}

void MainWindow::openRecovery(const QString &path)
{
	questionWindowReplacement(
		tr("Open Recovered File"),
		tr("You're about to open a recovered file and close this window."),
		[this, path](bool ok) {
			if(ok) {
				openPath(path);
			}
		});
}

void MainWindow::openPath(const QString &path, QTemporaryFile *tempFile)
{
	if(!canReplace()) {
		prepareWindowReplacement();
		bool newProcessStarted = dpApp().runInNewProcess(
			{QStringLiteral("--no-restore-window-position"),
			 QStringLiteral("--open"), path});
		if(newProcessStarted) {
			emit windowReplacementFailed(nullptr);
			// The temporary file is only used in the browser, which will never
			// start new processes, so it really should always be null here.
			Q_ASSERT(!tempFile);
			delete tempFile;
		} else {
			createNewWindow([path, tempFile](MainWindow *win) {
				win->openPath(path, tempFile);
			});
		}
		return;
	}

	QString basename;
	QString loadPath = extractLoadPath(path, tempFile, &basename);
	loadCanvasStateFromFile(loadPath, basename, tempFile, false, true);
	addRecentFile(path, int(utils::Recents::Source::Open));
}

void MainWindow::openPlaybackPath(const QString &path, QTemporaryFile *tempFile)
{
	if(!canReplace()) {
		prepareWindowReplacement();
		bool newProcessStarted = dpApp().runInNewProcess(
			{QStringLiteral("--no-restore-window-position"),
			 QStringLiteral("--play"), path});
		if(newProcessStarted) {
			emit windowReplacementFailed(nullptr);
			// The temporary file is only used in the browser, which will never
			// start new processes, so it really should always be null here.
			Q_ASSERT(!tempFile);
			delete tempFile;
		} else {
			createNewWindow([path, tempFile](MainWindow *win) {
				win->openPlaybackPath(path, tempFile);
			});
		}
		return;
	}

	QString basename;
	QString loadPath = extractLoadPath(path, tempFile, &basename);
	bool looksLikeProject =
		DP_project_check_path(loadPath.toUtf8().constData()).result !=
		DP_PROJECT_CHECK_NONE;
	showProjectPlaybackDialog(basename, loadPath, tempFile, looksLikeProject);
}

void MainWindow::openDebugDumpPath(
	const QString &path, QTemporaryFile *tempFile)
{
	if(!canReplace()) {
		prepareWindowReplacement();
		createNewWindow([path, tempFile](MainWindow *win) {
			win->openDebugDumpPath(path, tempFile);
		});
		return;
	}

	QString basename;
	QString loadPath = extractLoadPath(path, tempFile, &basename);
	DP_LoadResult result = m_doc->loadDebugDump(loadPath);
	if(result == DP_LOAD_RESULT_SUCCESS) {
		m_dumpPlaybackDialog =
			new dialogs::DumpPlaybackDialog{m_doc->canvas(), this};
		m_dumpPlaybackDialog->setWindowTitle(
			QStringLiteral("%1 - %2")
				.arg(io::PathInfo::stripExtension(basename))
				.arg(m_dumpPlaybackDialog->windowTitle()));
		m_dumpPlaybackDialog->setAttribute(Qt::WA_DeleteOnClose);
		m_dumpPlaybackDialog->show();
		if(tempFile) {
			tempFile->setParent(m_dumpPlaybackDialog);
		}
	} else {
		delete tempFile;
	}
}

#ifndef __EMSCRIPTEN__
dialogs::ProjectEditDialog *MainWindow::showProjectEditDialog()
{
	QString objectName = QStringLiteral("projecteditdialog");
	dialogs::ProjectEditDialog *dlg = findChild<dialogs::ProjectEditDialog *>(
		objectName, Qt::FindDirectChildrenOnly);
	if(dlg) {
		dlg->activateWindow();
		dlg->raise();
	} else {
		dlg = new dialogs::ProjectEditDialog(this);
		dlg->setAttribute(Qt::WA_DeleteOnClose);
		dlg->setObjectName(objectName);
		connect(
			dlg, &dialogs::ProjectEditDialog::openOutputFileRequested, this,
			&MainWindow::openEditedProject);
		dlg->show();
	}
	return dlg;
}

void MainWindow::openEditedProject(const QString &path)
{
	questionWindowReplacement(
		tr("Open Project"),
		tr("You're about to open the project file and close this window."),
		[this, path](bool ok) {
			if(ok) {
				openPath(path);
			}
		});
}
#endif

void MainWindow::showProjectPlaybackDialog(
	const QString &basename, const QString &loadPath, QTemporaryFile *tempFile,
	bool looksLikeProject)
{
#ifndef __EMSCRIPTEN__
	QAction *recordAction = getAction("recordsession");
	recordAction->setEnabled(false);
#endif

	m_doc->initCanvas(true);
	m_projectPlaybackDialog = new dialogs::ProjectPlaybackDialog(this);
	m_projectPlaybackDialog->setAttribute(Qt::WA_DeleteOnClose);
	if(looksLikeProject) {
		m_projectPlaybackDialog->openProject(
			m_doc->canvas()->paintEngine(), basename, loadPath, tempFile);
	} else {
		m_projectPlaybackDialog->openRecording(
			m_doc->canvas()->paintEngine(), basename, loadPath, tempFile);
	}
	m_projectPlaybackDialog->show();
	utils::centerOnParent(m_projectPlaybackDialog);

	connect(
		m_doc, &Document::dirtyCanvas, m_projectPlaybackDialog,
		&dialogs::ProjectPlaybackDialog::setCanvasDirty);
	connect(
		m_projectPlaybackDialog, &dialogs::ProjectPlaybackDialog::stateChanged,
		this,
		[this] {
			if(m_projectPlaybackDialog &&
			   m_projectPlaybackDialog->isInProgress()) {
				m_projectPlaybackDialog->setCanvasDirty(false);
				canvas::CanvasModel *canvas = m_doc->canvas();
				if(canvas) {
					canvas->setDirty(false);
				}
			}
			triggerUpdateLockState();
		},
		Qt::DirectConnection);
	connect(
		m_projectPlaybackDialog, &dialogs::ProjectPlaybackDialog::destroyed,
		this, [=] {
#ifndef __EMSCRIPTEN__
			recordAction->setEnabled(true);
#endif
			canvas::CanvasModel *canvas = m_doc->canvas();
			if(canvas) {
				config::Config *cfg = dpAppConfig();
				if(cfg->getAutoRecordHost() && !m_doc->isProjectRecording()) {
					canvas->startProjectRecording(cfg, DP_PROJECT_SOURCE_FILE);
				}
				canvas->setDirty(true);
			}
		});
}

void MainWindow::resumeAutosave(const QString &path)
{
	loadCanvasStateFromFile(path, QString(), nullptr, true, false);
}

/**
 * Show a file selector dialog. If there are unsaved changes, open the file
 * in a new window.
 */
void MainWindow::open()
{
	questionOpenFileWindowReplacement([this](bool ok) {
		if(ok) {
			FileWrangler(getStartDialogOrThis())
				.openMain(std::bind(&MainWindow::openPath, this, _1, _2));
		}
	});
}

void MainWindow::openPlayback()
{
	questionOpenFileWindowReplacement([this](bool ok) {
		if(ok) {
			FileWrangler(getStartDialogOrThis())
				.openPlayback(
					std::bind(&MainWindow::openPlaybackPath, this, _1, _2));
		}
	});
}

void MainWindow::showRecover()
{
	showStartDialogOnPage(int(dialogs::StartDialog::Entry::Recover));
}

#ifdef __EMSCRIPTEN__
void MainWindow::download()
{
	FileWrangler(this).downloadImage(m_doc);
}

void MainWindow::downloadSelection()
{
	FileWrangler(this).downloadSelection(m_doc);
}
#else
bool MainWindow::save()
{
	QString result = FileWrangler{this}.saveImage(m_doc, false);
	if(result.isEmpty()) {
		if(m_reconnectAfterSave) {
			reconnect();
		}
		return false;
	} else {
		addRecentFile(result, int(utils::Recents::Source::Save));
		return true;
	}
}

void MainWindow::saveAs()
{
	saveAsType(int(DP_SAVE_IMAGE_UNKNOWN), false);
}

void MainWindow::saveAsDpcs()
{
	saveAsType(int(DP_SAVE_IMAGE_PROJECT_CANVAS), true);
}

void MainWindow::saveAsOra()
{
	saveAsType(int(DP_SAVE_IMAGE_ORA), true);
}

void MainWindow::saveSelection()
{
	QString result = FileWrangler{this}.saveSelectionAs(m_doc);
	if(!result.isEmpty()) {
		addRecentFile(result, int(utils::Recents::Source::ExportSelection));
	}
}

void MainWindow::exportImage()
{
	QString result = FileWrangler(this).saveImageAs(
		m_doc, true, DP_SAVE_IMAGE_UNKNOWN, false);
	if(!result.isEmpty()) {
		addRecentFile(result, int(utils::Recents::Source::Export));
	}
}

#	ifndef Q_OS_ANDROID
void MainWindow::exportImageAgain()
{
	QString result = FileWrangler(this).saveImage(m_doc, true);
	if(!result.isEmpty()) {
		addRecentFile(result, int(utils::Recents::Source::Export));
	}
}
#	endif
#endif

void MainWindow::importAnimationFrames()
{
	importAnimation(int(dialogs::AnimationImportDialog::Source::Frames));
}

void MainWindow::importAnimationLayers()
{
	importAnimation(int(dialogs::AnimationImportDialog::Source::Layers));
}

void MainWindow::importAnimation(int source)
{
	// If we're on a single-window system, don't clobber that window just to
	// show the dialog. Otherwise a single mis-click could obliterate work.
#ifdef SINGLE_MAIN_WINDOW
	bool showDialogNow = true;
#else
	bool showDialogNow = canReplace();
#endif
	if(showDialogNow) {
		dialogs::AnimationImportDialog *dlg =
			new dialogs::AnimationImportDialog(source, this);
		dlg->setAttribute(Qt::WA_DeleteOnClose);
		connect(
			dlg, &dialogs::AnimationImportDialog::canvasStateImported, this,
			[this, dlg](const drawdance::CanvasState &canvasState) {
				auto block = [canvasState](MainWindow *win) {
					// Don't use the path of the imported animation to avoid
					// clobbering the old file by mashing Ctrl+S instinctually.
					bool autoRecord = dpAppConfig()->getAutoRecordHost();
					win->m_doc->loadState(
						canvasState, QString(), DP_SAVE_IMAGE_UNKNOWN, true,
						autoRecord, QString(), 0LL);
				};
				if(canReplace()) {
					block(this);
				} else {
					prepareWindowReplacement();
					createNewWindow(block);
				}
				dlg->deleteLater();
			});
		utils::showWindow(dlg, shouldShowDialogMaximized());
	} else {
		QString startPageArgument =
			dialogs::AnimationImportDialog::getStartPageArgumentForSource(
				source);
		if(!startPageArgument.isEmpty()) {
			prepareWindowReplacement();
			bool newProcessStarted = dpApp().runInNewProcess(
				{QStringLiteral("--no-restore-window-position"),
				 QStringLiteral("--start-page"), startPageArgument});
			if(newProcessStarted) {
				emit windowReplacementFailed(nullptr);
			} else {
				createNewWindow([](MainWindow *win) {
					win->importAnimationLayers();
				});
			}
		}
	}
}

void MainWindow::onCanvasSaveStarted()
{
	QApplication::setOverrideCursor(QCursor(Qt::BusyCursor));
#ifdef __EMSCRIPTEN__
	getAction("downloaddocument")->setEnabled(false);
	getAction("downloadselection")->setEnabled(false);
#else
	getAction("savedocument")->setEnabled(false);
	getAction("savedocumentas")->setEnabled(false);
	getAction("exportdocument")->setEnabled(false);
	getAction("savedocumentasdpcs")->setEnabled(false);
	getAction("savedocumentasora")->setEnabled(false);
#	ifndef Q_OS_ANDROID
	getAction("exportdocumentagain")->setEnabled(false);
#	endif
	getAction(QStringLiteral("saveselection"))->setEnabled(false);
#endif
	m_viewStatusBar->showMessage(tr("Saving..."));
	m_canvasView->setSaveInProgress(true);
	updateProjectActions();
}

void MainWindow::onCanvasSaved(const QString &errorMessage, qint64 elapsedMsec)
{
	QApplication::restoreOverrideCursor();
#ifdef __EMSCRIPTEN__
	getAction("downloaddocument")->setEnabled(true);
	getAction("downloadselection")->setEnabled(true);
#else
	getAction("savedocument")->setEnabled(true);
	getAction("savedocumentas")->setEnabled(true);
	getAction("exportdocument")->setEnabled(true);
	getAction("savedocumentasdpcs")->setEnabled(true);
	getAction("savedocumentasora")->setEnabled(true);
#	ifndef Q_OS_ANDROID
	getAction("exportdocumentagain")->setEnabled(m_doc->haveExportPath());
#	endif
	getAction(QStringLiteral("saveselection"))->setEnabled(true);
#endif
	m_canvasView->setSaveInProgress(false);
	updateProjectActions();

	setWindowModified(m_doc->isDirty());
	updateTitle();

	bool haveError = !errorMessage.isEmpty();
	if(haveError) {
		m_viewStatusBar->showMessage(tr("Image saving failed"), 1000);
		showErrorMessageWithDetails(tr("Couldn't save image"), errorMessage);
		m_reconnectAfterSave = false;
	} else if(elapsedMsec <= 0LL) {
		m_viewStatusBar->showMessage(tr("Image saved"), 1000);
	} else {
		showElapsedStatusMessage(
			//: %1 is minutes, %2 is seconds, %3 is milliseconds.
			tr("Image saved in %1:%2.%3"), elapsedMsec);
	}

#ifndef __EMSCRIPTEN__
	// Cancel exit if canvas is modified while it was being saved
	if(m_doc->isDirty() || m_reconnectAfterSave) {
		m_exitAction = RUNNING;
	}

	if(m_exitAction == SAVING) {
		close();
	}

	if(m_reconnectAfterSave) {
		reconnect();
	}
#endif
}

void MainWindow::onAnimationExported(
	const QString &errorMessage, qint64 elapsedMsec)
{
	if(!errorMessage.isEmpty()) {
		m_viewStatusBar->showMessage(tr("Animation export failed"), 1000);
		showErrorMessageWithDetails(
			tr("Couldn't export animation"), errorMessage);
	} else if(elapsedMsec <= 0LL) {
		m_viewStatusBar->showMessage(tr("Animation exported"), 1000);
	} else {
		showElapsedStatusMessage(
			//: %1 is minutes, %2 is seconds, %3 is milliseconds.
			tr("Animation exported in %1:%2.%3"), elapsedMsec);
	}
}

#ifdef __EMSCRIPTEN__
void MainWindow::onCanvasDownloadStarted()
{
	onCanvasSaveStarted();
}

void MainWindow::onCanvasDownloadReady(
	const QString &defaultName, const QByteArray &bytes, qint64 elapsedMsec)
{
	if(bytes.isEmpty()) {
		onCanvasSaved(tr("File is empty."), 0);
	} else {
		onCanvasSaved(QString(), elapsedMsec);
		offerDownload(defaultName, bytes);
	}
}

void MainWindow::onCanvasDownloadError(const QString &errorMessage)
{
	onCanvasSaved(errorMessage, 0);
}

void MainWindow::offerDownload(
	const QString &defaultName, const QByteArray &bytes)
{
	if(bytes.isEmpty()) {
		showErrorMessageWithDetails(
			tr("Error setting up download."), tr("File is empty."));
	} else {
		QMessageBox *msgbox = utils::makeInformationWithSaveButton(
			this, tr("Download Complete"),
			tr("Download complete, click on \"Save\" to save your file."),
			makeContributionInfoText());
		connect(
			msgbox->button(QMessageBox::Save), &QAbstractButton::clicked, this,
			[this, defaultName, bytes]() {
				if(bytes.isEmpty()) {
					showErrorMessageWithDetails(
						tr("Error performing download."), tr("File is empty."));
				} else {
					FileWrangler(this).saveFileContent(defaultName, bytes);
					finishDownload();
				}
			});
		utils::showMessageBox(msgbox);
	}
}

void MainWindow::finishDownload()
{
	QMessageBox *msgbox = utils::makeInformation(
		this, tr("Download"),
		tr("You should have been prompted to save the file. Please wait at "
		   "least 30 seconds before closing this tab, otherwise some browsers "
		   "will leave you with an empty file!"),
		tr("You can check the file size in your operating system. If it is not "
		   "zero, it should be done saving."));
	connect(msgbox, &QMessageBox::accepted, this, [this] {
		if(m_reconnectAfterSave) {
			reconnectWith(true);
		}
	});
	utils::showMessageBox(msgbox);
}
#endif

// clang-format off

void MainWindow::showResetNoticeDialog(const drawdance::CanvasState &canvasState)
{
	m_canvasView->setCatchupProgress(0, true);
	m_canvasView->showResetNotice(m_doc->isSaveInProgress());
	if(m_preResetCanvasState.isNull()) {
		m_preResetCanvasState = canvasState;
	}
}

void MainWindow::updateCatchupProgress(int percent)
{
	if(percent >= 100 && m_initialCatchup) {
		m_initialCatchup = false;
		dpApp().notifications()->trigger(
			this, notification::Event::Login, tr("Joined the session!"));
		Q_EMIT initialCatchupFinished();
	}
	m_canvasView->setCatchupProgress(percent, false);
}

void MainWindow::updateStreamResetProgress(int percent)
{
	m_canvasView->setStreamResetProgress(percent);
}

void MainWindow::savePreResetImageAs()
{
	if(m_preResetCanvasState.isNull()) {
		m_canvasView->hideResetNotice();
	} else {
#ifdef __EMSCRIPTEN__
		if(FileWrangler(this).downloadPreResetImage(m_doc, m_preResetCanvasState)) {
			m_canvasView->hideResetNotice();
		}
#else
		QString result = FileWrangler(this).savePreResetImageAs(
			m_doc, m_preResetCanvasState);
		if(!result.isEmpty()) {
			m_preResetCanvasState = drawdance::CanvasState::null();
			m_canvasView->hideResetNotice();
			addRecentFile(result, int(utils::Recents::Source::SavePreResetImageAs));
		}
#endif
	}
}

// clang-format on
void MainWindow::discardPreResetImage()
{
	m_preResetCanvasState = drawdance::CanvasState::null();
	m_canvasView->hideResetNotice();
}

void MainWindow::showProjectRecordingSettings()
{
	QString objectName = QStringLiteral("projectrecordingsettingsdialog");
	dialogs::ProjectRecordingSettingsDialog *dlg =
		findChild<dialogs::ProjectRecordingSettingsDialog *>(
			objectName, Qt::FindDirectChildrenOnly);
	if(dlg) {
		dlg->activateWindow();
		dlg->raise();
	} else {
		canvas::CanvasModel *canvas = m_doc->canvas();
		if(canvas) {
			bool settingsOpen =
				getStartDialogOrThis()->findChild<dialogs::SettingsDialog *>(
					QStringLiteral("settingsdialog"),
					Qt::FindDirectChildrenOnly);
			dlg = new dialogs::ProjectRecordingSettingsDialog(
				getAction(QStringLiteral("autorecord")), settingsOpen, this);
			dlg->setAttribute(Qt::WA_DeleteOnClose);
			dlg->setObjectName(objectName);
			connect(
				dlg,
				&dialogs::ProjectRecordingSettingsDialog::
					setSizeLimitInBytesRequested,
				this, &MainWindow::setProjectRecordingSizeLimitInBytes);
			connect(
				dlg,
				&dialogs::ProjectRecordingSettingsDialog::preferencesRequested,
				this, [this, dlg] {
					dlg->close();
					showSettings()->activateFilesPanel();
				});
			connect(
				canvas, &canvas::CanvasModel::projectRecordingSizeChanged, dlg,
				&dialogs::ProjectRecordingSettingsDialog::updateSize);

			if(canvas->isProjectRecording()) {
				dlg->updateSize(
					canvas->projectRecordingLastReportedSizeInBytes(),
					canvas->projectRecordingSizeLimitInBytes());
			}

			utils::showWindow(dlg);
		}
	}
}

void MainWindow::showCompatibilityModeWarning()
{
	bool compatibilityMode = m_doc->isCompatibilityMode();
	if(compatibilityMode || m_doc->isMinorIncompatibility()) {
		QString title, message;
		if(compatibilityMode) {
			title = tr("Compatibility Mode");
			message = tr(
				"This session was hosted with an older version of Drawpile. "
				"Several features – such as layer clipping, some blend modes "
				"and drawing within a selection mask – will be unavailable.");
		} else {
			title = tr("Outdated Version");
			message =
				tr("This session was hosted with a newer version of Drawpile. "
				   "You will not see an effect when people use newer features "
				   "that your version doesn't have yet and you won't be able "
				   "to compress or reset the canvas. Check <a href=\"%1\">"
				   "drawpile.net</a> for updates.")
					.arg(cmake_config::website());
		}
		QMessageBox *box = new QMessageBox(
			QMessageBox::Warning, title, message, QMessageBox::Ok, this);
		box->setAttribute(Qt::WA_DeleteOnClose);
		box->setModal(false);
		utils::showMessageBox(box);
	}
}

void MainWindow::exportTemplate()
{
	QString filename = FileWrangler{this}.getSaveTemplatePath();
	if(!filename.isEmpty()) {
		m_doc->exportTemplate(filename);
	}
}
// clang-format off

void MainWindow::onTemplateExported(const QString &errorMessage)
{
	if(errorMessage.isEmpty()) {
		m_viewStatusBar->showMessage(tr("Session template saved"), 1000);
	} else {
		showErrorMessageWithDetails(tr("Couldn't export session template"), errorMessage);
	}
}

// clang-format on

void MainWindow::showAnimationExportDialog(bool fromFlipbook)
{
	QString objectName = QStringLiteral("animationexportdialog");
	dialogs::AnimationExportDialog *dlg =
		findChild<dialogs::AnimationExportDialog *>(
			objectName, Qt::FindDirectChildrenOnly);
	if(dlg) {
		dlg->activateWindow();
		dlg->raise();
	} else {
		dlg = new dialogs::AnimationExportDialog(
			m_animationExportLoops, m_animationExportScalePercent,
			m_animationExportScaleSmooth, this);
		dlg->setAttribute(Qt::WA_DeleteOnClose);
		dlg->setObjectName(objectName);
		dlg->setCanvas(m_doc->canvas());
		dlg->setFlipbookState(
			m_flipbookState.loopStart, m_flipbookState.loopEnd,
			m_flipbookState.speedPercent, m_flipbookState.crop, fromFlipbook);
		connect(
			dlg, &dialogs::AnimationExportDialog::exportRequested, this,
			&MainWindow::exportAnimation);
		utils::showWindow(dlg, shouldShowDialogMaximized());
	}
}

void MainWindow::updateFlipbookState()
{
	dialogs::AnimationExportDialog *dlg =
		findChild<dialogs::AnimationExportDialog *>(
			QStringLiteral("animationexportdialog"),
			Qt::FindDirectChildrenOnly);
	if(dlg) {
		dlg->setFlipbookState(
			m_flipbookState.loopStart, m_flipbookState.loopEnd,
			m_flipbookState.speedPercent, m_flipbookState.crop, false);
	}
}

void MainWindow::exportAnimation(
#ifndef __EMSCRIPTEN__
	const QString &path,
#endif
	const QString &ffmpegPath, const QString &encoderKey, int format, int loops,
	const QVector<int> &frameIndexes, double framerate, const QRect &crop,
	double scalePercent, bool scaleSmooth)
{
	m_animationExportLoops = loops;
	m_animationExportScalePercent = scalePercent;
	m_animationExportScaleSmooth = scaleSmooth;

	QProgressDialog *progressDialog = new QProgressDialog(
		tr("Saving animation..."), tr("Cancel"), 0, 100, this);
	progressDialog->setMinimumDuration(500);
	progressDialog->setValue(0);

	drawdance::CanvasState canvasState =
		m_doc->canvas()->paintEngine()->viewCanvasState();
	QRect canvasRect = QRect(QPoint(0, 0), canvasState.size());
	QRect effectiveCrop = crop & canvasRect;
	if(effectiveCrop.isEmpty()) {
		effectiveCrop = canvasRect;
	}
	QSize size = dialogs::AnimationExportDialog::getScaledSizeFor(
		scalePercent, effectiveCrop);

	AnimationSaverRunnable *saver = new AnimationSaverRunnable(
#ifndef __EMSCRIPTEN__
		path,
#endif
		format, size.width(), size.height(), loops, frameIndexes, framerate,
		effectiveCrop, scaleSmooth, canvasState, ffmpegPath, encoderKey, this);
	saver->setAutoDelete(true);

	connect(
		saver, &AnimationSaverRunnable::progress, progressDialog,
		&QProgressDialog::setValue);
	connect(
		saver, &AnimationSaverRunnable::saveComplete, progressDialog,
		&QProgressDialog::deleteLater);
	connect(
		saver, &AnimationSaverRunnable::saveComplete, this,
		&MainWindow::onAnimationExported);
	connect(
		progressDialog, &QProgressDialog::canceled, saver,
		&AnimationSaverRunnable::cancelExport);
#ifdef __EMSCRIPTEN__
	connect(
		saver, &AnimationSaverRunnable::downloadReady, this,
		&MainWindow::offerDownload);
#endif

	QThreadPool::globalInstance()->start(saver);
}

void MainWindow::showFlipbook()
{
	canvas::CanvasModel *canvas = m_doc->canvas();
	if(canvas) {
		dialogs::Flipbook *fp = findChild<dialogs::Flipbook *>(
			QStringLiteral("flipbook"), Qt::FindDirectChildrenOnly);
		if(fp) {
			QRect crop;
			if(canvas->hasCrop()) {
				crop = canvas->cropAreaInBounds(canvas->size());
			}
			fp->setPaintEngine(m_doc->canvas()->paintEngine(), crop);
		} else {
			fp = new dialogs::Flipbook{m_flipbookState, this};
			fp->setObjectName(QStringLiteral("flipbook"));
			fp->setAttribute(Qt::WA_DeleteOnClose);

			connect(
				fp, &dialogs::Flipbook::stateChanged, this,
				&MainWindow::updateFlipbookState);
			connect(
				fp, &dialogs::Flipbook::exportRequested, this,
				std::bind(&MainWindow::showAnimationExportDialog, this, true));

			QRect crop;
			if(canvas->hasCrop()) {
				crop = canvas->cropAreaInBounds(canvas->size());
			} else if(canvas::SelectionModel *sel = canvas->selection(); sel) {
				crop = sel->bounds();
			}
			fp->setPaintEngine(canvas->paintEngine(), crop);

			int rangeFirst, rangeLast;
			if(m_dockTimeline->guessContiguousSelectedFrameRange(
				   rangeFirst, rangeLast)) {
				fp->setLoopRange(rangeFirst, rangeLast);
			}

			fp->setRefreshShortcuts(
				getAction(QStringLiteral("showflipbook"))->shortcuts());

			utils::showWindow(fp, shouldShowDialogMaximized());
		}
	}
}

void MainWindow::setRecorderStatus(bool on)
{
#ifdef __EMSCRIPTEN__
	Q_UNUSED(on);
#else
	QAction *recordAction = getAction("recordsession");
	if(on) {
		recordAction->setText(tr("Stop Recording"));
		recordAction->setIcon(QIcon::fromTheme("media-playback-stop"));
	} else {
		recordAction->setText(tr("Record..."));
		recordAction->setIcon(QIcon::fromTheme("media-record"));
	}
#endif
}

void MainWindow::showSystemInfo()
{
	dialogs::SystemInfoDialog *dlg = findChild<dialogs::SystemInfoDialog *>(
		"systeminfodialog", Qt::FindDirectChildrenOnly);
	if(dlg) {
		dlg->setParent(getStartDialogOrThis());
	} else {
		dlg = new dialogs::SystemInfoDialog(this);
		dlg->setObjectName("systeminfodialog");
		dlg->setAttribute(Qt::WA_DeleteOnClose);
	}
	utils::showWindow(dlg, shouldShowDialogMaximized());
	dlg->activateWindow();
	dlg->raise();
}

void MainWindow::toggleRecording()
{
	if(m_projectPlaybackDialog) {
		return; // Can't record during playback or without a canvas.
	}

	if(m_doc->stopRecording()) {
		return; // There was a recording and we just stopped it.
	}

	canvas::CanvasModel *canvas = m_doc->canvas();
	if(!canvas) {
		return; // Can't record without a canvas.
	}

	if(canvas->isProjectRecording()) {
		QMessageBox *box = utils::showQuestion(
			this, tr("Record"),
			QStringLiteral("<p>%1</p><p>%2</p>")
				.arg(
					tr("You are already recording this session because "
					   "autorecovery is enabled. If you save to a project "
					   "file (.dppr), it will save the recording as well.")
						.toHtmlEscaped(),
					tr("Do you want to start another recording anyway?")
						.toHtmlEscaped()));
		connect(box, &QMessageBox::accepted, this, &MainWindow::startRecording);
	} else {
		startRecording();
	}
}

void MainWindow::startRecording()
{
	QString filename = FileWrangler(this).getSaveRecordingPath();
	if(!filename.isEmpty()) {
		drawdance::RecordStartResult result = m_doc->startRecording(filename);
		switch(result) {
		case drawdance::RECORD_START_SUCCESS:
			break;
		case drawdance::RECORD_START_UNKNOWN_FORMAT:
			showErrorMessage(tr("Unsupported format."));
			break;
		case drawdance::RECORD_START_OPEN_ERROR:
			showErrorMessageWithDetails(
				tr("Couldn't start recording."), DP_error());
			break;
		default:
			showErrorMessageWithDetails(tr("Unknown error."), DP_error());
			break;
		}
	}
}

// clang-format off
void MainWindow::toggleProfile()
{
#ifdef __EMSCRIPTEN__
	QString path = QStringLiteral("/profile.dpperf");
#endif
	if(drawdance::Perf::isOpen()) {
		if(drawdance::Perf::close()) {
#ifdef __EMSCRIPTEN__
			QFile f(path);
			if(f.open(QIODevice::ReadOnly)) {
				FileWrangler(this).saveFileContent(
					QStringLiteral("profile%1.dpperf")
						.arg(QDateTime::currentSecsSinceEpoch()),
					f.readAll());
			} else {
				showErrorMessageWithDetails(
					tr("Error downloading profile."), f.errorString());
			}
			f.remove();
#endif
		} else {
			showErrorMessageWithDetails(tr("Error closing profile."), DP_error());
		}
	} else {
#ifndef __EMSCRIPTEN__
		QString path = FileWrangler{this}.getSavePerformanceProfilePath();
#endif
		if(!path.isEmpty()) {
			if(!drawdance::Perf::open(path)) {
				showErrorMessageWithDetails(tr("Error opening profile."), DP_error());
			}
		}
	}
}

// clang-format on
void MainWindow::toggleTabletEventLog()
{
#ifdef __EMSCRIPTEN__
	QString path = QStringLiteral("/eventlog.dplog");
#endif
	if(drawdance::EventLog::isOpen()) {
		if(drawdance::EventLog::close()) {
#ifdef __EMSCRIPTEN__
			QFile f(path);
			if(f.open(QIODevice::ReadOnly)) {
				FileWrangler(this).saveFileContent(
					QStringLiteral("eventlog%1.dplog")
						.arg(QDateTime::currentSecsSinceEpoch()),
					f.readAll());
			} else {
				showErrorMessageWithDetails(
					tr("Error downloading tablet event log."), f.errorString());
			}
			f.remove();
#endif
		} else {
			showErrorMessageWithDetails(
				tr("Error closing tablet event log."), DP_error());
		}
	} else {
#ifndef __EMSCRIPTEN__
		QString path = FileWrangler{this}.getSaveTabletEventLogPath();
#endif
		if(!path.isEmpty()) {
			if(drawdance::EventLog::open(path)) {
				DP_event_log_write_meta(
					"Drawpile: %s", cmake_config::version());
				DP_event_log_write_meta("Qt: %s", QT_VERSION_STR);
				DP_event_log_write_meta(
					"OS: %s", qUtf8Printable(QSysInfo::prettyProductName()));
				DP_event_log_write_meta(
					"Platform: %s",
					qUtf8Printable(QGuiApplication::platformName()));
				DP_event_log_write_meta("Input: %s", tabletinput::current());
				config::Config *cfg = dpAppConfig();
				DP_event_log_write_meta(
					"Tablet enabled: %d", cfg->getTabletEvents());
				DP_event_log_write_meta(
					"Global pressure curve mode: %d",
					cfg->getGlobalPressureCurveMode());
				DP_event_log_write_meta(
					"Global pressure curve: %s",
					qUtf8Printable(cfg->getGlobalPressureCurve()));
				DP_event_log_write_meta(
					"Global pressure curve eraser: %s",
					qUtf8Printable(cfg->getGlobalPressureCurveEraser()));
				DP_event_log_write_meta(
					"Global smoothing: %d", cfg->getSmoothing());
				DP_event_log_write_meta(
					"Mouse smoothing: %d", cfg->getMouseSmoothing());
				DP_event_log_write_meta(
					"Interpolate inputs: %d", cfg->getInterpolateInputs());
				DP_event_log_write_meta(
					"Delay initial dab: %d", cfg->getDelayInitialDab());
				DP_event_log_write_meta(
					"Ignore blotches: %d", cfg->getIgnoreBlotches());
#ifdef KRITA_QATTRIBUTE_ANDROID_EMULATE_MOUSE_BUTTONS_FOR_HIGH_FUNCTION_KEYS
				DP_event_log_write_meta(
					"Emulate mouse buttons for high function keys: %d",
					cfg->getAndroidWorkaroundEmulateMouseButtonsForHighFunctionKeys());
#endif
#ifdef KRITA_QATTRIBUTE_ANDROID_EMULATE_MOUSE_BUTTONS_FOR_PAGE_UP_DOWN
				DP_event_log_write_meta(
					"Emulate mouse buttons for page up/down: %d",
					cfg->getAndroidWorkaroundEmulateMouseButtonsForPageUpDown());
#endif
#ifdef KRITA_QATTRIBUTE_ANDROID_IGNORE_HISTORIC_TABLET_EVENTS
				DP_event_log_write_meta(
					"Ignore historic tablet evets: %d",
					cfg->getAndroidWorkaroundIgnoreHistoricTabletEvents());
#endif
				DP_event_log_write_meta(
					"Tablet eraser action: %d", cfg->getTabletEraserAction());
				DP_event_log_write_meta(
					"One-finger touch action: %d", cfg->getOneFingerTouch());
				DP_event_log_write_meta(
					"Two-finger pinch action: %d", cfg->getTwoFingerPinch());
				DP_event_log_write_meta(
					"Two-finger twist action: %d", cfg->getTwoFingerTwist());
				DP_event_log_write_meta(
					"One-finger tap action: %d", cfg->getOneFingerTap());
				DP_event_log_write_meta(
					"Two-finger tap action: %d", cfg->getTwoFingerTap());
				DP_event_log_write_meta(
					"Three-finger tap action: %d", cfg->getThreeFingerTap());
				DP_event_log_write_meta(
					"Four-finger tap action: %d", cfg->getFourFingerTap());
				DP_event_log_write_meta(
					"One-finger tap-and-hold action: %d",
					cfg->getOneFingerTapAndHold());
				DP_event_log_write_meta(
					"One-finger double-tap action: %d",
					cfg->getOneFingerDoubleTap());
				DP_event_log_write_meta(
					"Gestures: %d", cfg->getTouchGestures());
			} else {
				showErrorMessageWithDetails(
					tr("Error opening tablet event log."), DP_error());
			}
		}
	}
}

void MainWindow::showBrushSettingsDialogBrush()
{
	showBrushSettingsDialog(false);
}

void MainWindow::showBrushSettingsDialogPreset()
{
	showBrushSettingsDialog(true);
}

void MainWindow::showBrushSettingsDialog(bool openOnPresetPage)
{
	dialogs::BrushSettingsDialog *dlg =
		findChild<dialogs::BrushSettingsDialog *>(
			"brushsettingsdialog", Qt::FindDirectChildrenOnly);
	if(!dlg) {
		dlg = new dialogs::BrushSettingsDialog(this);
		dlg->setObjectName("brushsettingsdialog");
		dlg->setAttribute(Qt::WA_DeleteOnClose);

		tools::BrushSettings *brushSettings =
			m_dockToolSettings->brushSettings();
		brushes::BrushPresetModel *presetModel =
			dpApp().brushPresets()->presetModel();
		std::function<void(int, bool)> updatePreset =
			[brushSettings, presetModel, dlg](int presetId, bool attached) {
				QSignalBlocker blocker(dlg);
				dlg->setPresetAttached(attached, presetId);
				dlg->setPresetState(brushSettings->currentPresetState());
				dlg->setPresetName(brushSettings->currentPresetName());
				dlg->setPresetDescription(
					brushSettings->currentPresetDescription());
				dlg->setPresetThumbnail(
					brushSettings->currentPresetThumbnail());
				dlg->setPresetShortcut(
					presetId > 0 ? presetModel->getShortcutForPresetId(presetId)
								 : QKeySequence());
			};
		connect(
			brushSettings, &tools::BrushSettings::presetIdChanged, dlg,
			updatePreset);
		connect(
			brushSettings, &tools::BrushSettings::transientPresetChanged, dlg,
			[brushSettings, dlg] {
				QSignalBlocker blocker(dlg);
				dlg->setPresetState(brushSettings->currentPresetState());
				dlg->setPresetName(brushSettings->currentPresetName());
				dlg->setPresetDescription(
					brushSettings->currentPresetDescription());
				dlg->setPresetThumbnail(
					brushSettings->currentPresetThumbnail());
			});
		connect(
			brushSettings, &tools::BrushSettings::presetStateChanged, dlg,
			&dialogs::BrushSettingsDialog::setPresetState);
		connect(
			dlg, &dialogs::BrushSettingsDialog::presetNameChanged,
			brushSettings, &tools::BrushSettings::changeCurrentPresetName);
		connect(
			dlg, &dialogs::BrushSettingsDialog::presetDescriptionChanged,
			brushSettings,
			&tools::BrushSettings::changeCurrentPresetDescription);
		connect(
			dlg, &dialogs::BrushSettingsDialog::presetThumbnailChanged,
			brushSettings, &tools::BrushSettings::changeCurrentPresetThumbnail);
		connect(
			dlg, &dialogs::BrushSettingsDialog::brushSettingsChanged,
			brushSettings, &tools::BrushSettings::changeCurrentBrush);
		connect(
			brushSettings, &tools::BrushSettings::eraseModeChanged, dlg,
			&dialogs::BrushSettingsDialog::setForceEraseMode);
		updatePreset(
			brushSettings->currentPresetId(),
			brushSettings->isCurrentPresetAttached());
		dlg->setForceEraseMode(brushSettings->isCurrentEraserSlot());

		tools::ToolController *toolCtrl = m_doc->toolCtrl();
		connect(
			toolCtrl, &tools::ToolController::activeBrushChanged, dlg,
			&dialogs::BrushSettingsDialog::updateUiFromActiveBrush);
		connect(
			toolCtrl,
			&tools::ToolController::stabilizerUseBrushSampleCountChanged, dlg,
			&dialogs::BrushSettingsDialog::setStabilizerUseBrushSampleCount);
		connect(
			toolCtrl, &tools::ToolController::globalSmoothingChanged, dlg,
			&dialogs::BrushSettingsDialog::setGlobalSmoothing);
		dlg->updateUiFromActiveBrush(toolCtrl->activeBrush());
		dlg->setStabilizerUseBrushSampleCount(
			toolCtrl->stabilizerUseBrushSampleCount());
		dlg->setGlobalSmoothing(toolCtrl->globalSmoothing());

		connect(
			dlg, &dialogs::BrushSettingsDialog::newBrushRequested,
			m_dockBrushPalette, &docks::BrushPalette::newPreset);
		connect(
			dlg, &dialogs::BrushSettingsDialog::overwriteBrushRequested,
			m_dockBrushPalette,
			std::bind(
				&docks::BrushPalette::overwriteCurrentPreset,
				m_dockBrushPalette, dlg));
		connect(
			dlg, &dialogs::BrushSettingsDialog::undeleteBrushRequested,
			m_dockBrushPalette, &docks::BrushPalette::undeleteCurrentPreset);
		connect(
			dlg, &dialogs::BrushSettingsDialog::saveTransientBrushRequested,
			m_dockBrushPalette,
			std::bind(
				&docks::BrushPalette::saveCurrentTransientPreset,
				m_dockBrushPalette, dlg));
		connect(
			presetModel, &brushes::BrushPresetModel::presetShortcutChanged, dlg,
			[dlg](int presetId, const QKeySequence &shortcut) {
				if(dlg->isPresetAttached() && dlg->presetId() == presetId) {
					dlg->setPresetShortcut(shortcut);
				}
			});
		connect(
			dlg, &dialogs::BrushSettingsDialog::shortcutChangeRequested, this,
			[this](int presetId) {
				showSettings()->initiateBrushShortcutChange(presetId);
			});

		connect(
			m_doc, &Document::compatibilityModeChanged, dlg,
			&dialogs::BrushSettingsDialog::setCompatibilityMode);
		dlg->setCompatibilityMode(m_doc->isCompatibilityMode());

		if(openOnPresetPage) {
			dlg->showPresetPage();
		} else {
			dlg->showGeneralPage();
		}
	}

	utils::showWindow(dlg, shouldShowDialogMaximized());
	dlg->activateWindow();
	dlg->raise();
}

/**
 * The settings window will automatically destruct when it is closed.
 */
dialogs::SettingsDialog *MainWindow::showSettings()
{
	QString objectName = QStringLiteral("settingsdialog");
	QWidget *dlgParent = getStartDialogOrThis();
	dialogs::SettingsDialog *dlg =
		dlgParent->findChild<dialogs::SettingsDialog *>(
			objectName, Qt::FindDirectChildrenOnly);
	if(!dlg) {
		dlg = new dialogs::SettingsDialog(
			m_singleSession, m_smallScreenMode, dlgParent);
		dlg->setAttribute(Qt::WA_DeleteOnClose);
		dlg->setObjectName(objectName);
#if defined(Q_OS_ANDROID) && defined(KRITA_QT_SCREEN_DENSITY_ADJUSTMENT)
		connect(
			dlg, &dialogs::SettingsDialog::scalingChangeRequested, &dpApp(),
			&DrawpileApp::showAndroidScalingDialog);
#endif
		connect(
			dlg, &dialogs::SettingsDialog::tabletTesterRequested, this,
			std::bind(&MainWindow::showTabletTestDialog, this, dlg));
		connect(
			dlg, &dialogs::SettingsDialog::touchTesterRequested, this,
			std::bind(&MainWindow::showTouchTestDialog, this, dlg));
		connect(
			dlg, &dialogs::SettingsDialog::projectRecordingSettingsRequested,
			this, &MainWindow::showProjectRecordingSettings);
		utils::showWindow(dlg, shouldShowDialogMaximized());
	}
	return dlg;
}

void MainWindow::showNetworkSettings()
{
	dialogs::SettingsDialog *dlg = showSettings();
	dlg->activateNetworkPanel();
}

void MainWindow::showServerSettings()
{
	dialogs::SettingsDialog *dlg = showSettings();
	dlg->activateServerPanel();
}

void MainWindow::showSessionSettings()
{
	utils::showWindow(m_sessionSettings, shouldShowDialogMaximized());
}

void MainWindow::setSessionPassword()
{
	if(m_doc->client()->isConnected()) {
		showSessionSettings();
		m_sessionSettings->changeSessionPassword();
	}
}

dialogs::TabletTestDialog *MainWindow::showTabletTestDialog(QWidget *parent)
{
	QString name = QStringLiteral("tablettestdialog");
	dialogs::TabletTestDialog *ttd =
		parent->findChild<dialogs::TabletTestDialog *>(
			name, Qt::FindDirectChildrenOnly);
	if(ttd) {
		ttd->activateWindow();
		ttd->raise();
	} else {
		ttd = new dialogs::TabletTestDialog(parent);
		utils::makeModal(ttd);
		ttd->setAttribute(Qt::WA_DeleteOnClose);
		ttd->setObjectName(name);
		utils::showWindow(ttd, shouldShowDialogMaximized());
	}
	return ttd;
}

dialogs::TouchTestDialog *MainWindow::showTouchTestDialog(QWidget *parent)
{
	QString name = QStringLiteral("touchtestdialog");
	dialogs::TouchTestDialog *ttd =
		parent->findChild<dialogs::TouchTestDialog *>(
			name, Qt::FindDirectChildrenOnly);
	if(ttd) {
		ttd->activateWindow();
		ttd->raise();
	} else {
		ttd = new dialogs::TouchTestDialog(parent);
		utils::makeModal(ttd);
		ttd->setAttribute(Qt::WA_DeleteOnClose);
		ttd->setObjectName(name);
		utils::showWindow(ttd, shouldShowDialogMaximized());
	}
	return ttd;
}

void MainWindow::host()
{
	showStartDialogOnPage(int(dialogs::StartDialog::Entry::Host));
}

void MainWindow::hostSession(const HostParams &params, int connectStrategy)
{
	if(m_doc->client()->isConnected()) {
		showErrorMessage(
			tr("You're already connected to a session! Disconnect "
			   "first to host one."));
		return;
	}

	canvas::CanvasModel *canvas = m_doc->canvas();
	if(!canvas) {
		showErrorMessage(tr("No canvas to host! Create one or open a file."));
		return;
	}

	if(!canvas->paintEngine()->viewCanvasState().isSizeInBounds()) {
		showErrorMessage(tr("Canvas size too large to host."));
		return;
	}

	QString remoteAddress = params.address;
	bool useremote = !remoteAddress.isEmpty();
	QUrl address;

	if(useremote) {
		address = QUrl(
			net::addSchemeToUserSuppliedAddress(remoteAddress),
			QUrl::TolerantMode);
	} else {
		address.setHost(WhatIsMyIp::guessLocalAddress());
		address.setScheme(QStringLiteral("drawpile"));
	}

	if(!address.isValid() || address.host().isEmpty()) {
		showErrorMessage(tr("Invalid address"));
		return;
	}

	// Start server if hosting locally
	config::Config *cfg = dpAppConfig();
	if(!useremote) {
#ifdef DP_HAVE_BUILTIN_SERVER
		canvas::PaintEngine *paintEngine = m_doc->canvas()->paintEngine();
		server::BuiltinServer *server =
			new server::BuiltinServer(paintEngine, this);

		QString errorMessage;
		bool serverStarted = server->start(
			cfg->getServerPort(), cfg->getServerTimeout(),
			cfg->getNetworkProxyMode(), &errorMessage);
		if(!serverStarted) {
			utils::showWarning(this, tr("Host Session"), errorMessage);
			delete server;
			return;
		}

		connect(
			m_doc->client(), &net::Client::serverDisconnected, server,
			&server::BuiltinServer::stop);
		paintEngine->setServer(server);

		if(server->port() != cmake_config::proto::port()) {
			address.setPort(server->port());
		}
#else
		showErrorMessage(tr("Hosting on this computer is not available"));
		return;
#endif
	}

	net::LoginHostParams *loginParams = new net::LoginHostParams;
	loginParams->remote = useremote;
	loginParams->nsfm = params.nsfm;
	loginParams->keepChat = params.keepChat;
	loginParams->deputies = params.deputies;
	loginParams->userId = m_doc->canvas()->localUserId();
	loginParams->alias = params.alias;
	loginParams->title = params.title;
	loginParams->password = params.password;
	loginParams->operatorPassword = params.operatorPassword;
	loginParams->announcementUrls = params.announcementUrls;
	loginParams->bansToImport = params.bans;
	loginParams->authToImport = params.auth;

	if(useremote) {
		utils::ScopedOverrideCursor waitCursor;
		loginParams->initialState = m_doc->canvas()->generateSnapshot(
			true, DP_ACL_STATE_RESET_IMAGE_SESSION_RESET_FLAGS,
			params.undoLimit, &params.featurePermissions,
			&params.featureLimits);
	} else {
		QVector<uint8_t> features;
		features.reserve(DP_FEATURE_COUNT);
		for(int feature = 0; feature < DP_FEATURE_COUNT; ++feature) {
			QHash<int, int>::const_iterator found =
				params.featurePermissions.constFind(feature);
			int effectiveTier = DP_feature_access_tier_default(
				feature, int(DP_ACCESS_TIER_OPERATOR));
			if(found != params.featurePermissions.constEnd()) {
				int tier = found.value();
				if(tier >= 0 && tier < DP_ACCESS_TIER_COUNT) {
					effectiveTier = tier;
				}
			}
			features.append(effectiveTier);
		}

		QVector<int32_t> limits;
		limits.reserve(int(DP_FEATURE_LIMIT_COUNT) * int(DP_ACCESS_TIER_COUNT));
		for(int i = 0; i < DP_FEATURE_LIMIT_COUNT; ++i) {
			QHash<int, QHash<int, int>>::const_iterator tiersFound =
				params.featureLimits.constFind(i);
			for(int j = 0; j < DP_ACCESS_TIER_COUNT; ++j) {
				int effectiveLimit = DP_feature_limit_default(i, j, -1);
				if(tiersFound != params.featureLimits.constEnd()) {
					QHash<int, int>::const_iterator limitFound =
						tiersFound->constFind(j);
					if(limitFound != tiersFound->constEnd()) {
						effectiveLimit = limitFound.value();
					}
				}
				limits.append(effectiveLimit);
			}
		}

		loginParams->initialState = {
			net::makeFeatureAccessLevelsMessage(0, features),
			net::makeFeatureLimitsMessage(0, limits),
			net::makeUndoDepthMessage(0, params.undoLimit),
		};
	}

	net::LoginHandler *login = new net::LoginHandler(
		QSharedPointer<const net::LoginHostParams>(loginParams), QString(),
		address, 0, QStringList(), QJsonObject(), this);

	utils::showWindow(
		new dialogs::LoginDialog(login, getStartDialogOrThis()),
		shouldShowDialogMaximized());

	m_doc->connectToServer(
		cfg->getServerTimeout(), cfg->getNetworkProxyMode(),
		net::resolveConnectStrategy(
			connectStrategy, net::defaultConnectStrategy()),
		login, !useremote);
}

void MainWindow::invite()
{
	QString objectName = QStringLiteral("invitedialog");
	dialogs::InviteDialog *dlg = findChild<dialogs::InviteDialog *>(
		objectName, Qt::FindDirectChildrenOnly);
	if(dlg) {
		dlg->activateWindow();
		dlg->raise();
	} else {
		canvas::CanvasModel *canvas = m_doc->canvas();
		net::Client *client = m_doc->client();
		if(canvas && client->isConnected()) {
			canvas::AclState *acls = canvas->aclState();
			dlg = new dialogs::InviteDialog(
				m_netstatus, m_doc->inviteList(),
				m_doc->isSessionWebSupported(), m_doc->isSessionAllowWeb(),
				m_doc->isSessionPreferWebSockets(), m_doc->isSessionNsfm(),
				acls->amOperator(), client->isModerator(),
				m_doc->serverSupportsInviteCodes(),
				m_doc->isSessionInviteCodesEnabled(),
				m_doc->isCompatibilityMode(), this);
			dlg->setAttribute(Qt::WA_DeleteOnClose);
			dlg->setObjectName(objectName);
			connect(
				m_doc, &Document::serverDisconnected, dlg,
				&dialogs::InviteDialog::close);
			connect(
				m_doc, &Document::sessionWebSupportedChanged, dlg,
				&dialogs::InviteDialog::setSessionWebSupported);
			connect(
				m_doc, &Document::sessionAllowWebChanged, dlg,
				&dialogs::InviteDialog::setSessionAllowWeb);
			connect(
				m_doc, &Document::sessionPreferWebSocketsChanged, dlg,
				&dialogs::InviteDialog::setSessionPreferWebSockets);
			connect(
				m_doc, &Document::sessionNsfmChanged, dlg,
				&dialogs::InviteDialog::setSessionNsfm);
			connect(
				acls, &canvas::AclState::localOpChanged, dlg,
				&dialogs::InviteDialog::setOp);
			connect(
				m_doc, &Document::sessionInviteCodesEnabledChanged, dlg,
				&dialogs::InviteDialog::setSessionCodesEnabled);
			connect(
				m_doc, &Document::serverSupportsInviteCodesChanged, dlg,
				&dialogs::InviteDialog::setServerSupportsInviteCodes);
			connect(
				client, &net::Client::inviteCodeCreated, dlg,
				&dialogs::InviteDialog::selectInviteCode);
			connect(
				dlg, &dialogs::InviteDialog::createInviteCode, m_doc,
				&Document::sendCreateInviteCode);
			connect(
				dlg, &dialogs::InviteDialog::removeInviteCode, m_doc,
				&Document::sendRemoveInviteCode);
			connect(
				dlg, &dialogs::InviteDialog::setInviteCodesEnabled, m_doc,
				&Document::sendInviteCodesEnabled);
			connect(
				dlg, &dialogs::InviteDialog::sessionSettingsRequested,
				getAction("sessionsettings"), &QAction::trigger);
			connect(
				dlg, &dialogs::InviteDialog::setSessionPasswordRequested, this,
				&MainWindow::setSessionPassword);
			dlg->show();
		}
	}
}

void MainWindow::join()
{
	if(m_singleSession) {
		reconnect();
	} else {
		showStartDialogOnPage(int(dialogs::StartDialog::Entry::Join));
	}
}

void MainWindow::reconnect()
{
	reconnectWith(false);
}

void MainWindow::reconnectWith(bool downloaded)
{
	m_reconnectAfterSave = false;

#ifdef __EMSCRIPTEN__
	bool needsConfirmation = true;
#else
	Q_UNUSED(downloaded);
	bool needsConfirmation =
		getReplacementCriteria().testFlag(ReplacementCriterion::Dirty);
#endif

	if(needsConfirmation) {
		QString message;
#ifdef SINGLE_MAIN_WINDOW
#	ifdef __EMSCRIPTEN__
		if(downloaded) {
			message = tr("Did the download complete successfully?");
		} else {
			message =
				tr("You have unsaved changes, do you want to download them "
				   "before reconnecting?");
		}
#	else
		message =
			tr("You have unsaved changes, do you want to save them before "
			   "reconnecting?");
#	endif
#else
		message =
			tr("You have unsaved changes, do you want to save them before "
			   "reconnecting or reconnect in a new window?");
#endif

		QWidget *parent = getStartDialogOrThis();
		QMessageBox *box = utils::makeMessage(
			parent, tr("Reconnect"), message, QString(), QMessageBox::Question,
			QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);

#ifdef __EMSCRIPTEN__
		if(downloaded) {
			box->button(QMessageBox::Save)->setText(tr("No, try again"));
			box->button(QMessageBox::Discard)->setText(tr("Yes, reconnect"));
		} else {
			box->button(QMessageBox::Save)->setText(tr("Download"));
		}
#endif

#ifndef SINGLE_MAIN_WINDOW
		QPushButton *newWindowButton =
			//: Button to reconnect in a new window instead of the current one.
			//: Is shown next to Save, Discard and Cancel buttons.
			box->addButton(tr("New Window"), QMessageBox::ActionRole);
		if(box->style()->styleHint(
			   QStyle::SH_DialogButtonBox_ButtonsHaveIcons)) {
			newWindowButton->setIcon(QIcon::fromTheme("window_"));
		}
#endif

		connect(
			box, &QMessageBox::buttonClicked, this,
			[=](QAbstractButton *button) {
				if(button == box->button(QMessageBox::Save)) {
					m_reconnectAfterSave = true;
					QTimer::singleShot(0, this, [this] {
						if(!m_doc->isSaveInProgress()) {
#ifdef __EMSCRIPTEN__
							download();
#else
							save();
#endif
						}
					});
				} else if(button == box->button(QMessageBox::Discard)) {
					reconnectToSession(true);
#ifndef SINGLE_MAIN_WINDOW
				} else if(button == newWindowButton) {
					reconnectToSession(false);
#endif
				}
			});

		utils::showMessageBox(box);
	} else {
		reconnectToSession(true);
	}
}

void MainWindow::browse()
{
	showStartDialogOnPage(int(dialogs::StartDialog::Entry::Browse));
}
// clang-format off

/**
 * Leave action triggered, ask for confirmation
 */
void MainWindow::leave()
{
	QMessageBox *leavebox = utils::makeQuestion(
		this,
		m_doc->sessionTitle().isEmpty() ? tr("Untitled") : m_doc->sessionTitle(),
		m_doc->client()->isBuiltin()
			? tr("Really leave and terminate the session?")
			: tr("Really leave the session?"));
	leavebox->button(QMessageBox::Yes)->setText(tr("Leave"));
	leavebox->button(QMessageBox::No)->setText(tr("Stay"));
	leavebox->setDefaultButton(QMessageBox::No);
	connect(leavebox, &QMessageBox::finished, this, [this](int result) {
		if(result == QMessageBox::Yes) {
			m_doc->client()->disconnectFromServer();
		}
	});

	if(m_doc->client()->uploadQueueBytes() > 0 || m_doc->isStreamingReset()) {
		leavebox->setIcon(QMessageBox::Warning);
		leavebox->setInformativeText(tr("There is still unsent data! Please wait until transmission completes!"));
	}

	utils::showMessageBox(leavebox);
}

// clang-format on
#ifndef __EMSCRIPTEN__
void MainWindow::checkForUpdates()
{
	dialogs::StartDialog *dlg =
		showStartDialogOnPage(int(dialogs::StartDialog::Entry::Welcome));
	dlg->checkForUpdates();
}
#endif

void MainWindow::reportAbuse()
{
	dialogs::AbuseReportDialog *dlg = new dialogs::AbuseReportDialog(this);
	dlg->setAttribute(Qt::WA_DeleteOnClose);

	dlg->setSessionInfo(QString(), QString(), m_doc->sessionTitle());

	const canvas::UserListModel *userlist = m_doc->canvas()->userlist();
	for(const auto &u : userlist->users()) {
		if(u.isOnline && u.id != m_doc->canvas()->localUserId())
			dlg->addUser(u.id, u.name);
	}

	connect(dlg, &dialogs::AbuseReportDialog::accepted, this, [this, dlg]() {
		m_doc->sendAbuseReport(dlg->userId(), dlg->message());
	});

	utils::showWindow(dlg, shouldShowDialogMaximized());
}

void MainWindow::tryToGainOp()
{
	utils::getInputPassword(
		this, tr("Become Operator"), tr("Enter operator password"), QString(),
		[this](const QString &opword) {
			if(!opword.isEmpty()) {
				m_doc->sendOpword(opword);
			}
		});
}

void MainWindow::resetSession()
{
	utils::ScopedOverrideCursor waitCursor;
	dialogs::ResetDialog *dlg = new dialogs::ResetDialog(
		m_doc->canvas()->paintEngine(), m_singleSession, this);
	utils::makeModal(dlg);
	dlg->setAttribute(Qt::WA_DeleteOnClose);

#ifndef SINGLE_MAIN_WINDOW
	// It's always possible to create a new document from a snapshot
	connect(dlg, &dialogs::ResetDialog::newSelected, this, [dlg]() {
		MainWindow *w = new MainWindow(false);
		w->m_doc->sendResetSession(
			dlg->getResetImage(w->m_doc->isCompatibilityMode()));
		dlg->deleteLater();
	});
#endif

	// Session resetting is available only to session operators that aren't
	// running an outdated client.
	if(m_doc->isMinorIncompatibility()) {
		dlg->setReset(dialogs::ResetDialog::Reset::DisabledIncompatible);
	} else if(!m_doc->canvas()->aclState()->amOperator()) {
		dlg->setReset(dialogs::ResetDialog::Reset::DisabledNotOp);
	} else {
		connect(dlg, &dialogs::ResetDialog::resetSelected, this, [this, dlg]() {
			utils::ScopedOverrideCursor innerWaitCursor;
			canvas::CanvasModel *canvas = m_doc->canvas();
			if(canvas->aclState()->amOperator()) {
				if(dlg->isExternalResetImage()) {
					// The user picked an external file to reset to, clear the
					// save file path so they don't accidentally overwrite it.
					m_doc->clearPaths();
				}
				net::MessageList snapshot =
					dlg->getResetImage(m_doc->isCompatibilityMode());
				canvas->amendSnapshotMetadata(
					snapshot, true,
					m_doc->isCompatibilityMode()
						? DP_ACL_STATE_RESET_IMAGE_SESSION_RESET_COMPAT_FLAGS
						: DP_ACL_STATE_RESET_IMAGE_SESSION_RESET_FLAGS);
				m_doc->sendResetSession(snapshot, dlg->getResetImageType());
			}
			dlg->deleteLater();
		});
	}

	utils::showWindow(dlg, shouldShowDialogMaximized());
}

void MainWindow::terminateSession()
{
	// When hosting on the builtin server, terminating the session isn't done
	// through mod commands, it's a matter of leaving and stopping the server.
	if(m_doc->client()->isBuiltin()) {
		leave();
	} else {
		QInputDialog *dlg = new QInputDialog(this);
		dlg->setInputMode(QInputDialog::TextInput);
		dlg->setAttribute(Qt::WA_DeleteOnClose);
		dlg->setWindowTitle(tr("Terminate session"));
		dlg->setLabelText(tr("Reason:"));
		dlg->setOkButtonText(tr("Terminate"));
#ifndef SINGLE_MAIN_WINDOW
		dlg->setWindowModality(Qt::WindowModal);
#endif
		connect(
			dlg, &QInputDialog::textValueSelected, m_doc,
			&Document::sendTerminateSession);
		dlg->show();
	}
}

void MainWindow::joinSession(
	const QUrl &url, const QString &autoRecordFile, int connectStrategy)
{
	questionWindowReplacement(
		tr("Join Session"),
		tr("You're about to connect to a new session and close this window."),
		[this, url, autoRecordFile, connectStrategy](bool ok) {
			if(ok) {
				connectToSession(url, autoRecordFile, connectStrategy, false);
			}
		});
}

void MainWindow::reconnectToSession(bool forceSameWindow)
{
	const net::Client *client = m_doc->client();
	connectToSession(
		client->sessionUrl(true), QString(), client->reconnectStrategy(),
		forceSameWindow);
}

void MainWindow::connectToSession(
	const QUrl &url, const QString &autoRecordFile, int connectStrategy,
	bool forceSameWindow)
{
	m_canvasView->hideDisconnectedWarning();

	if(!forceSameWindow && !canReplace()) {
		m_doc->clearReconnectState();
		prepareWindowReplacement();

		QStringList args;
		QVector<QPair<QString, QString>> envVars;
		args.reserve(8);
		args.append(QStringLiteral("--no-restore-window-position"));
		if(m_singleSession) {
			args.append(QStringLiteral("--single-session"));
		}
		args.append(QStringLiteral("--join"));

		QString username = url.userName();
		QString password = url.password();
		if(username.isEmpty() && password.isEmpty()) {
			args.append(url.toString(QUrl::FullyEncoded));
		} else {
			QUrl joinUrl = url;
			joinUrl.setUserInfo(QString());
			args.append(joinUrl.toString(QUrl::FullyEncoded));
			envVars.append({QStringLiteral("DRAWPILE_JOIN_USER"), username});
			envVars.append({QStringLiteral("DRAWPILE_JOIN_PASS"), password});
		}

		if(!autoRecordFile.isEmpty()) {
			args.append(QStringLiteral("--auto-record"));
			args.append(autoRecordFile);
		}

		if(connectStrategy != 0) {
			args.append(QStringLiteral("--connect-strategy"));
			args.append(net::connectStrategyToString(connectStrategy));
		}

		bool newProcessStarted = dpApp().runInNewProcess(args, envVars);
		if(newProcessStarted) {
			emit windowReplacementFailed(nullptr);
		} else {
			createNewWindow(
				[this, url, autoRecordFile, connectStrategy](MainWindow *win) {
					if(m_singleSession) {
						win->m_doc->client()->setSessionUrl(url);
					}
					win->connectToSession(
						url, autoRecordFile, connectStrategy, true);
				});
		}
		return;
	}

	QString autoJoinId = net::extractAutoJoinIdFromUrl(url);
	net::LoginHandler *login = new net::LoginHandler(
		QSharedPointer<const net::LoginHostParams>(nullptr), autoJoinId, url, 0,
		QStringList(), QJsonObject(), this);

	dialogs::LoginDialog *dlg =
		new dialogs::LoginDialog(login, getStartDialogOrThis());
	connect(
		m_doc, &Document::catchupProgress, dlg,
		&dialogs::LoginDialog::catchupProgress);
	connect(
		m_doc, &Document::serverLoggedIn, dlg,
		&dialogs::LoginDialog::onLoginDone);
	connect(
		dlg, &dialogs::LoginDialog::destroyed, this,
		&MainWindow::showCompatibilityModeWarning);
	m_canvasView->connectLoginDialog(m_doc, dlg);

	m_doc->setReconnectStatePrevious(
		m_dockLayers->currentId(), m_dockTimeline->currentTrackId(),
		m_dockTimeline->currentFrame());

	dlg->show();
	m_doc->setRecordOnConnect(autoRecordFile);
	config::Config *cfg = dpAppConfig();
	m_doc->setProjectRecordOnConnect(cfg->getAutoRecordJoin());
	m_doc->connectToServer(
		cfg->getServerTimeout(), cfg->getNetworkProxyMode(),
		net::resolveConnectStrategy(
			connectStrategy, net::defaultConnectStrategy()),
		login, false);
}

void MainWindow::onServerConnected()
{
	// Enable connection related actions
	emit hostSessionEnabled(false);
	getAction("leavesession")->setEnabled(true);
	getAction("sessionsettings")->setEnabled(true);
	if(m_singleSession) {
		getAction("joinsession")->setEnabled(false);
	}

	// Disable UI until login completes
	m_canvasView->viewWidget()->setEnabled(false);
	setDrawingToolsEnabled(false);
}
// clang-format off

void MainWindow::onServerDisconnected(
	const QString &message, const QString &errorcode, bool localDisconnect,
	bool anyMessageReceived)
{
	canvas::CanvasModel *canvas = m_doc->canvas();
	emit hostSessionEnabled(canvas != nullptr);
#ifdef DP_HAVE_BUILTIN_SERVER
	if(canvas) {
		canvas->paintEngine()->setServer(nullptr);
	}
#endif

	getAction("invitesession")->setEnabled(false);
	getAction("leavesession")->setEnabled(false);
	getAction("sessionsettings")->setEnabled(false);
	getAction("reportabuse")->setEnabled(false);
	getAction("terminatesession")->setEnabled(false);
	if(m_singleSession) {
		getAction("joinsession")->setEnabled(true);
	}
	m_admintools->setEnabled(false);
	m_sessionSettings->close();

	// Re-enable UI
	m_canvasView->viewWidget()->setEnabled(true);
	setDrawingToolsEnabled(true);

	// Display login error if not yet logged in
	if(!m_doc->client()->isLoggedIn() && !localDisconnect &&
	   m_lastDisconnectNotificationTimer.hasExpired()) {
		QString name = QStringLiteral("disconnectederrormessagebox");
		QMessageBox *msgbox = findChild<QMessageBox *>(name);
		if(!msgbox) {
			QString title;
			QString description;
			if(anyMessageReceived) {
				title = tr("Disconnected");
				description = tr("You've been disconnected from the server.");
			} else {
				title = tr("Connection Failed");
				description =
					tr("Could not establish a connection to the server.");
#ifdef __EMSCRIPTEN__
				browser::intuitFailedConnectionReason(
					description, m_doc->client()->connectionUrl());
#endif
			}

			msgbox =
				utils::showWarning(getStartDialogOrThis(), title, description);
			msgbox->setObjectName(name);
		}

		if(msgbox->informativeText().isEmpty() && !message.isEmpty()) {
			msgbox->setInformativeText(message);
		}

		if(errorcode == "SESSIONIDINUSE") {
			// We tried to host a session using with a vanity ID, but that
			// ID was taken. Show a button for quickly joining that session instead
			msgbox->setInformativeText(msgbox->informativeText() + "\n" + tr("Would you like to join the session instead?"));

			QAbstractButton *joinbutton = msgbox->addButton(tr("Join"), QMessageBox::YesRole);

			msgbox->removeButton(msgbox->button(QMessageBox::Ok));
			msgbox->addButton(QMessageBox::Cancel);

			QUrl url = m_doc->client()->sessionUrl(true);

			connect(joinbutton, &QAbstractButton::clicked, this, [this, url]() {
				connectToSession(url, QString(), m_doc->client()->reconnectStrategy(), false);
			});

		}

		msgbox->open();
	}

	// If logged in but disconnected unexpectedly, show notification bar.
	// Always show it in single-session mode, reconnecting is the only recourse.
	if(m_singleSession || (m_doc->client()->isLoggedIn() && !localDisconnect)) {
		QString notif = message.isEmpty()
				? tr("You've been disconnected from the session.")
				: tr("Disconnected: %1").arg(message);
		m_canvasView->showDisconnectedWarning(notif, m_singleSession);
		if(m_lastDisconnectNotificationTimer.hasExpired()) {
			dpApp().notifications()->trigger(
				this, notification::Event::Disconnect, notif);
			m_lastDisconnectNotificationTimer.setRemainingTime(2000);
		}
	}

#ifndef __EMSCRIPTEN__
	if(m_exitAction != RUNNING) {
		m_exitAction = RUNNING;
		QTimer::singleShot(100, this, &QMainWindow::close);
	}
#endif
}

// clang-format on
void MainWindow::onServerDisconnectedAgain(
	const QString &message, const QString &errorcode)
{
	Q_UNUSED(errorcode);
	if(!message.isEmpty()) {
		QString name = QStringLiteral("disconnectederrormessagebox");
		QMessageBox *msgbox = findChild<QMessageBox *>(name);
		if(msgbox) {
			if(msgbox->informativeText().length() < message.length()) {
				msgbox->setInformativeText(message);
			}
		}
	}
}

void MainWindow::onCompatibilityModeChanged(bool compatibilityMode)
{
	getAction("lightnesstoalphaarea")->setEnabled(!compatibilityMode);
	getAction("darknesstoalphaarea")->setEnabled(!compatibilityMode);
	QAction *maskselection = getAction("maskselection");
	maskselection->setEnabled(!compatibilityMode);
	maskselection->setChecked(
		!compatibilityMode && m_doc->toolCtrl()->isSelectionMaskingEnabled());
}
// clang-format off

/**
 * Server connection established and login successfull
 */
void MainWindow::onServerLogin(bool join, const QString &joinPassword)
{
	m_initialCatchup = join;
	net::Client *client = m_doc->client();
	m_netstatus->loggedIn(client->sessionUrl(), joinPassword);
	m_netstatus->setSecurityLevel(
		client->securityLevel(), client->hostCertificate(),
		client->isSelfSignedCertificate());
	m_canvasView->viewWidget()->setEnabled(true);
	m_canvasView->hideDisconnectedWarning();
	m_sessionSettings->setPersistenceEnabled(client->serverSuppotsPersistence());
	m_sessionSettings->setBanImpExEnabled(
		client->isModerator(), client->serverSupportsCryptBanImpEx(),
		client->serverSupportsModBanImpEx());
	m_sessionSettings->setAutoResetEnabled(client->sessionSupportsAutoReset());
	m_sessionSettings->setAuthenticated(client->isAuthenticated());
	setDrawingToolsEnabled(true);
	getAction("terminatesession")->setEnabled(
		client->isModerator() || client->isBuiltin());
	onOperatorModeChange(m_doc->canvas()->aclState()->amOperator());
	getAction("reportabuse")->setEnabled(client->serverSupportsReports());
	getAction("invitesession")->setEnabled(true);
	if(m_chatbox->isCollapsed()) {
		getAction("togglechat")->trigger();
	}
	if(!join && dpAppConfig()->getShowInviteDialogOnHost()) {
		invite();
	}
}

// clang-format on
void MainWindow::triggerUpdateLockState()
{
	if(!m_lockStateUpdatePending) {
		m_lockStateUpdatePending = true;
		emit lockStateUpdateRequested();
	}
}

void MainWindow::triggerUpdateLockStateOnSelectionChange()
{
	if(m_dockToolSettings->currentToolRequiresSelection()) {
		triggerUpdateLockState();
	}
}

namespace {
struct ReasonSetter {
	using Reason = view::Lock::Reason;
	QFlags<Reason> allReasons = Reason::None;
	QFlags<Reason> activeReasons = Reason::None;

	void setReason(Reason reason, bool active = true)
	{
		allReasons.setFlag(reason);
		if(active) {
			activeReasons.setFlag(reason);
		}
	}

	void setReasons(QFlags<Reason> reasons, bool active = true)
	{
		allReasons |= reasons;
		if(active) {
			activeReasons |= reasons;
		}
	}
};
}

void MainWindow::updateLockState()
{
	using Reason = view::Lock::Reason;
	ReasonSetter reasons;
	canvas::CanvasModel *canvas = m_doc->canvas();
	canvas::AclState *aclState = canvas ? canvas->aclState() : nullptr;

	if(m_doc->isSessionOutOfSpace()) {
		reasons.setReason(Reason::OutOfSpace);
	}

	if(aclState && aclState->isResetLocked()) {
		reasons.setReason(Reason::Reset);
	}

	bool sessionLocked = aclState && aclState->isSessionLocked();
	getAction("locksession")->setChecked(sessionLocked);
	if(!m_notificationsMuted) {
		if(sessionLocked && !m_wasSessionLocked) {
			dpApp().notifications()->trigger(
				this, notification::Event::Locked, tr("Canvas locked"));
		} else if(!sessionLocked && m_wasSessionLocked) {
			dpApp().notifications()->trigger(
				this, notification::Event::Unlocked, tr("Canvas unlocked"));
		}
	}
	m_wasSessionLocked = sessionLocked;

	bool affectsCanvas = m_dockToolSettings->currentToolAffectsCanvas();
	if(sessionLocked) {
		reasons.setReason(Reason::Canvas, affectsCanvas);
		if(m_doc->isPreparingReset()) {
			reasons.setReason(Reason::Reset, affectsCanvas);
		}
	}

	if(aclState && aclState->isLocked(aclState->localUserId())) {
		reasons.setReason(Reason::User, affectsCanvas);
	}

	bool affectsLayer = m_dockToolSettings->currentToolAffectsLayer();
	reasons.setReasons(m_dockLayers->currentLayerLock(), affectsLayer);

	if(m_dockToolSettings->currentToolRequiresFillSource()) {
		reasons.setReasons(m_dockLayers->currentFillSourceLock());
	}

	if(m_dockToolSettings->currentToolRequiresSelection() &&
	   (!canvas || !canvas->selection()->isValid())) {
		reasons.setReason(Reason::NoSelection);
	}

	if(m_dockToolSettings->isCurrentToolLocked()) {
		reasons.setReason(Reason::Tool);
	}

	if(m_projectPlaybackDialog && m_projectPlaybackDialog->isInProgress()) {
		reasons.setReason(Reason::Playback);
	}

	if(m_viewLock->updateReasons(
		   reasons.activeReasons, reasons.allReasons,
		   int(canvas ? canvas->paintEngine()->viewMode()
					  : DP_VIEW_MODE_NORMAL),
		   aclState && aclState->amOperator(),
		   !parentalcontrols::isLayerUncensoringBlocked())) {
	}

	m_lockStateUpdatePending = false;
}
// clang-format off

void MainWindow::onNsfmChanged(bool nsfm)
{
	if(nsfm && parentalcontrols::level() >= parentalcontrols::Level::Restricted) {
		m_doc->client()->disconnectFromServer();
		showErrorMessage(tr("Session blocked by parental controls"));
	}
}

void MainWindow::onOperatorModeChange(bool op)
{
	m_admintools->setEnabled(op);
	m_serverLogDialog->setOperatorMode(op);
	getAction("gainop")->setEnabled(!op && m_doc->isSessionOpword());
	getAction("sessionundodepthlimit")->setEnabled(op);
}

void MainWindow::onFeatureAccessChange(DP_Feature feature, bool canUse)
{
	switch(feature) {
	case DP_FEATURE_PUT_IMAGE:
		m_dockToolSettings->fillSettings()->setFeatureAccess(canUse);
		m_dockToolSettings->lassoFillSettings()->setFeatureAccess(canUse);
		m_dockToolSettings->gradientSettings()->setFeatureAccess(canUse);
		m_dockToolSettings->liquifySettings()->setFeatureAccess(canUse);
		break;
	case DP_FEATURE_LASER:
		m_dockToolSettings->laserPointerSettings()->setFeatureAccess(canUse);
		break;
	case DP_FEATURE_SLOW_BRUSH:
		m_dockToolSettings->brushSettings()->setSlowModesAllowed(canUse);
		break;
	case DP_FEATURE_TIMELINE:
		m_dockTimeline->setFeatureAccess(canUse);
		break;
	case DP_FEATURE_MYPAINT:
		m_dockToolSettings->brushSettings()->setMyPaintAllowed(canUse);
		break;
	default: break;
	}
	triggerUpdateLockState();
}

// clang-format on
void MainWindow::onFeatureLimitChanged(DP_FeatureLimit featureLimit, int value)
{
	switch(featureLimit) {
	case DP_FEATURE_LIMIT_BRUSH_SIZE:
		m_dockToolSettings->brushSettings()->setBrushSizeLimit(value);
		m_doc->toolCtrl()->setBrushSizeLimit(value);
		break;
	default:
		break;
	}
}
// clang-format off

void MainWindow::onUndoDepthLimitSet(int undoDepthLimit)
{
	QAction *action = getAction("sessionundodepthlimit");
	action->setProperty("undodepthlimit", undoDepthLimit);
	action->setText(tr("Undo Limit... (%1)").arg(undoDepthLimit));
	action->setStatusTip(tr("Change the session's undo limit, current limit is %1.").arg(undoDepthLimit));
}

// clang-format on
#ifndef __EMSCRIPTEN__
void MainWindow::exit()
{
	if(windowState().testFlag(Qt::WindowFullScreen)) {
		toggleFullscreen();
	}
	if(!m_hiddenDockState.isEmpty()) {
		setDocksHidden(false);
	}
	QApplication::processEvents();
	saveSplitterState();
	saveWindowState();

	canvas::CanvasModel *canvas = m_doc->canvas();
	if(canvas) {
		canvas->discardProjectRecording();
	}

	deleteLater();
}
#endif

void MainWindow::showErrorMessage(const QString &message)
{
	showErrorMessageWithDetails(message, QString{});
}
// clang-format off

/**
 * @param message error message
 * @param details error details
 */
void MainWindow::showErrorMessageWithDetails(const QString &message, const QString &details)
{
	if(!message.isEmpty()) {
		utils::showWarning(this, tr("Error"), message, details);
	}
}

// clang-format on
void MainWindow::showElapsedStatusMessage(
	const QString &message, qint64 elapsedMsec)
{
	qint64 minutes = elapsedMsec / 60000LL;
	qint64 seconds = elapsedMsec / 1000LL - minutes * 60LL;
	qint64 milliseconds = elapsedMsec % 1000LL;
	m_viewStatusBar->showMessage(
		message.arg(minutes, 2, 10, QChar('0'))
			.arg(seconds, 2, 10, QChar('0'))
			.arg(milliseconds, 3, 10, QChar('0')),
		4000);
}

void MainWindow::showLoadResultMessage(DP_LoadResult result)
{
	if(result != DP_LOAD_RESULT_SUCCESS) {
		QString message = impex::getLoadResultMessage(result);
		if(impex::shouldIncludeLoadResultDpError(result)) {
			showErrorMessageWithDetails(message, DP_error());
		} else {
			showErrorMessage(message);
		}
	}
}

void MainWindow::showResetImageTooLargeErrorMessage(int maxSize, bool autoReset)
{
	if(autoReset) {
		m_doc->sendLockSession(true);
	}
	QString message =
		autoReset
			? tr("Your canvas contains too much data, the server limit is %1 "
				 "MB. Merge or delete some layers to simplify the canvas.")
			: tr("The canvas you tried to reset to contains too much data, the "
				 "server limit is %1 MB.");
	utils::showWarning(
		this, tr("Reset image too large"),
		message.arg(maxSize / double(1024 * 1024), 0, 'f', 2));
}

void MainWindow::setShowAnnotations(bool show)
{
	m_canvasView->setShowAnnotations(show);
	m_dockToolSettings->annotationSettings()->setAnnotationsShown(show);
	m_doc->setAnnotationsShown(show);
	triggerUpdateLockState();
}

void MainWindow::setShowLaserTrails(bool show)
{
	m_canvasView->setShowLaserTrails(show);
	m_dockToolSettings->laserPointerSettings()->setLaserTrailsShown(show);
	triggerUpdateLockState();
}
// clang-format off

/**
 * @brief Enter/leave fullscreen mode
 *
 * Window position and configuration is saved when entering fullscreen mode
 * and restored when leaving. On Android, the window is always fullscreen.
 */
void MainWindow::toggleFullscreen()
{
#if defined(__EMSCRIPTEN__)
	browser::toggleFullscreen();
#elif !defined(SINGLE_MAIN_WINDOW)
	if(windowState().testFlag(Qt::WindowFullScreen)==false) {
		// Save windowed mode state. On macOS, full screen may be triggered
		// behind our backs by the system, so we don't do it for consistency.
#	ifndef Q_OS_MACOS
		m_fullscreenOldGeometry = geometry();
		m_fullscreenOldMaximized = isMaximized();
#	endif
		showFullScreen();
	} else {
		// Restore old state, or just maximize on macOS.
#	ifdef Q_OS_MACOS
		showMaximized();
#	else
		if(m_fullscreenOldMaximized) {
			showMaximized();
		} else {
			showNormal();
			setGeometry(m_fullscreenOldGeometry);
		}
#	endif
	}
#endif
}

void MainWindow::setFreezeDocks(bool freeze)
{
	const auto features = QDockWidget::DockWidgetClosable
		| QDockWidget::DockWidgetMovable
		| QDockWidget::DockWidgetFloatable;

	for(auto *dw : findChildren<QDockWidget*>(QString(), Qt::FindDirectChildrenOnly)) {
		if(freeze)
			dw->setFeatures(dw->features() & ~features);
		else
			dw->setFeatures(dw->features() | features);
	}

	for(QToolBar *tb : findChildren<QToolBar*>(QString(), Qt::FindDirectChildrenOnly)) {
		tb->setMovable(!freeze);
	}

	finishArrangingDocks()->setEnabled(!freeze);
}

// clang-format on
void MainWindow::setDocksHidden(bool hidden)
{
	finishArrangingDocks()->setEnabled(!hidden);
	keepCanvasPosition([this, hidden] {
		m_viewStatusBar->setHidden(hidden);
		QScopedValueRollback<bool> rollback(m_restoringDockState, true);
		if(hidden) {
			m_hiddenDockState = saveState();
			for(QWidget *w : findChildren<QWidget *>(
					QString(), Qt::FindDirectChildrenOnly)) {
				bool shouldHide =
					w->isVisible() &&
					(w->inherits("QDockWidget") || w->inherits("QToolBar"));
				if(shouldHide) {
					w->hide();
				}
			}
			// Force recalculation of the central widget's position. Otherwise
			// this will happen lazily on the next repaint and we can't scroll
			// properly. Doing it this way is clearly a hack, but I can't figure
			// out another way to do it that doesn't introduce flicker or the
			// window resizing.
			restoreState(saveState());
		} else if(!m_hiddenDockState.isEmpty()) {
			restoreState(m_hiddenDockState);
			m_hiddenDockState.clear();
		}
	});
	m_dockToggles->setDisabled(hidden);
}

void MainWindow::setDockArrangeMode(bool arrange)
{
	for(docks::DockBase *dw : findChildren<docks::DockBase *>(
			QString(), Qt::FindDirectChildrenOnly)) {
		dw->setArrangeMode(arrange);
	}
}

QAction *MainWindow::finishArrangingDocks()
{
	QAction *arrangeDocks = getAction("arrangedocks");
	if(arrangeDocks->isChecked()) {
		bool enabled = arrangeDocks->isEnabled();
		if(!enabled) {
			arrangeDocks->setEnabled(true);
		}
		arrangeDocks->trigger();
		if(!enabled) {
			arrangeDocks->setEnabled(false);
		}
	}
	return arrangeDocks;
}

void MainWindow::updateSideTabDocks()
{
	if(m_smallScreenMode || getAction("sidetabdocks")->isChecked()) {
		setDockOptions(dockOptions() | QMainWindow::VerticalTabs);
	} else {
		setDockOptions(dockOptions() & ~QMainWindow::VerticalTabs);
	}
}

void MainWindow::handleHudAction(
	const HudAction &action, const QPoint &globalPos)
{
	switch(action.type) {
	case HudAction::Type::None:
		return;
	case HudAction::Type::ToggleBrush:
	case HudAction::Type::ToggleTimeline:
	case HudAction::Type::ToggleLayer:
	case HudAction::Type::ToggleChat:
		handleToggleAction(action);
		return;
	case HudAction::Type::TriggerAction:
		if(action.action) {
			QTimer::singleShot(0, action.action, &QAction::trigger);
		} else {
			qWarning("handleHudAction: triggered action is null!");
		}
		return;
	case HudAction::Type::TriggerMenu:
		if(action.menu) {
			QTimer::singleShot(0, action.menu, [action, globalPos] {
				action.menu->popup(globalPos);
			});
		} else {
			qWarning("handleHudAction: triggered menu is null!");
		}
		return;
	}
	qWarning("Unknown hud action type %d", int(action.type));
}

void MainWindow::handleToggleAction(const HudAction &action)
{
	utils::ScopedUpdateDisabler disabler(this);
	QScopedValueRollback<bool> rollback(m_updatingInterfaceMode, true);
	keepCanvasPosition([this, action] {
		if(!m_dockToggles->isEnabled()) {
			getAction("hidedocks")->toggle();
		}

		m_viewStatusBar->hide();

		QPair<QWidget *, HudAction::Type> dockActions[] = {
			{m_dockToolSettings, HudAction::Type::ToggleBrush},
			{m_dockBrushPalette, HudAction::Type::ToggleBrush},
			{m_dockTimeline, HudAction::Type::ToggleTimeline},
			{m_dockOnionSkins, HudAction::Type::ToggleTimeline},
			{m_dockNavigator, HudAction::Type::None},
			{m_dockColorSpinner, HudAction::Type::ToggleLayer},
			{m_dockColorSliders, HudAction::Type::ToggleLayer},
			{m_dockColorPalette, HudAction::Type::ToggleLayer},
			{m_dockColorCircle, HudAction::Type::ToggleLayer},
			{m_dockReference, HudAction::Type::ToggleLayer},
			{m_dockLayers, HudAction::Type::ToggleLayer},
			{m_chatbox, HudAction::Type::ToggleChat},
		};
		QVector<QWidget *> docksToShow;

		HudAction::Type type = action.type;
		for(const QPair<QWidget *, HudAction::Type> &p : dockActions) {
			QWidget *dock = p.first;
			bool isActivated =
				type != HudAction::Type::None && type == p.second;
			bool isVisible = dock->isVisible();
			dock->hide();
			bool visible = isActivated ? !isVisible : false;
			if(visible) {
				docksToShow.append(dock);
			}
		}

		for(QWidget *dock : docksToShow) {
			dock->show();
		}
		m_viewStatusBar->setVisible(docksToShow.isEmpty());

		bool chatVisible = m_chatbox->isVisible();
		QAction *togglechat = getAction("togglechat");
		QSignalBlocker blocker{togglechat};
		togglechat->setChecked(chatVisible);
		if(chatVisible) {
			int h = height();
			int top = h / 2;
			m_splitter->setSizes({top, h - top});
		} else {
			m_canvasView->viewWidget()->setFocus();
		}

		// It's ridiculous how hard resizeDocks() resists resizing the docks to
		// the size it's told to. Doing it several times seems to do the trick.
		for(int i = 0; i < 5; ++i) {
			QCoreApplication::processEvents();
			setDefaultDockSizes();
		}

		updateSmallScreenToolBarVisibility();
		refitWindow();
	});
}

void MainWindow::handleCanvasShortcutAction(const QString &name)
{
	QAction *action = searchAction(name);
	if(action) {
		action->trigger();
	} else {
		qWarning("Canvas shortcut action '%s' not found", qUtf8Printable(name));
	}
}

void MainWindow::handleTouchTapAction(int action)
{
	switch(action) {
	case int(view::TouchTapAction::Undo):
		getAction("undo")->trigger();
		break;
	case int(view::TouchTapAction::Redo):
		getAction("redo")->trigger();
		break;
	case int(view::TouchTapAction::HideDocks):
		getAction("hidedocks")->trigger();
		break;
	case int(view::TouchTapAction::ColorPicker):
		if(m_dockToolSettings->currentTool() == tools::Tool::PICKER) {
			m_dockToolSettings->setPreviousTool();
		} else {
			m_dockToolSettings->setTool(tools::Tool::PICKER);
		}
		break;
	case int(view::TouchTapAction::Eraser):
		if(m_dockToolSettings->currentTool() == tools::Tool::ERASER) {
			m_dockToolSettings->setPreviousTool();
		} else {
			m_dockToolSettings->setTool(tools::Tool::ERASER);
		}
		break;
	case int(view::TouchTapAction::EraseMode):
		getAction("currenterasemode")->trigger();
		break;
	case int(view::TouchTapAction::RecolorMode):
		getAction("currentrecolormode")->trigger();
		break;
	case int(view::TouchTapAction::MirrorCanvas):
		getAction(QStringLiteral("viewmirror"))->trigger();
		break;
	case int(view::TouchTapAction::FlipCanvas):
		getAction(QStringLiteral("viewflip"))->trigger();
		break;
	default:
		qWarning("Unknown tap action %d", action);
		break;
	}
}

void MainWindow::setNotificationsMuted(bool muted)
{
	m_notificationsMuted = muted;
}

void MainWindow::setToolState(int toolState)
{
	setDrawingToolsEnabled(toolState != int(tools::ToolState::Busy));
	m_toolStateNormal = toolState == int(tools::ToolState::Normal);
	updateSelectTransformActions();
}

/**
 * User selected a tool
 * @param tool action representing the tool
 */
void MainWindow::selectTool(QAction *tool)
{
	// Note. Actions must be in the same order in the enum and the group
	int idx = m_drawingtools->actions().indexOf(tool);
	Q_ASSERT(idx >= 0);
	Q_ASSERT(idx < int(tools::Tool::Type::_LASTTOOL));
	if(idx >= 0 && idx < int(tools::Tool::Type::_LASTTOOL)) {
		if(m_dockToolSettings->currentTool() == idx) {
			if(dpAppConfig()->getToolToggle())
				m_dockToolSettings->setPreviousTool();
			m_tempToolSwitchShortcut->reset();
		} else {
			m_dockToolSettings->setTool(tools::Tool::Type(idx));
			m_toolChangeTime.start();
		}
	}
}

// clang-format on
void MainWindow::updateTemporaryToolSwitch()
{
	config::Config *cfg = dpAppConfig();
	if(cfg->getTemporaryToolSwitch()) {
		m_temporaryToolSwitchMs = cfg->getTemporaryToolSwitchMs();
	} else {
		m_temporaryToolSwitchMs = -1;
	}
}
// clang-format off

/**
 * @brief Handle tool change
 * @param tool
 */
void MainWindow::toolChanged(tools::Tool::Type tool)
{
	QAction *toolaction = m_drawingtools->actions().at(int(tool));
	toolaction->setChecked(true);

	// When using the annotation tool, highlight all text boxes
	m_canvasView->setShowAnnotationBorders(tool==tools::Tool::ANNOTATION);

	// Show own user marker if laser pointer is selected.
	bool isLaserPointerSelected = tool == tools::Tool::LASERPOINTER;
	m_canvasView->setShowOwnUserMarker(isLaserPointerSelected);

	// Send pointer updates when using the laser pointer
	m_canvasView->setPointerTracking(
		isLaserPointerSelected &&
		m_dockToolSettings->laserPointerSettings()->pointerTracking());

	// Deselect annotation when tool changed
	if(tool != tools::Tool::ANNOTATION)
		m_doc->toolCtrl()->setActiveAnnotation(0);

	m_doc->toolCtrl()->setActiveTool(tool);
	triggerUpdateLockState();
}

// clang-format on
void MainWindow::updateFreehandToolButton(int brushMode)
{
	if(m_freehandButton) {
		QString iconName;
		QString toolTip;
		QString statusTip;
		switch(brushMode) {
		case tools::BrushSettings::EraseMode:
			iconName = QStringLiteral("drawpile_brusherase");
			toolTip = tr("Freehand (erase mode, click to reset)");
			statusTip = tr("Freehand brush tool (erase mode)");
			break;
		case tools::BrushSettings::AlphaLockMode:
			iconName = QStringLiteral("drawpile_brushlock");
			toolTip = tr("Freehand (alpha lock mode, click to reset)");
			statusTip = tr("Freehand brush tool (alpha lock mode)");
			break;
		case tools::BrushSettings::NormalMode:
			iconName = QStringLiteral("draw-brush");
			toolTip = m_freehandAction->toolTip();
			statusTip = m_freehandAction->statusTip();
			break;
		default:
			return; // Eraser slot active, don't mess with the icon.
		}
		m_freehandButton->setIcon(QIcon::fromTheme(iconName));
		m_freehandButton->setToolTip(toolTip);
		m_freehandButton->setStatusTip(statusTip);
	}
}

void MainWindow::handleFreehandToolButtonClicked()
{
	if(m_freehandButton) {
		QSignalBlocker blocker(m_freehandButton);
		if(m_dockToolSettings->currentTool() == tools::Tool::FREEHAND) {
			switch(m_dockToolSettings->brushSettings()->getBrushMode()) {
			case tools::BrushSettings::EraseMode:
			case tools::BrushSettings::AlphaLockMode:
				m_dockToolSettings->brushSettings()->resetBrushMode();
				m_freehandButton->setChecked(m_freehandAction->isChecked());
				return;
			default:
				break;
			}
		}
	}
	m_freehandAction->trigger();
}

void MainWindow::updateSelectTransformActions()
{
	canvas::CanvasModel *canvas = m_doc->canvas();
	canvas::TransformModel *transform = canvas ? canvas->transform() : nullptr;
	bool haveTransform = transform && transform->isTransformActive();
	bool haveLiquify = transform && transform->isLiquifyActive();
	bool haveCrop = canvas->hasCrop();
	bool canApplyTransform = haveTransform && transform->isDstQuadValid();
	bool canStampTransform = canApplyTransform && transform->isStampable();
	bool canStampLiquify = haveLiquify && transform->isStampable();
	bool haveSelection = m_toolStateNormal && !haveTransform && !haveLiquify &&
						 canvas && canvas->selection()->isValid();
	bool haveAnnotation =
		getAction("tooltext")->isChecked() &&
		m_dockToolSettings->annotationSettings()->selected() != 0;
	bool selectionEditActive = m_doc->toolCtrl()->isSelectionEditActive();
	bool compatibilityMode = m_doc->isCompatibilityMode();
	bool saveInProgress = m_doc->isSaveInProgress();

	QAction *copylayer = getAction(QStringLiteral("copylayer"));
	QAction *cutlayer = getAction(QStringLiteral("cutlayer"));
	cutlayer->setEnabled(
		haveCrop || haveSelection || canStampTransform || canStampLiquify);
	copylayer->setEnabled(
		haveCrop || haveSelection || canStampTransform || canStampLiquify);
	getAction("copyvisible")->setEnabled(haveSelection || haveCrop);
	getAction("copymerged")->setEnabled(haveSelection || haveCrop);
	getAction("paste")->setEnabled(!haveTransform && !haveLiquify);
	getAction("paste-centered")->setEnabled(!haveTransform && !haveLiquify);
	getAction("pastefile")->setEnabled(!haveTransform && !haveLiquify);
	QAction *stamp = getAction(QStringLiteral("stamp"));
	stamp->setEnabled(canStampTransform || canStampLiquify);
	if(haveTransform) {
		copylayer->setText(tr("Cop&y Transform"));
		cutlayer->setText(tr("Cu&t Transform"));
		stamp->setText(tr("&Stamp Transform"));
	} else if(haveLiquify) {
		copylayer->setText(tr("Cop&y Liquify"));
		cutlayer->setText(tr("Cu&t Liquify"));
		stamp->setText(tr("&Stamp Liquify"));
	} else {
		copylayer->setText(tr("Cop&y From Layer"));
		cutlayer->setText(tr("Cu&t From Layer"));
		stamp->setText(tr("&Stamp Transform/Liquify"));
	}
	getAction("cleararea")
		->setEnabled(haveSelection || haveAnnotation || haveCrop);
	getAction("selectall")->setEnabled(!haveTransform && !haveLiquify);
	getAction("selectnone")
		->setEnabled(haveSelection || canApplyTransform || haveLiquify);
	getAction("selectinvert")->setEnabled(haveSelection);
	getAction("selectlayerbounds")->setEnabled(!haveTransform && !haveLiquify);
	getAction("selectlayercontents")
		->setEnabled(!haveTransform && !haveLiquify);
	getAction("selectalter")
		->setEnabled(haveSelection && !haveTransform && !haveLiquify);
	getAction("fillfgarea")->setEnabled(haveSelection);
	getAction("recolorarea")->setEnabled(haveSelection);
	getAction("colorerasearea")->setEnabled(haveSelection);
	getAction("lightnesstoalphaarea")
		->setEnabled(haveSelection && !compatibilityMode);
	getAction("darknesstoalphaarea")
		->setEnabled(haveSelection && !compatibilityMode);
	QAction *selectcrop = getAction("selectcrop");
	selectcrop->setEnabled(haveSelection || haveTransform || haveCrop);
	if(haveTransform) {
		selectcrop->setText(tr("Cr&op canvas to transform…"));
	} else if(haveCrop) {
		selectcrop->setText(tr("Cr&op canvas…"));
	} else {
		selectcrop->setText(tr("Cr&op canvas to selection…"));
	}
#ifdef __EMSCRIPTEN__
	QAction *downloadSelection = getAction(QStringLiteral("downloadselection"));
	downloadSelection->setEnabled(
		(haveSelection || haveCrop) && !saveInProgress);
	downloadSelection->setText(
		haveCrop ? tr("Download Cropped…") : tr("Download Selection…"));
#else
	QAction *saveSelection = getAction(QStringLiteral("saveselection"));
	saveSelection->setEnabled((haveSelection || haveCrop) && !saveInProgress);
	saveSelection->setText(
		haveCrop ? tr("Export Cropped…") : tr("Export Selection..."));
#endif
	getAction("starttransform")->setEnabled(haveSelection && !haveCrop);
	getAction("starttransformmask")->setEnabled(haveSelection && !haveCrop);
	getAction(QStringLiteral("startliquify"))
		->setEnabled(haveSelection && !haveCrop);
	getAction("transformmirror")->setEnabled(haveTransform);
	getAction("transformflip")->setEnabled(haveTransform);
	getAction("transformrotatecw")->setEnabled(haveTransform);
	getAction("transformrotateccw")->setEnabled(haveTransform);
	getAction("transformshrinktoview")->setEnabled(haveTransform);
	getAction("showselectionmask")->setEnabled(!selectionEditActive);
	m_dockToolSettings->selectionSettings()->setActionsEnabled(haveSelection);
	m_dockToolSettings->gradientSettings()->setSelectionValid(haveSelection);

	getAction(QStringLiteral("cropuseselection"))
		->setEnabled(haveSelection && !haveTransform && !haveLiquify);
	getAction(QStringLiteral("cropuselayerbounds"))
		->setEnabled(!haveTransform && !haveLiquify);
	getAction(QStringLiteral("cropuseprevious"))
		->setEnabled(
			!haveTransform && !haveLiquify &&
			m_doc->toolCtrl()->cropTool()->hasPreviousCropArea());
	getAction(QStringLiteral("cropcopy"))->setEnabled(haveCrop);
	getAction(QStringLiteral("croppaste"))
		->setEnabled(!haveTransform && !haveLiquify);

	HudHandler::ActionBar actionBar = HudHandler::ActionBar::None;
	if(m_actionBarEnabled) {
		if(haveLiquify) {
			actionBar = HudHandler::ActionBar::Liquify;
		} else if(haveTransform) {
			actionBar = HudHandler::ActionBar::Transform;
		} else if(haveCrop) {
			actionBar = HudHandler::ActionBar::Crop;
		} else if(haveSelection) {
			actionBar = HudHandler::ActionBar::Selection;
		}
	}
	m_canvasView->hud()->setCurrentActionBar(actionBar);

	if(!haveSelection || haveTransform || haveLiquify) {
		dialogs::SelectionAlterDialog *dlg =
			findChild<dialogs::SelectionAlterDialog *>(
				QStringLiteral("selectionalterdialog"),
				Qt::FindDirectChildrenOnly);
		if(dlg) {
			dlg->deleteLater();
		}
	}
}

void MainWindow::updateSelectionMaskVisibility()
{
	bool showSelectionMask = getAction("showselectionmask")->isChecked();
	bool selectionEditActive = m_doc->toolCtrl()->isSelectionEditActive();
	emit selectionMaskVisibilityChanged(
		showSelectionMask || selectionEditActive);
	canvas::CanvasModel *canvas = m_doc->canvas();
	if(canvas) {
		canvas->paintEngine()->setShowSelectionMask(showSelectionMask);
	}
}

// clang-format off

void MainWindow::copyText()
{
	// Attempt to copy text if a text widget has focus
	QWidget *focus = QApplication::focusWidget();

	auto *textedit = qobject_cast<QTextEdit*>(focus);
	if(textedit)
		textedit->copy();
}

// clang-format on
void MainWindow::paste()
{
	canvas::CanvasModel *canvas = m_canvasView->canvas();
	if(!canvas || canvas->transform()->isActive()) {
		return;
	}

	utils::ScopedOverrideCursor waitCursor;
	const QMimeData *mimeData = io::clip::mimeData();

	if(io::clip::TransformState state =
		   io::clip::getTransformStateFrom(mimeData);
	   !state.isNull()) {

		QImage img = io::clip::getSourceImageFrom(mimeData);
		if(!img.isNull()) {
			m_dockToolSettings->startTransformPaste(
				state.srcBounds,
				img.convertToFormat(QImage::Format_ARGB32_Premultiplied),
				&state);
			return;
		}
	}

	if(QByteArray liquifyData = io::clip::getLiquifyDataFrom(mimeData);
	   !liquifyData.isEmpty()) {

		QImage img = io::clip::getSourceImageFrom(mimeData);
		if(!img.isNull()) {
			m_dockToolSettings->startLiquifyPaste(
				img.convertToFormat(QImage::Format_ARGB32_Premultiplied),
				liquifyData);
			return;
		}
	}

	QImage img = io::clip::getImageFrom(mimeData);
	if(!img.isNull()) {
		QPoint pastepos;
		bool pasteAtPos = false;

		// Get source position
		QByteArray srcpos = mimeData->data("x-drawpile/pastesrc");
		if(!srcpos.isNull()) {
			QList<QByteArray> pos = srcpos.split(',');
			if(pos.size() == 4) {
				bool ok1, ok2, ok3, ok4;
				pastepos = QPoint(pos.at(0).toInt(&ok1), pos.at(1).toInt(&ok2));
				qint64 pid = pos.at(2).toLongLong(&ok3);
				qulonglong doc = pos.at(3).toULongLong(&ok4);
				pasteAtPos = ok1 && ok2 && ok3 && ok4 &&
							 pid == qApp->applicationPid() &&
							 doc == m_doc->pasteId();
			}
		}

		// Paste-in-place if we're the source (same process, same document)
		if(pasteAtPos && m_canvasView->isPointVisible(pastepos)) {
			pasteImage(img, &pastepos, true);
		} else {
			pasteImage(img);
		}
		return;
	}

	if(pasteCropFrom(mimeData)) {
		return;
	}
}

void MainWindow::pasteCentered()
{
	canvas::CanvasModel *canvas = m_canvasView->canvas();
	if(!canvas || canvas->transform()->isActive()) {
		return;
	}

	utils::ScopedOverrideCursor waitCursor;
	const QMimeData *mimeData = io::clip::mimeData();
	QImage img = io::clip::getImageFrom(mimeData);
	if(!img.isNull()) {
		pasteImage(img, nullptr, true);
	}
}

void MainWindow::pasteFile()
{
	if(m_doc->checkPermission(DP_FEATURE_PUT_IMAGE)) {
		FileWrangler::ImageOpenFn imageOpenCompleted =
			[this](QImage &img, const QString &error) {
				if(img.isNull()) {
					showErrorMessage(
						//: %1 is an error message.
						tr("The image could not be loaded: %1.").arg(error));
				} else {
					utils::ScopedOverrideCursor waitCursor;
					pasteImage(img);
				}
			};
		FileWrangler(this).openPasteImage(imageOpenCompleted);
	}
}

void MainWindow::pasteFilePath(const QString &path)
{
	QGuiApplication::setOverrideCursor(Qt::WaitCursor);
	QImage img(path);
	if(img.isNull()) {
		QGuiApplication::restoreOverrideCursor();
		showErrorMessage(tr("The image could not be loaded"));
	} else {
		pasteImage(img);
		QGuiApplication::restoreOverrideCursor();
	}
}

void MainWindow::pasteImage(
	const QImage &image, const QPoint *point, bool force)
{
	canvas::CanvasModel *canvas = m_canvasView->canvas();
	if(canvas && !canvas->transform()->isActive() && !image.isNull() &&
	   !image.size().isEmpty()) {
		QRect srcBounds = canvas->getPasteBounds(
			image.size(), point ? *point : m_canvasView->viewCenterPoint(),
			force);
		if(!srcBounds.isEmpty() &&
		   m_doc->checkPermission(DP_FEATURE_PUT_IMAGE)) {
			m_dockToolSettings->startTransformPaste(
				srcBounds,
				image.convertToFormat(QImage::Format_ARGB32_Premultiplied));
		}
	}
}

void MainWindow::dropImage(const QImage &image)
{
	utils::ScopedOverrideCursor waitCursor;
	pasteImage(image);
}

void MainWindow::dropUrl(const QUrl &url)
{
	if(url.isLocalFile()) {
		QString path = url.toLocalFile();
		QString suffix = io::PathInfo(path).extension();
		if(suffix.compare(QStringLiteral("zip"), Qt::CaseInsensitive) == 0) {
			m_dockBrushPalette->importBrushesFrom(path);
		} else if(
			m_canvasView->canvas() &&
			!io::looksLikeCanvasReplacingSuffix(suffix)) {
			pasteFilePath(path);
		} else {
			questionOpenFileWindowReplacement([this, path](bool ok) {
				if(ok) {
					openPath(path);
				}
			});
		}
	}
}
// clang-format off

void MainWindow::clearOrDelete()
{
	// This slot is triggered in response to the 'Clear' action, which
	// which in turn can be triggered via the 'Delete' shortcut. In annotation
	// editing mode, the current selection may be an annotation, so we should delete
	// that instead of clearing out the canvas.
	QAction *annotationtool = getAction("tooltext");
	if(annotationtool->isChecked()) {
		const int a = m_dockToolSettings->annotationSettings()->selected();
		if(a>0) {
			net::Client *client = m_doc->client();
			uint8_t contextId = client->myId();
			net::Message messages[] = {
				net::makeUndoPointMessage(contextId),
				net::makeAnnotationDeleteMessage(contextId, a),
			};
			client->sendCommands(DP_ARRAY_LENGTH(messages), messages);
			return;
		}
	}

	// No annotation selected: clear seleted area as usual
	utils::ScopedOverrideCursor waitCursor;
	m_doc->clearArea();
}

// clang-format on
void MainWindow::resizeCanvas(int expandDirection)
{
	canvas::CanvasModel *canvas = m_doc->canvas();
	if(!canvas) {
		qWarning("resizeCanvas: no canvas!");
		return;
	}

	if(!m_doc->checkPermission(DP_FEATURE_RESIZE)) {
		return;
	}

	const QSize size = m_doc->canvas()->size();
	dialogs::ResizeDialog *dlg = new dialogs::ResizeDialog(
		size, getAction("expandup"), getAction("expandleft"),
		getAction("expandright"), getAction("expanddown"), this);

	connect(
		m_doc, &Document::compatibilityModeChanged, dlg,
		&dialogs::ResizeDialog::setCompatibilityMode);
	dlg->setCompatibilityMode(m_doc->isCompatibilityMode());

	canvas::PaintEngine *paintEngine = m_doc->canvas()->paintEngine();
	dlg->setBackgroundColor(paintEngine->historyBackgroundColor());
	dlg->setPreviewImage(
		paintEngine->renderPixmap().scaled(300, 300, Qt::KeepAspectRatio));
	dlg->setAttribute(Qt::WA_DeleteOnClose);

	if(const canvas::TransformModel *transform = canvas->transform();
	   transform->isActive()) {
		dlg->setBounds(
			transform->dstQuad().boundingRect().toAlignedRect(), false);
	} else if(canvas->hasCrop()) {
		dlg->setBounds(canvas->cropArea(), false);
	} else if(
		canvas::SelectionModel *sel = canvas->selection(); sel->isValid()) {
		dlg->setBounds(sel->bounds(), true);
	}

	dlg->initialExpand(expandDirection);

	connect(dlg, &QDialog::accepted, this, [this, dlg]() {
		if(m_doc->checkPermission(DP_FEATURE_RESIZE)) {
			if(m_doc->toolCtrl()->activeTool() == tools::Tool::CROP) {
				m_doc->toolCtrl()->cancelMultipartDrawing();
			}

			canvas::SelectionModel *sel = m_doc->canvas()->selection();
			if(sel->isValid() && sel->bounds().contains(dlg->newBounds())) {
				m_doc->selectNone(false);
			}

			dialogs::ResizeVector r = dlg->resizeVector();
			if(!r.isZero()) {
				m_doc->sendResizeCanvas(r.top, r.right, r.bottom, r.left);
			}
		}
	});
	utils::showWindow(dlg);
}
// clang-format off

void MainWindow::updateBackgroundActions()
{
	QAction *canvasBackground = getAction("canvas-background");
	QAction *setLocalBackground = getAction("set-local-background");
	QAction *clearLocalBackground = getAction("clear-local-background");
	canvas::CanvasModel *canvas = m_doc->canvas();
	if(canvas) {
		canvasBackground->setEnabled(true);
		setLocalBackground->setEnabled(true);

		canvas::PaintEngine *paintEngine = canvas->paintEngine();
		QColor sessionColor = paintEngine->historyBackgroundColor();
		canvasBackground->setIcon(utils::makeColorIcon(16, sessionColor));

		QColor localColor;
		if(paintEngine->localBackgroundColor(localColor)) {
			setLocalBackground->setIcon(utils::makeColorIcon(16, localColor));
			clearLocalBackground->setEnabled(true);
		} else {
			setLocalBackground->setIcon(QIcon{});
			clearLocalBackground->setEnabled(false);
		}
	} else {
		QIcon nullIcon = QIcon{};
		canvasBackground->setIcon(nullIcon);
		canvasBackground->setEnabled(false);
		setLocalBackground->setIcon(nullIcon);
		setLocalBackground->setEnabled(false);
		clearLocalBackground->setEnabled(false);
	}
}

// clang-format on
void MainWindow::changeCanvasBackground()
{
	if(m_doc->checkPermission(DP_FEATURE_BACKGROUND)) {
		color_widgets::ColorDialog *dlg = dialogs::newDeleteOnCloseColorDialog(
			m_doc->canvas()->paintEngine()->historyBackgroundColor(), this);
		dlg->setPreviewDisplayMode(color_widgets::ColorPreview::AllAlpha);
		connect(
			dlg, &color_widgets::ColorDialog::colorSelected, m_doc,
			&Document::sendCanvasBackground);
		utils::showWindow(dlg, shouldShowDialogMaximized());
	}
}

void MainWindow::changeLocalCanvasBackground()
{
	if(!m_doc->canvas()) {
		qWarning("changeLocalCanvasBackground: no canvas!");
		return;
	}

	canvas::PaintEngine *paintEngine = m_doc->canvas()->paintEngine();
	QColor color;
	if(!paintEngine->localBackgroundColor(color)) {
		color = paintEngine->historyBackgroundColor();
	}

	color_widgets::ColorDialog *dlg =
		dialogs::newDeleteOnCloseColorDialog(color, this);
	dlg->setPreviewDisplayMode(color_widgets::ColorPreview::AllAlpha);
	connect(
		dlg, &color_widgets::ColorDialog::colorSelected, paintEngine,
		&canvas::PaintEngine::setLocalBackgroundColor);
	utils::showWindow(dlg, shouldShowDialogMaximized());
}

void MainWindow::clearLocalCanvasBackground()
{
	if(!m_doc->canvas()) {
		qWarning("clearLocalCanvasBackground: no canvas!");
		return;
	}
	m_doc->canvas()->paintEngine()->clearLocalBackgroundColor();
}

void MainWindow::showLayoutsDialog()
{
	if(!m_smallScreenMode) {
		dialogs::LayoutsDialog *dlg = findChild<dialogs::LayoutsDialog *>(
			"layoutsdialog", Qt::FindDirectChildrenOnly);
		finishArrangingDocks();
		if(dlg) {
			dlg->setParent(getStartDialogOrThis());
		} else {
			dlg =
				new dialogs::LayoutsDialog{saveState(), getStartDialogOrThis()};
			dlg->setObjectName("layoutsdialog");
			dlg->setAttribute(Qt::WA_DeleteOnClose);
			connect(
				dlg, &dialogs::LayoutsDialog::applyState, this,
				[this](const QByteArray &state) {
					if(!m_smallScreenMode) {
						QScopedValueRollback<bool> updateRollback(
							m_updatingDockState, true);
						QScopedValueRollback<bool> restoreRollback(
							m_restoringDockState, true);
						m_intendedDockState = state;
						deactivateAllDocks();
						restoreState(state);
						refitWindow();
					}
				});
		}
		dlg->show();
		dlg->activateWindow();
		dlg->raise();
	}
}
// clang-format off

void MainWindow::showUserInfoDialog(int userId)
{
	for(auto *dlg : findChildren<dialogs::UserInfoDialog *>(QString(), Qt::FindDirectChildrenOnly)) {
		if(dlg->userId() == userId) {
			dlg->triggerUpdate();
			dlg->activateWindow();
			dlg->raise();
			return;
		}
	}

	canvas::User user;
	getUserById(userId, user);
	dialogs::UserInfoDialog *dlg = new dialogs::UserInfoDialog{user, this};
	dlg->setAttribute(Qt::WA_DeleteOnClose);
	connect(dlg, &dialogs::UserInfoDialog::requestUserInfo, this,
		&MainWindow::requestUserInfo);
	connect(m_doc->client(), &net::Client::userInfoReceived, dlg,
		&dialogs::UserInfoDialog::receiveUserInfo);
	dlg->triggerUpdate();
	dlg->show();
}

// clang-format on
void MainWindow::showAlterSelectionDialog()
{
	QString name = QStringLiteral("selectionalterdialog");
	dialogs::SelectionAlterDialog *dlg =
		findChild<dialogs::SelectionAlterDialog *>(
			name, Qt::FindDirectChildrenOnly);
	if(dlg) {
		dlg->activateWindow();
		dlg->raise();
	} else {
		dlg = new dialogs::SelectionAlterDialog(this);
		dlg->setAttribute(Qt::WA_DeleteOnClose);
		dlg->setWindowTitle(
			utils::scrubAccelerators(getAction("selectalter")->text()));
		connect(
			dlg, &dialogs::SelectionAlterDialog::alterSelectionRequested, this,
			&MainWindow::alterSelection, Qt::QueuedConnection);
		utils::showWindow(dlg);
	}
}

void MainWindow::alterSelection(
	int expand, int kernel, int feather, bool fromEdge)
{
	canvas::CanvasModel *canvas = m_doc->canvas();
	if(canvas) {
		SelectionAlteration *sa = new SelectionAlteration(
			canvas->paintEngine()->viewCanvasState(), m_doc->client()->myId(),
			canvas::CanvasModel::MAIN_SELECTION_ID, expand, kernel, feather,
			fromEdge);
		sa->setAutoDelete(true);
		connect(
			sa, &SelectionAlteration::success, m_doc, &Document::selectMask);

		QProgressDialog *progressDialog = new QProgressDialog(this);
		utils::makeModal(progressDialog, utils::Modality::Window);
		progressDialog->setRange(0, 0);
		progressDialog->setMinimumDuration(0);
		progressDialog->setLabelText(tr("Altering selection…"));
		connect(
			sa, &SelectionAlteration::success, progressDialog,
			&QProgressDialog::deleteLater);
		connect(
			sa, &SelectionAlteration::failure, progressDialog,
			&QProgressDialog::deleteLater);
		connect(
			progressDialog, &QProgressDialog::canceled, sa,
			&SelectionAlteration::cancel);
		progressDialog->show();

		QThreadPool::globalInstance()->start(sa);
	}
}


void MainWindow::selectionToCrop()
{
	canvas::CanvasModel *canvas = m_doc->canvas();
	if(canvas) {
		canvas::SelectionModel *sel = canvas->selection();
		if(sel) {
			useCropArea(sel->bounds());
		}
	}
}

void MainWindow::layerBoundsToCrop()
{
	QRect area = m_doc->selectedLayerBounds();
	if(area.isEmpty()) {
		canvas::CanvasModel *canvas = m_doc->canvas();
		if(canvas) {
			area = QRect(QPoint(0, 0), canvas->size());
		}
	}
	useCropArea(area);
}

void MainWindow::previousToCrop()
{
	useCropArea(m_doc->toolCtrl()->cropTool()->previousCropArea());
}

void MainWindow::useCropArea(QRect area)
{
	if(!area.isEmpty()) {
		m_dockToolSettings->setTool(tools::Tool::CROP);
		m_doc->toolCtrl()->cropTool()->setCropArea(area);
	}
}

void MainWindow::copyCrop()
{
	canvas::CanvasModel *canvas = m_canvasView->canvas();
	if(!canvas) {
		return;
	}

	QRect cropArea = canvas->cropArea();
	if(cropArea.isEmpty()) {
		return;
	}

	io::clip::EditableMimeData edit;
	edit.setCropArea(cropArea);
}

void MainWindow::pasteCrop()
{
	utils::ScopedOverrideCursor waitCursor;
	const QMimeData *mimeData = io::clip::mimeData();
	pasteCropFrom(mimeData);
}

bool MainWindow::pasteCropFrom(const QMimeData *mimeData)
{
	QRect cropArea = io::clip::getCropAreaFrom(mimeData);
	if(cropArea.isEmpty()) {
		return false;
	} else {
		useCropArea(cropArea);
		return true;
	}
}

void MainWindow::triggerCropAction(const QString &actionName, bool onCursor)
{
	m_doc->toolCtrl()->cancelDrawing();

	canvas::CanvasModel *canvas = m_doc->canvas();
	if(canvas && canvas->hasCrop()) {
		QAction *action;
		if(actionName.isEmpty()) {
			action = nullptr;
		} else {
			action = searchAction(actionName);
			if(!action) {
				qWarning(
					"Crop action '%s' not found", qUtf8Printable(actionName));
			}
		}

		if(action) {
			action->trigger();
		} else {
			m_dockToolSettings->cropSettings()->showCropMenu(
				m_canvasView->cropMenuGlobalPos(canvas->cropArea(), onCursor));
		}
	} else if(actionName.isEmpty()) {
		m_dockToolSettings->cropSettings()->showCropMenu(
			m_canvasView->cropMenuGlobalPos(QRect(), onCursor));
	}
}

void MainWindow::changeUndoDepthLimit()
{
	QAction *action = getAction("sessionundodepthlimit");
	bool ok;
	int previousUndoDepthLimit = action->property("undodepthlimit").toInt(&ok);

	dialogs::SessionUndoDepthLimitDialog *dlg =
		new dialogs::SessionUndoDepthLimitDialog(
			ok ? previousUndoDepthLimit : DP_DUMP_UNDO_DEPTH_LIMIT, this);
	dlg->setAttribute(Qt::WA_DeleteOnClose);
	connect(
		dlg, &dialogs::SessionUndoDepthLimitDialog::accepted, this,
		[this, previousUndoDepthLimit, dlg] {
			int undoDepthLimit = dlg->undoDepthLimit();
			if(undoDepthLimit != previousUndoDepthLimit) {
				m_doc->client()->sendMessage(
					net::makeUndoDepthMessage(
						m_doc->canvas()->localUserId(), undoDepthLimit));
			}
		});
	dlg->show();
}

void MainWindow::updateDevToolsActions()
{
	QAction *tabletEventLogAction = getAction("tableteventlog");
	tabletEventLogAction->setText(
		drawdance::EventLog::isOpen() ? tr("Stop Tablet Event Log")
									  : tr("Tablet Event Log..."));

	QAction *profileAction = getAction("profile");
	profileAction->setText(
		drawdance::Perf::isOpen() ? tr("Stop Profile") : tr("Profile..."));

	net::Client *client = m_doc->client();
	bool connected = client->isConnected();

	QAction *artificialLagAction =
		searchAction(QStringLiteral("artificiallag"));
	if(artificialLagAction) {
		artificialLagAction->setEnabled(connected);
		int artificialLagMs = client->artificialLagMs();
		artificialLagAction->setText(
			tr("Set Artificial Lag... (currently %1 ms)").arg(artificialLagMs));
	}

	QAction *artificialDisconnectAction = searchAction("artificialdisconnect");
	if(artificialDisconnectAction) {
		artificialDisconnectAction->setEnabled(connected);
	}
#ifndef __EMSCRIPTEN__
	QAction *debugDumpAction = getAction("debugdump");
	debugDumpAction->setChecked(m_doc->wantCanvasHistoryDump());
#endif
}

void MainWindow::setArtificialLag()
{
	utils::getInputInt(
		this, tr("Set Artificial Lag"),
		tr("Artificial lag in milliseconds (0 to disable):"),
		m_doc->client()->artificialLagMs(), 0, INT_MAX,
		[this](int artificialLagMs) {
			m_doc->client()->setArtificialLagMs(artificialLagMs);
		});
}

void MainWindow::setArtificialDisconnect()
{
	utils::getInputInt(
		this, tr("Artificial Disconnect"),
		tr("Simulate a disconnect after this many seconds:"), 1, 0, INT_MAX,
		[this](int seconds) {
			QTimer::singleShot(
				seconds * 1000, m_doc->client(),
				&net::Client::artificialDisconnect);
		});
}

#ifndef __EMSCRIPTEN__
void MainWindow::toggleDebugDump()
{
	if(m_doc->wantCanvasHistoryDump()) {
		m_doc->setWantCanvasHistoryDump(false);
	} else {
		QString path = utils::paths::writablePath("dumps");
		QMessageBox::StandardButton result = QMessageBox::question(
			this, tr("Record Debug Dumps"),
			tr("Debug dumps will record local and remote drawing commands. "
			   "They can be used to fix network issues, but not much else. "
			   "If you want to make a regular recording, use File > Record... "
			   "instead.\n\nDebug dump recording starts on the next canvas "
			   "reset and the files will be saved in %1\n\nAre you sure you"
			   "want to start recording debug dumps?")
				.arg(path));
		if(result == QMessageBox::Yes) {
			m_doc->setWantCanvasHistoryDump(true);
		}
	}
}
#endif

void MainWindow::openDebugDump()
{
	questionWindowReplacement(
		tr("Open Debug Dump"),
		tr("You're about to open a debug dump and close this window."),
		[this](bool ok) {
			if(ok) {
				FileWrangler(this).openDebugDump(
					std::bind(&MainWindow::openDebugDumpPath, this, _1, _2));
			}
		});
}

#ifdef DRAWPILE_PROJECT_INFO_DIALOG
void MainWindow::openProjectInfo()
{
	QString path = FileWrangler(this).openProjectInfo();
	if(!path.isEmpty()) {
		dialogs::ProjectInfoDialog *dlg = new dialogs::ProjectInfoDialog(this);
		utils::showWindow(dlg);
		dlg->loadProjectInfo(path);
	}
}
#endif

void MainWindow::openInputDebugDialog()
{
	QString objectName = QStringLiteral("inputdebugdialog");
	dialogs::InputDebugDialog *dlg = findChild<dialogs::InputDebugDialog *>(
		objectName, Qt::FindDirectChildrenOnly);
	if(dlg) {
		dlg->activateWindow();
		dlg->raise();
	} else {
		dlg = new dialogs::InputDebugDialog(this);
		dlg->setObjectName(objectName);
		dlg->setAttribute(Qt::WA_DeleteOnClose);
		utils::showWindow(dlg);
	}
}

void MainWindow::causeCrash()
{
	QMessageBox *box = utils::makeQuestion(
		this, tr("Cause Crash"),
		tr("Do you really want to crash Drawpile? This will terminate the "
		   "program and you will lose any unsaved data!"));
	connect(box, &QMessageBox::finished, this, [this](int result) {
		if(result == QMessageBox::Yes) {
			QObject *nonexistent = findChild<QObject *>(
				QStringLiteral("nonexistent"), Qt::FindDirectChildrenOnly);
			nonexistent->setObjectName(QStringLiteral("stillnonexistent"));
			nonexistent->setProperty("nonexistent", true);
			nonexistent->deleteLater();
		}
	});
	utils::showMessageBox(box);
}
// clang-format off


void MainWindow::about()
{
	auto [pixelSize, mmSize] = DrawpileApp::screenResolution();
	QMessageBox::about(nullptr, tr("About Drawpile"),
			QStringLiteral("<p><b>Drawpile %1</b> (%2)<br>").arg(cmake_config::version(), QSysInfo::buildCpuArchitecture()) +
			tr("A collaborative drawing program.") + QStringLiteral("</p>"

			"<p>Copyright © askmeaboutloom and contributors. Originally made by Calle Laakkonen.</p>"

			"<p>This program is free software; you may redistribute it and/or "
			"modify it under the terms of the GNU General Public License as "
			"published by the Free Software Foundation, either version 3, or "
			"(at your opinion) any later version.</p>"

			"<p>This program is distributed in the hope that it will be useful, "
			"but WITHOUT ANY WARRANTY; without even the implied warranty of "
			"MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the "
			"GNU General Public License for more details.</p>"

			"<p>You should have received a copy of the GNU General Public License "
			"along with this program.  If not, see <a href=\"http://www.gnu.org/licences/\">http://www.gnu.org/licenses/</a>.</p>"
			) +
			QStringLiteral("<hr><p><b>%1</b> %2</p><p><b>%3</b> %4</p><p><b>%5</b> %6</p>")
				.arg(tr("Settings File:"))
				.arg(dpAppConfig()->path().toHtmlEscaped())
				.arg(tr("Tablet Input:"))
				.arg(QCoreApplication::translate("tabletinput", tabletinput::current()))
				.arg(tr("Primary screen:"))
				.arg(tr("%1x%2px² (%3x%4mm²)")
					.arg(pixelSize.width()).arg(pixelSize.height())
					.arg(mmSize.width()).arg(mmSize.height())));
}

// clang-format on
void MainWindow::homepage()
{
	QDesktopServices::openUrl(QUrl(cmake_config::website()));
}

void MainWindow::donate()
{
	QDesktopServices::openUrl(
		QUrl(QStringLiteral("https://drawpile.net/donate/")));
}
// clang-format off

/**
 * @brief Create a new action.
 *
 * All created actions are added to a list that is used in the
 * settings dialog to edit the shortcuts.
 *
 * @param name (internal) name of the action.
 * @param text action text
 */
ActionBuilder MainWindow::makeAction(const char *name, const QString& text)
{
	Q_ASSERT(name);
	QAction *act = new QAction(text, this);
	act->setObjectName(name);
	act->setAutoRepeat(false);

	// Add this action to the mainwindow so its shortcut can be used
	// even when the menu/toolbar is not visible
	addAction(act);

	return ActionBuilder(act);
}

// clang-format on
QAction *MainWindow::getAction(const QString &name)
{
	QAction *action = searchAction(name);
	Q_ASSERT(action);
	if(action) {
		return action;
	} else {
		qFatal("%s: no such action", qUtf8Printable(name));
		std::abort();
	}
}

QAction *MainWindow::searchAction(const QString &name)
{
	return findChild<QAction *>(name, Qt::FindDirectChildrenOnly);
}

void MainWindow::addBrushShortcut(
	const QString &name, const QString &text, const QKeySequence &shortcut)
{
	Q_ASSERT(!searchAction(name));
	QAction *action = new QAction(text, this);
	action->setObjectName(name);
	action->setShortcut(shortcut);
	addAction(action);
	connect(
		action, &QAction::triggered, this,
		std::bind(&MainWindow::triggerBrushShortcut, this, action));
	action->installEventFilter(this);
}

void MainWindow::changeBrushShortcut(const QString &name, const QString &text)
{
	QAction *action = searchAction(name);
	if(action) {
		action->setText(text);
	} else {
		qWarning(
			"changeBrushShortcut: action '%s' not found", qUtf8Printable(name));
	}
}

void MainWindow::removeBrushShortcut(const QString &name)
{
	QAction *action = searchAction(name);
	if(action) {
		removeAction(action);
		delete action;
	} else {
		qWarning(
			"removeBrushShortcut: action '%s' not found", qUtf8Printable(name));
	}
}

void MainWindow::triggerBrushShortcut(QAction *action)
{
	m_dockBrushPalette->setSelectedPresetIdsFromShortcut(action->shortcut());
}
// clang-format off

/**
 * @brief Create actions, menus and toolbars
 */
void MainWindow::setupActions()
{
	Q_ASSERT(m_doc);
	Q_ASSERT(m_dockLayers);

	config::Config *cfg = dpAppConfig();

	// Action groups
	m_currentdoctools = new QActionGroup(this);
	m_currentdoctools->setExclusive(false);
	m_currentdoctools->setEnabled(false);

	m_admintools = new QActionGroup(this);
	m_admintools->setExclusive(false);

	m_canvasbgtools = new QActionGroup(this);
	m_canvasbgtools->setEnabled(false);

	m_resizetools = new QActionGroup(this);
	m_putimagetools = new QActionGroup(this);
	m_undotools = new QActionGroup(this);

	m_drawingtools = new QActionGroup(this);
	connect(m_drawingtools, SIGNAL(triggered(QAction*)), this, SLOT(selectTool(QAction*)));

	QMenu *toggletoolbarmenu = new QMenu(this);
	QMenu *toggledockmenu = new QMenu(this);
	m_dockToggles = new QActionGroup{this};
	m_dockToggles->setExclusive(false);

	m_desktopModeActions = new QActionGroup(this);
	m_desktopModeActions->setExclusive(false);
	m_smallScreenModeActions = new QActionGroup(this);
	m_smallScreenModeActions->setExclusive(false);

	// clang-format on
	QList<const docks::DockBase *> docks =
		findChildren<const docks::DockBase *>(
			QString(), Qt::FindDirectChildrenOnly);
	std::sort(
		docks.begin(), docks.end(),
		[](const docks::DockBase *a, const docks::DockBase *b) {
			return a->fullTitle().compare(b->fullTitle(), Qt::CaseInsensitive) <
				   0;
		});
	for(const docks::DockBase *dw : docks) {
		QAction *toggledockaction = dw->toggleViewAction();
		Q_ASSERT(!dw->objectName().isEmpty());
		Q_ASSERT(toggledockaction->objectName().isEmpty());
		toggledockaction->setObjectName(
			QStringLiteral("toggledock%1").arg(dw->objectName()));
		toggledockmenu->addAction(toggledockaction);
		m_dockToggles->addAction(toggledockaction);
		CustomShortcutModel::registerCustomizableAction(
			toggledockaction->objectName(),
			tr("Toggle Dock %1").arg(toggledockaction->text()),
			toggledockaction->icon(), toggledockaction->shortcut(),
			QKeySequence());
		addAction(toggledockaction);
		m_desktopModeActions->addAction(toggledockaction);
		connect(
			toggledockaction, &QAction::triggered, dw,
			&docks::DockBase::makeTabCurrent, Qt::QueuedConnection);
		connect(
			dw, &docks::DockBase::tabUpdateRequested, this,
			&MainWindow::prepareDockTabUpdate);
		connect(
			dw, &docks::DockBase::arrangingFinished, this,
			&MainWindow::finishArrangingDocks);
	}
	//clang-format off

	toggledockmenu->addSeparator();
	QAction *freezeDocks = makeAction("freezedocks", tr("Lock Docks"))
							   .noDefaultShortcut()
							   .checkable()
							   .remembered();
	toggledockmenu->addAction(freezeDocks);
	m_desktopModeActions->addAction(freezeDocks);
	connect(freezeDocks, &QAction::toggled, this, &MainWindow::setFreezeDocks);

	QAction *dockTabIcons = makeAction("docktabicons", tr("Show Icons on Tabs"))
								.noDefaultShortcut()
								.checked()
								.remembered();
	toggledockmenu->addAction(dockTabIcons);
	m_desktopModeActions->addAction(dockTabIcons);
	connect(
		dockTabIcons, &QAction::toggled, this,
		&MainWindow::prepareDockTabUpdate);

	QAction *sideTabDocks =
		makeAction("sidetabdocks", tr("Vertical Tabs on Sides"))
			.noDefaultShortcut()
			.checkable()
			.remembered();
	toggledockmenu->addAction(sideTabDocks);
	m_desktopModeActions->addAction(sideTabDocks);
	connect(
		sideTabDocks, &QAction::toggled, this, &MainWindow::updateSideTabDocks);
	updateSideTabDocks();

	QAction *hideDocks =
		makeAction("hidedocks", tr("Hide Docks")).checkable().shortcut("tab");
	toggledockmenu->addAction(hideDocks);
	m_desktopModeActions->addAction(hideDocks);
	connect(hideDocks, &QAction::toggled, this, &MainWindow::setDocksHidden);

	QAction *arrangeDocks = makeAction("arrangedocks", tr("Arrange Docks"))
								.noDefaultShortcut()
								.checkable();
	toggledockmenu->addAction(arrangeDocks);
	m_desktopModeActions->addAction(arrangeDocks);
	connect(
		arrangeDocks, &QAction::toggled, this, &MainWindow::setDockArrangeMode);

	//
	// File menu and toolbar
	//
	QAction *newdocument = makeAction("newdocument", tr("&New"))
							   .icon("document-new")
							   .shortcut(QKeySequence::New);
	QAction *open = makeAction("opendocument", tr("&Open..."))
						.icon("document-open")
						.shortcut(QKeySequence::Open);
	QAction *openPlayback;
	if(m_singleSession) {
		openPlayback = nullptr;
	} else {
		openPlayback = makeAction("openplayback", tr("Open &Player…"))
						   .icon(QStringLiteral("media-playback-start"))
						   .noDefaultShortcut();
	}
#ifdef Q_OS_MACOS
	QAction *closefile =
		makeAction("closedocument", tr("Close")).shortcut(QKeySequence::Close);
#endif
	QAction *autoRecord = makeAction("autorecord", tr("Autorecovery"))
							  .noDefaultShortcut()
							  .checkable();
	QAction *autoRecordSettings =
		makeAction("autorecordsettings", tr("Manage autorecovery…"))
			.noDefaultShortcut();
#ifdef __EMSCRIPTEN__
	QAction *download = makeAction("downloaddocument", tr("&Download Image…"))
							.icon("document-save")
							.shortcut(QKeySequence::Save);
	QAction *downloadsel =
		makeAction("downloadselection", tr("Download Selection…"))
			.icon("select-rectangular")
			.noDefaultShortcut();
#else
	QAction *save = makeAction("savedocument", tr("&Save"))
						.icon("document-save")
						.shortcut(QKeySequence::Save);
	QAction *saveas = makeAction("savedocumentas", tr("Save &As..."))
						  .icon("document-save-as")
						  .shortcut(QKeySequence::SaveAs);
	QAction *saveAsDpcs = makeAction("savedocumentasdpcs", tr("Sa&ve As DPCS…"))
							  .noDefaultShortcut();
	QAction *saveAsOra = makeAction("savedocumentasora", tr("Sa&ve As ORA…"))
							 .noDefaultShortcut();
	QAction *exportDocument = makeAction("exportdocument", tr("Export Image…"))
								  .icon("document-export")
								  .noDefaultShortcut();
#	ifndef Q_OS_ANDROID
	QAction *exportDocumentAgain =
		makeAction("exportdocumentagain", tr("Export Again"))
			.noDefaultShortcut();
#	endif
	QAction *savesel = makeAction("saveselection", tr("Export Selection..."))
						   .icon("select-rectangular")
						   .noDefaultShortcut();
	QAction *exportTemplate =
		makeAction("exporttemplate", tr("Export Session &Template..."))
			.noDefaultShortcut();
#endif
	QAction *exportAnimation =
		makeAction("exportanim", tr("Export &Animation…"))
			.icon("document-save-all")
			.noDefaultShortcut();
#ifndef __EMSCRIPTEN__
	QAction *importAnimationFrames =
		makeAction("importanimationframes", tr("Import Animation &Frames…"))
			.noDefaultShortcut();
#endif
	QAction *importAnimationLayers =
		makeAction("importoldanimation", tr("Import Animation from &Layers…"))
			.noDefaultShortcut();
	QAction *importBrushes =
		makeAction("importbrushes", tr("Import &Brushes..."))
			.noDefaultShortcut();
#ifndef __EMSCRIPTEN__
	QAction *importRecordings =
		makeAction("importrecordings", tr("Convert &Recordings to Project…"))
			.noDefaultShortcut();
#endif
	QAction *exportBrushes =
		makeAction("exportbrushes", tr("Export &Brushes…")).noDefaultShortcut();

#ifndef __EMSCRIPTEN__
	QAction *record = makeAction("recordsession", tr("Record..."))
						  .icon("media-record")
						  .noDefaultShortcut();
#endif
#ifdef DRAWPILE_TIMELAPSE_DIALOG
	QAction *makeTimelapse = makeAction("maketimelapse", tr("Make timelapse…"))
								 .icon(QStringLiteral("kdenlive-show-video"))
								 .noDefaultShortcut();
#endif
#ifdef DRAWPILE_PROJECT_DIALOG
	QAction *projectOverview =
		makeAction("projectoverview", tr("Project statistics…"))
			.noDefaultShortcut();
#endif
#ifndef __EMSCRIPTEN__
	QAction *editProjects =
		makeAction("editprojects", tr("Merge/split projects…"))
			.noDefaultShortcut();
#endif
#ifdef DRAWPILE_REPAIR_DIALOG
	QAction *repairFile =
		makeAction("repairfile", tr("Repair file…")).noDefaultShortcut();
#endif
	QAction *start = makeAction("start", tr("Start...")).noDefaultShortcut();
	QAction *recover = makeAction("recover", tr("Recover…"))
						   .icon(QStringLiteral("backup"))
						   .noDefaultShortcut();
#ifndef __EMSCRIPTEN__
	QAction *quit = makeAction("exitprogram", tr("&Quit"))
						.icon("application-exit")
						.shortcut("Ctrl+Q");
#endif
#ifdef Q_OS_MACOS
	QAction *macQuit =
		makeAction("macexitprogram", tr("&Quit")).menuRole(QAction::QuitRole);
#endif

#ifdef Q_OS_MACOS
	m_currentdoctools->addAction(closefile);
#endif
#ifdef __EMSCRIPTEN__
	m_currentdoctools->addAction(download);
	m_currentdoctools->addAction(downloadsel);
#else
	m_currentdoctools->addAction(save);
	m_currentdoctools->addAction(saveas);
	m_currentdoctools->addAction(saveAsDpcs);
	m_currentdoctools->addAction(saveAsOra);
	m_currentdoctools->addAction(exportTemplate);
	m_currentdoctools->addAction(savesel);
	m_currentdoctools->addAction(exportDocument);
#	ifndef Q_OS_ANDROID
	m_currentdoctools->addAction(exportDocumentAgain);
#	endif
	m_currentdoctools->addAction(record);
	m_currentdoctools->addAction(autoRecord);
#endif
	m_currentdoctools->addAction(exportAnimation);

	connect(newdocument, SIGNAL(triggered()), this, SLOT(showNew()));
	connect(open, SIGNAL(triggered()), this, SLOT(open()));
	if(openPlayback) {
		connect(
			openPlayback, &QAction::triggered, this, &MainWindow::openPlayback);
	}
#ifdef __EMSCRIPTEN__
	connect(download, &QAction::triggered, this, &MainWindow::download);
	connect(
		downloadsel, &QAction::triggered, this, &MainWindow::downloadSelection);
#else
	connect(save, &QAction::triggered, this, &MainWindow::save);
	connect(saveas, &QAction::triggered, this, &MainWindow::saveAs);
	connect(saveAsDpcs, &QAction::triggered, this, &MainWindow::saveAsDpcs);
	connect(saveAsOra, &QAction::triggered, this, &MainWindow::saveAsOra);
	connect(
		exportDocument, &QAction::triggered, this, &MainWindow::exportImage);
#	ifndef Q_OS_ANDROID
	connect(
		exportDocumentAgain, &QAction::triggered, this,
		&MainWindow::exportImageAgain);
#	endif
	connect(
		exportTemplate, &QAction::triggered, this, &MainWindow::exportTemplate);
	connect(savesel, &QAction::triggered, this, &MainWindow::saveSelection);

	connect(record, &QAction::triggered, this, &MainWindow::toggleRecording);
#endif
	connect(
		autoRecord, &QAction::triggered, this,
		&MainWindow::toggleProjectRecording);
	connect(
		autoRecordSettings, &QAction::triggered, this,
		&MainWindow::showProjectRecordingSettings);
	connect(
		m_statusAutoRecordButton, &QToolButton::clicked, autoRecordSettings,
		&QAction::trigger);

	connect(
		exportAnimation, &QAction::triggered, this,
		std::bind(&MainWindow::showAnimationExportDialog, this, false));

#ifndef __EMSCRIPTEN__
	connect(
		importAnimationFrames, &QAction::triggered, this,
		&MainWindow::importAnimationFrames);
#endif
	connect(
		importAnimationLayers, &QAction::triggered, this,
		&MainWindow::importAnimationLayers);
	connect(
		importBrushes, &QAction::triggered, m_dockBrushPalette,
		&docks::BrushPalette::importBrushes);
#ifndef __EMSCRIPTEN__
	connect(
		importRecordings, &QAction::triggered, this,
		&MainWindow::showProjectEditDialog);
#endif
	connect(
		exportBrushes, &QAction::triggered, m_dockBrushPalette,
		&docks::BrushPalette::exportBrushes);
#ifdef DRAWPILE_TIMELAPSE_DIALOG
	connect(
		makeTimelapse, &QAction::triggered, this,
		&MainWindow::requestTimelapseDialog);
#endif
#ifdef DRAWPILE_PROJECT_DIALOG
	connect(
		projectOverview, &QAction::triggered, this,
		&MainWindow::requestProjectOverview);
#endif
#ifndef __EMSCRIPTEN__
	connect(
		editProjects, &QAction::triggered, this,
		&MainWindow::showProjectEditDialog);
#endif
#ifdef DRAWPILE_REPAIR_DIALOG
	connect(repairFile, &QAction::triggered, this, &MainWindow::repairProject);
#endif
	connect(start, &QAction::triggered, this, &MainWindow::start);
	connect(recover, &QAction::triggered, this, &MainWindow::showRecover);

#ifndef __EMSCRIPTEN__
#	ifdef Q_OS_MACOS
	connect(closefile, SIGNAL(triggered()), this, SLOT(close()));
	connect(quit, SIGNAL(triggered()), MacMenu::instance(), SLOT(quitAll()));
	connect(macQuit, SIGNAL(triggered()), MacMenu::instance(), SLOT(quitAll()));
#	else
	connect(quit, SIGNAL(triggered()), this, SLOT(close()));
#	endif
#endif

	setMenuBar(new widgets::NonAltStealingMenuBar(this));

	QMenu *filemenu = menuBar()->addMenu(tr("File"));
	filemenu->addAction(newdocument);
	filemenu->addAction(open);
#ifndef __EMSCRIPTEN__
	if(!m_singleSession) {
		m_recentMenu = filemenu->addMenu(tr("Open &Recent"));
		m_recentMenu->setIcon(QIcon::fromTheme("document-open-recent"));
	}
#endif
	if(openPlayback) {
		filemenu->addAction(openPlayback);
	}
	filemenu->addSeparator();

#ifdef __EMSCRIPTEN__
	filemenu->addAction(download);
	filemenu->addAction(downloadsel);
#else
#	ifdef Q_OS_MACOS
	filemenu->addAction(closefile);
#	endif
	filemenu->addAction(save);
	filemenu->addAction(saveas);
	filemenu->addAction(saveAsDpcs);
	filemenu->addAction(saveAsOra);
	filemenu->addAction(savesel);
	filemenu->addAction(exportDocument);
#	ifndef Q_OS_ANDROID
	filemenu->addAction(exportDocumentAgain);
#	endif
#endif
	filemenu->addSeparator();

	QMenu *importMenu = filemenu->addMenu(tr("&Import"));
	importMenu->setIcon(QIcon::fromTheme("document-import"));
#ifndef __EMSCRIPTEN__
	importMenu->addAction(importAnimationFrames);
#endif
	importMenu->addAction(importAnimationLayers);
	importMenu->addAction(importBrushes);
#ifndef __EMSCRIPTEN__
	importMenu->addAction(importRecordings);
#endif

	QMenu *exportMenu = filemenu->addMenu(tr("&Export"));
	exportMenu->setIcon(QIcon::fromTheme("document-export"));
#ifndef __EMSCRIPTEN__
	exportMenu->addAction(exportDocument);
	exportMenu->addAction(exportTemplate);
#endif
	exportMenu->addAction(exportAnimation);
	exportMenu->addAction(exportBrushes);
#ifndef __EMSCRIPTEN__
	filemenu->addAction(record);
#endif
	filemenu->addAction(autoRecord);
	filemenu->addAction(autoRecordSettings);
#if defined(DRAWPILE_PROJECT_DIALOG) || defined(DRAWPILE_TIMELAPSE_DIALOG) ||  \
	defined(DRAWPILE_REPAIR_DIALOG)
	filemenu->addSeparator();
#endif
#ifdef DRAWPILE_TIMELAPSE_DIALOG
	filemenu->addAction(makeTimelapse);
#endif
#ifdef DRAWPILE_PROJECT_DIALOG
	filemenu->addAction(projectOverview);
#endif
#ifndef __EMSCRIPTEN__
	filemenu->addAction(editProjects);
#endif
#ifdef DRAWPILE_REPAIR_DIALOG
	filemenu->addAction(repairFile);
#endif
	filemenu->addSeparator();
	filemenu->addAction(start);
	filemenu->addAction(recover);
#ifndef __EMSCRIPTEN__
	filemenu->addAction(quit);
#endif
#ifdef Q_OS_MACOS
	filemenu->addAction(macQuit);
#endif

	m_toolBarFile = new QToolBar(tr("File Tools"));
	m_toolBarFile->setObjectName("filetoolsbar");
	toggletoolbarmenu->addAction(m_toolBarFile->toggleViewAction());

	// clang-format on

	QToolButton *commonMenuButton = new QToolButton;
	commonMenuButton->setToolButtonStyle(Qt::ToolButtonIconOnly);
	commonMenuButton->setPopupMode(QToolButton::InstantPopup);
	commonMenuButton->setToolTip(tr("Menu"));
	commonMenuButton->setStatusTip(commonMenuButton->toolTip());
	commonMenuButton->setIcon(
		QIcon::fromTheme(QStringLiteral("application-menu")));
	m_toolBarFile->addWidget(commonMenuButton);

	QMenu *commonMenu = new widgets::LargeIconMenu(commonMenuButton);
	commonMenuButton->setMenu(commonMenu);

#ifdef __EMSCRIPTEN__
	m_toolBarFile->addAction(download);
#else
	m_toolBarFile->addAction(save);
#endif

#ifndef __EMSCRIPTEN__
	if(!m_singleSession) {
		connect(m_recentMenu, &QMenu::triggered, this, [this](QAction *action) {
			QVariant filepath = action->property("filepath");
			if(filepath.isValid()) {
				this->openRecent(filepath.toString());
			} else {
				showStartDialogOnPage(int(dialogs::StartDialog::Entry::Recent));
			}
		});
	}
#endif
	// clang-format off

	//
	// Edit menu
	//
#ifdef Q_OS_ANDROID
	QKeySequence undoShortcut = QKeySequence{Qt::Key_VolumeUp};
	QKeySequence redoShortcut = QKeySequence{Qt::Key_VolumeDown};
	QKeySequence undoAlternateShortcut = QKeySequence::Undo;
	QKeySequence redoAlternateShortcut = QKeySequence::Redo;
#else
	QKeySequence undoShortcut = QKeySequence::Undo;
	QKeySequence undoAlternateShortcut = QKeySequence();
#	if defined(Q_OS_WIN) || defined(__EMSCRIPTEN__)
	QKeySequence redoShortcut = QKeySequence("Ctrl+Y");
	QKeySequence redoAlternateShortcut = QKeySequence("Ctrl+Shift+Z");
#	elif defined(Q_OS_LINUX)
	QKeySequence redoShortcut = QKeySequence("Ctrl+Shift+Z");
	QKeySequence redoAlternateShortcut = QKeySequence("Ctrl+Y");
#	else
	QKeySequence redoShortcut = QKeySequence::Redo;
	QKeySequence redoAlternateShortcut = QKeySequence();
#	endif
#endif
	QAction *undo = makeAction("undo", tr("&Undo"))
						.icon("edit-undo")
						.shortcut(undoShortcut, undoAlternateShortcut)
						.autoRepeat();
	QAction *redo = makeAction("redo", tr("&Redo"))
						.icon("edit-redo")
						.shortcut(redoShortcut, redoAlternateShortcut)
						.autoRepeat();
	// clang-format on
	// These actions used to be called "copy visible" and "copy merged", but
	// that was confusing. The internal names carry on to retain shortcuts.
	QAction *copyMerged =
		makeAction("copyvisible", tr("&Copy Merged"))
			.icon("edit-copy")
			.statusTip(tr("Copy selected area to the clipboard"))
			.shortcut("Shift+Ctrl+C");
	QAction *copyMergedWithoutBackground =
		makeAction("copymerged", tr("Copy Without Background"))
			.icon("edit-copy")
			.statusTip(
				tr("Copy selected area, excluding the background, to "
				   "the clipboard"))
			.shortcut("Ctrl+Alt+C");
	// clang-format off
	QAction *copylayer =
		makeAction("copylayer", tr("Cop&y From Layer"))
			.icon("edit-copy")
			.statusTip(
				tr("Copy selected area of the current layer to the clipboard"))
			.shortcut(QKeySequence::Copy);
	QAction *cutlayer =
		makeAction("cutlayer", tr("Cu&t From Layer"))
			.icon("edit-cut")
			.statusTip(
				tr("Cut selected area of the current layer to the clipboard"))
			.shortcut(QKeySequence::Cut);
	QAction *paste = makeAction("paste", tr("&Paste"))
						 .icon("edit-paste")
						 .shortcut(QKeySequence::Paste);
	QAction *pasteCentered =
		makeAction("paste-centered", tr("Paste in View Center"))
			.icon("edit-paste")
			.shortcut("Ctrl+Shift+V");
#ifndef SINGLE_MAIN_WINDOW
	QAction *pickFromScreen =
		makeAction("pickfromscreen", tr("Pic&k From Screen"))
			.icon("monitor")
			.shortcut("Shift+I");
#endif

	QAction *pastefile = makeAction("pastefile", tr("Paste &From File..."))
							 .icon("document-open")
							 .noDefaultShortcut();
	QAction *deleteAnnotations =
		makeAction("deleteemptyannotations", tr("Delete Empty Annotations"))
			.noDefaultShortcut();
	QAction *resize =
		makeAction("resizecanvas", tr("Resi&ze Canvas...")).noDefaultShortcut();
	QAction *canvasBackground =
		makeAction("canvas-background", tr("Set Session Background..."))
			.noDefaultShortcut();
	QAction *setLocalBackground =
		makeAction("set-local-background", tr("Set Local Background..."))
			.noDefaultShortcut();
	QAction *clearLocalBackground =
		makeAction("clear-local-background", tr("Clear Local Background"))
			.noDefaultShortcut();
	QAction *brushSettings = makeAction("brushsettings", tr("&Brush Settings"))
								 .icon("draw-brush")
								 .shortcut("F7");
	QAction *inputSettings = makeAction("inputsettings", tr("Input Settings"))
								 .icon("pathshape")
								 .noDefaultShortcut();
	QAction *preferences = makeAction("preferences", tr("Prefere&nces"))
							   .icon("configure")
							   .noDefaultShortcut();
#ifdef Q_OS_MACOS
	QAction *macPreferences = makeAction("macpreferences", tr("Prefere&nces"))
								  .menuRole(QAction::PreferencesRole);
#endif

#ifdef Q_OS_WIN32
	QVector<QAction *> drivers;
	drivers.append(
		makeAction(
			"driverkistabletwindowsink",
			QCoreApplication::translate(
				"dialogs::settingsdialog::Tablet", "Windows Ink"))
			.noDefaultShortcut()
			.checkable()
			.property("tabletdriver", int(tools::TabletInputMode::KisTabletWinink)));
	drivers.append(
		makeAction(
			"driverkistabletwindowsinknonnative",
			QCoreApplication::translate(
				"dialogs::settingsdialog::Tablet", "Windows Ink Non-Native"))
			.noDefaultShortcut()
			.checkable()
			.property(
				"tabletdriver",
				int(tools::TabletInputMode::KisTabletWininkNonNative)));
	drivers.append(
		makeAction(
			"driverkistabletwintab",
			QCoreApplication::translate(
				"dialogs::settingsdialog::Tablet", "Wintab"))
			.noDefaultShortcut()
			.checkable()
			.property("tabletdriver", int(tools::TabletInputMode::KisTabletWintab)));
	drivers.append(
		makeAction(
			"driverkistabletwintabrelative",
			QCoreApplication::translate(
				"dialogs::settingsdialog::Tablet", "Wintab Relative"))
			.noDefaultShortcut()
			.checkable()
			.property(
				"tabletdriver",
				int(tools::TabletInputMode::KisTabletWintabRelativePenHack)));
#	if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
	drivers.append(
		makeAction(
			"driverqt5", QCoreApplication::translate(
							 "dialogs::settingsdialog::Tablet", "Qt5"))
			.noDefaultShortcut()
			.checkable()
			.property("tabletdriver", int(tools::TabletInputMode::Qt5)));
#	else
	drivers.append(
		makeAction(
			"driverqt6windowsink",
			QCoreApplication::translate(
				"dialogs::settingsdialog::Tablet", "Qt6 Windows Ink"))
			.noDefaultShortcut()
			.checkable()
			.property("tabletdriver", int(tools::TabletInputMode::Qt6Winink)));
	drivers.append(
		makeAction(
			"driverqt6wintab",
			QCoreApplication::translate(
				"dialogs::settingsdialog::Tablet", "Qt6 Wintab"))
			.noDefaultShortcut()
			.checkable()
			.property("tabletdriver", int(tools::TabletInputMode::Qt6Wintab)));
#	endif
#endif

	// clang-format on
	QAction *expandup = makeAction("expandup", tr("Expand &Up…"))
							.icon("drawpile_expandup")
							.shortcut(CTRL_KEY | Qt::Key_J);
	QAction *expanddown = makeAction("expanddown", tr("Expand &Down…"))
							  .icon("drawpile_expanddown")
							  .shortcut(CTRL_KEY | Qt::Key_K);
	QAction *expandleft = makeAction("expandleft", tr("Expand &Left…"))
							  .icon("drawpile_expandleft")
							  .shortcut(CTRL_KEY | Qt::Key_H);
	QAction *expandright = makeAction("expandright", tr("Expand &Right…"))
							   .icon("drawpile_expandright")
							   .shortcut(CTRL_KEY | Qt::Key_L);

	QAction *cleararea = makeAction("cleararea", tr("Delete"))
							 .shortcut(QKeySequence::Delete)
							 .icon("trash-empty");

	m_currentdoctools->addAction(copyMerged);
	m_currentdoctools->addAction(copyMergedWithoutBackground);
	m_currentdoctools->addAction(copylayer);
	m_currentdoctools->addAction(deleteAnnotations);

	m_undotools->addAction(undo);
	m_undotools->addAction(redo);

	m_putimagetools->addAction(cutlayer);
	m_putimagetools->addAction(paste);
	m_putimagetools->addAction(pasteCentered);
	m_putimagetools->addAction(pastefile);
	m_putimagetools->addAction(cleararea);

	m_canvasbgtools->addAction(canvasBackground);
	m_resizetools->addAction(resize);
	m_resizetools->addAction(expandup);
	m_resizetools->addAction(expanddown);
	m_resizetools->addAction(expandleft);
	m_resizetools->addAction(expandright);

	connect(undo, &QAction::triggered, m_doc, &Document::undo);
	connect(redo, &QAction::triggered, m_doc, &Document::redo);
	connect(
		copyMerged, &QAction::triggered, m_doc,
		std::bind(&Document::copyMerged, m_doc, true));
	connect(
		copyMergedWithoutBackground, &QAction::triggered, m_doc,
		std::bind(&Document::copyMerged, m_doc, false));
	connect(copylayer, &QAction::triggered, m_doc, &Document::copyLayer);
	connect(cutlayer, &QAction::triggered, m_doc, &Document::cutLayer);
	connect(paste, &QAction::triggered, this, &MainWindow::paste);
	// clang-format off
	connect(pasteCentered, &QAction::triggered, this, &MainWindow::pasteCentered);
#ifndef SINGLE_MAIN_WINDOW
	connect(
		pickFromScreen, &QAction::triggered,
		m_dockToolSettings->colorPickerSettings(),
		&tools::ColorPickerSettings::startPickFromScreen);
#endif
	connect(pastefile, SIGNAL(triggered()), this, SLOT(pasteFile()));
	connect(deleteAnnotations, &QAction::triggered, m_doc, &Document::removeEmptyAnnotations);
	connect(cleararea, &QAction::triggered, this, &MainWindow::clearOrDelete);
	connect(
		resize, &QAction::triggered, this,
		std::bind(
			&MainWindow::resizeCanvas, this,
			int(dialogs::ResizeDialog::ExpandDirection::None)));
	connect(
		m_doc, &Document::resizeCanvasRequested, resize,
		&QAction::trigger);
	connect(canvasBackground, &QAction::triggered, this, &MainWindow::changeCanvasBackground);
	connect(setLocalBackground, &QAction::triggered, this, &MainWindow::changeLocalCanvasBackground);
	connect(clearLocalBackground, &QAction::triggered, this, &MainWindow::clearLocalCanvasBackground);
	connect(brushSettings, &QAction::triggered, this, &MainWindow::showBrushSettingsDialogBrush);
	connect(inputSettings, &QAction::triggered, this, &MainWindow::showInputSettingsDialog);
	connect(preferences, SIGNAL(triggered()), this, SLOT(showSettings()));
#ifdef Q_OS_MACOS
	connect(macPreferences, SIGNAL(triggered()), this, SLOT(showSettings()));
#endif
#ifdef Q_OS_WIN32
	for(QAction *driver : drivers) {
		connect(driver, &QAction::triggered, this, [this, cfg, driver](bool checked) {
			if(checked) {
				cfg->setTabletDriver(driver->property("tabletdriver").toInt());
			}
		});
	}
#endif

	// clang-format on
	connect(
		expandup, &QAction::triggered, this,
		std::bind(
			&MainWindow::resizeCanvas, this,
			int(dialogs::ResizeDialog::ExpandDirection::Up)));
	connect(
		expanddown, &QAction::triggered, this,
		std::bind(
			&MainWindow::resizeCanvas, this,
			int(dialogs::ResizeDialog::ExpandDirection::Down)));
	connect(
		expandleft, &QAction::triggered, this,
		std::bind(
			&MainWindow::resizeCanvas, this,
			int(dialogs::ResizeDialog::ExpandDirection::Left)));
	connect(
		expandright, &QAction::triggered, this,
		std::bind(
			&MainWindow::resizeCanvas, this,
			int(dialogs::ResizeDialog::ExpandDirection::Right)));

	QMenu *editmenu = menuBar()->addMenu(tr("Edit"));
	editmenu->addAction(undo);
	editmenu->addAction(redo);
	editmenu->addSeparator();
	editmenu->addAction(cutlayer);
	editmenu->addAction(copyMerged);
	editmenu->addAction(copyMergedWithoutBackground);
	editmenu->addAction(copylayer);
	editmenu->addAction(paste);
	editmenu->addAction(pasteCentered);
	editmenu->addAction(pastefile);
#ifndef SINGLE_MAIN_WINDOW
	editmenu->addAction(pickFromScreen);
#endif
	editmenu->addSeparator();

	editmenu->addAction(resize);
	QMenu *expandmenu = editmenu->addMenu(tr("&Expand Canvas"));
	expandmenu->addAction(expandup);
	expandmenu->addAction(expanddown);
	expandmenu->addAction(expandleft);
	expandmenu->addAction(expandright);
	QMenu *backgroundmenu = editmenu->addMenu(tr("Canvas Background"));
	backgroundmenu->addAction(canvasBackground);
	backgroundmenu->addAction(setLocalBackground);
	backgroundmenu->addAction(clearLocalBackground);
	// clang-format off
	connect(backgroundmenu, &QMenu::aboutToShow, this, &MainWindow::updateBackgroundActions);

	editmenu->addSeparator();
	editmenu->addAction(deleteAnnotations);
	editmenu->addAction(cleararea);
	editmenu->addSeparator();
	editmenu->addAction(brushSettings);
	editmenu->addAction(inputSettings);
#ifdef Q_OS_WIN32
	QMenu *driverMenu = editmenu->addMenu(QIcon::fromTheme("input-tablet"), tr("Tablet Driver"));
	for(QAction *driver : drivers) {
		driverMenu->addAction(driver);
	}
	connect(driverMenu, &QMenu::aboutToShow, this, [this, cfg, drivers]() {
		int mode = cfg->getTabletDriver();
		for(QAction *driver : drivers) {
			QSignalBlocker blocker(driver);
			driver->setChecked(driver->property("tabletdriver").toInt() == mode);
		}
	});
#endif
	editmenu->addAction(preferences);
#ifdef Q_OS_MACOS
	editmenu->addAction(macPreferences);
#endif

	m_toolBarEdit = new QToolBar(tr("Edit Tools"));
	m_toolBarEdit->setObjectName("edittoolsbar");
	toggletoolbarmenu->addAction(m_toolBarEdit->toggleViewAction());
	m_toolBarEdit->addAction(undo);
	m_toolBarEdit->addAction(redo);
	m_toolBarEdit->addAction(cutlayer);
	m_toolBarEdit->addAction(copylayer);
	m_toolBarEdit->addAction(paste);
	m_toolBarEdit->addWidget(m_dualColorButton);

	//
	// View menu
	//
	// clang-format on
#if defined(Q_OS_ANDROID) && defined(KRITA_QT_SCREEN_DENSITY_ADJUSTMENT)
	QAction *interfaceScaleAction =
		makeAction("interfacescale", tr("Interface scale…"))
			.icon("monitor")
			.noDefaultShortcut();
#endif
	QAction *layoutsAction =
		makeAction("layouts", tr("&Layouts...")).icon("window_").shortcut("F9");

	QAction *toolbartoggles = new QAction(tr("&Toolbars"), this);
	toolbartoggles->setMenu(toggletoolbarmenu);

	QAction *toolbarconfig =
		makeAction("toolbarconfig", tr("Configure drawing toolbar…"))
			.noDefaultShortcut();

	QAction *docktoggles = new QAction(tr("&Docks"), this);
	docktoggles->setMenu(toggledockmenu);

	QAction *smallScreenSideToolbar =
		makeAction("smallscreensidetoolbar", tr("Always show side toolbar"))
			.noDefaultShortcut()
			.checkable()
			.checked()
			.remembered();
	QAction *smallScreenBottomToolbar =
		makeAction("smallscreenbottomtoolbar", tr("Always show bottom toolbar"))
			.noDefaultShortcut()
			.checkable()
			.checked()
			.remembered();
	QAction *smallScreenLeftyMode =
		makeAction("smallscreenleftymode", tr("Left-handed mode"))
			.noDefaultShortcut()
			.checkable();
	// clang-format off

	QAction *toggleChat = makeAction("togglechat", tr("Chat")).shortcut("Alt+C").checked();

	QAction *moveleft = makeAction("moveleft", tr("Move Canvas Left")).noDefaultShortcut().autoRepeat();
	QAction *moveright = makeAction("moveright", tr("Move Canvas Right")).noDefaultShortcut().autoRepeat();
	QAction *moveup = makeAction("moveup", tr("Move Canvas Up")).noDefaultShortcut().autoRepeat();
	QAction *movedown = makeAction("movedown", tr("Move Canvas Down")).noDefaultShortcut().autoRepeat();
#ifdef Q_OS_MAC
#	define ZOOM_IN_SHORTCUT QKeySequence::ZoomIn
#else
#	define ZOOM_IN_SHORTCUT QKeySequence("Ctrl++"), QKeySequence("Ctrl+=")
#endif
	// clang-format on
	QAction *zoomin = makeAction("zoomin", tr("Zoom &In"))
						  .icon(QStringLiteral("drawpile_zoom_in"))
						  .shortcut(ZOOM_IN_SHORTCUT)
						  .autoRepeat();
	QAction *zoomincenter = makeAction("zoomincenter", tr("Zoom In On Center"))
								.noDefaultShortcut()
								.autoRepeat();
	QAction *zoomout = makeAction("zoomout", tr("Zoom &Out"))
						   .icon(QStringLiteral("drawpile_zoom_out"))
						   .shortcut(QKeySequence::ZoomOut)
						   .autoRepeat();
	QAction *zoomoutcenter =
		makeAction("zoomoutcenter", tr("Zoom Out From Center"))
			.noDefaultShortcut()
			.autoRepeat();
	QAction *zoomorig = makeAction("zoomone", tr("&Reset Zoom"))
							.icon(QStringLiteral("drawpile_zoom_original"))
							.shortcut(QKeySequence("ctrl+0"));
	QAction *zoomorigcenter =
		makeAction("zoomonecenter", tr("Reset Zoom At Center"))
			.noDefaultShortcut();
	QAction *zoomfit = makeAction("zoomfit", tr("&Fit Canvas"))
						   .icon("zoom-select")
						   .noDefaultShortcut();
	QAction *zoomfitwidth = makeAction("zoomfitwidth", tr("Fit Canvas &Width"))
								.icon("zoom-fit-width")
								.noDefaultShortcut();
	QAction *zoomfitheight =
		makeAction("zoomfitheight", tr("Fit Canvas &Height"))
			.icon("zoom-fit-height")
			.noDefaultShortcut();
	QAction *rotateorig = makeAction("rotatezero", tr("&Reset Canvas Rotation"))
							  .icon("transform-rotate")
							  .shortcut(QKeySequence("ctrl+r"));
	QAction *rotatecw = makeAction("rotatecw", tr("Rotate Canvas Clockwise"))
							.shortcut(QKeySequence("shift+."))
							.icon("drawpile_rotate_right")
							.autoRepeat();
	QAction *rotateccw =
		makeAction("rotateccw", tr("Rotate Canvas Counter-Clockwise"))
			.shortcut(QKeySequence("shift+,"))
			.icon("drawpile_rotate_left")
			.autoRepeat();

	QAction *viewmirror =
		makeAction("viewmirror", tr("Mirror Canvas"))
			.icon("drawpile_mirror")
			.statusTip(tr("Mirror the canvas horizontally"))
			.shortcutWithSearchText(
				tr("mirror/flip canvas horizontally"), QKeySequence("V"))
			.checkable();
	QAction *viewflip =
		makeAction("viewflip", tr("Flip Canvas"))
			.icon("drawpile_flip")
			.statusTip(tr("Flip the canvas upside-down"))
			.shortcutWithSearchText(
				tr("mirror/flip canvas vertically"), QKeySequence("C"))
			.checkable();
	// clang-format off

	QAction *showannotations = makeAction("showannotations", tr("Show &Annotations")).noDefaultShortcut().checked().remembered();
	QAction *showusermarkers = makeAction("showusermarkers", tr("Show User &Pointers")).noDefaultShortcut().checked().remembered();
	QAction *showusernames = makeAction("showmarkernames", tr("Show Names")).noDefaultShortcut().checked().remembered();
	QAction *showuserlayers = makeAction("showmarkerlayers", tr("Show Layers")).noDefaultShortcut().checked().remembered();
	QAction *showuseravatars = makeAction("showmarkeravatars", tr("Show Avatars")).noDefaultShortcut().checked().remembered();
	QAction *evadeusercursors = makeAction("evadeusercursors", tr("Hide From Cursor")).noDefaultShortcut().checked().remembered();
	QAction *showlasers = makeAction("showlasers", tr("Show La&ser Trails")).noDefaultShortcut().checked().remembered();
	QAction *showgrid = makeAction("showgrid", tr("Show Pixel &Grid")).noDefaultShortcut().checked().remembered();
	QAction *showrulers = makeAction("showrulers", tr("Show &Rulers")).noDefaultShortcut().checkable().remembered();
	// clang-format on
	QAction *showselectionmask =
		makeAction("showselectionmask", tr("Show Selection &Mask"))
			.statusTip(
				tr("Toggle selection display between a mask and an outline"))
			.noDefaultShortcut()
			.checkable()
			.remembered();
	QAction *setselectionmaskcolor =
		makeAction("setselectionmaskcolor", tr("Set Selection Mask &Color…"))
			.statusTip(tr("Change the color tint of the selection mask"))
			.icon("color-picker")
			.noDefaultShortcut();
	QAction *showactionbar =
		makeAction("showactionbar", tr("Show Selection Action Bar"))
			.noDefaultShortcut()
			.checkable()
			.checked();
	QAction *actionbartopleft =
		makeAction("actionbartopleft", tr("Top-left"))
			.noDefaultShortcutWithTitle(tr("Selection action bar top-left"))
			.checkable();
	QAction *actionbartopcenter =
		makeAction("actionbartopcenter", tr("Top"))
			.noDefaultShortcutWithTitle(tr("Selection action bar top"))
			.checkable();
	QAction *actionbartopright =
		makeAction("actionbartopright", tr("Top-right"))
			.noDefaultShortcutWithTitle(tr("Selection action bar top-right"))
			.checkable();
	QAction *actionbarbottomleft =
		makeAction("actionbarbottomleft", tr("Bottom-left"))
			.noDefaultShortcutWithTitle(tr("Selection action bar bottom-left"))
			.checkable();
	QAction *actionbarbottomcenter =
		makeAction("actionbarbottomcenter", tr("Bottom"))
			.noDefaultShortcutWithTitle(tr("Selection action bar bottom"))
			.checkable();
	QAction *actionbarbottomright =
		makeAction("actionbarbottomright", tr("Bottom-right"))
			.noDefaultShortcutWithTitle(tr("Selection action bar bottom-right"))
			.checkable();
#ifdef SINGLE_MAIN_WINDOW
	QAction *fittoscreen =
		makeAction("fittoscreen", tr("&Fit to Screen")).noDefaultShortcut();
#endif
#if (!defined(Q_OS_MACOS) && !defined(SINGLE_MAIN_WINDOW)) ||                  \
	defined(__EMSCRIPTEN__)
#	ifdef __EMSCRIPTEN__
#		define FULLSCREEN_SHORTCUT                                            \
			QKeySequence(Qt::ALT | Qt::Key_Return),                            \
				QKeySequence(Qt::ALT | Qt::Key_Enter)
#	else
#		define FULLSCREEN_SHORTCUT QKeySequence::FullScreen
#	endif
	QAction *fullscreen = makeAction("fullscreen", tr("&Full Screen"))
							  .shortcut(FULLSCREEN_SHORTCUT)
							  .checkable();
#endif

#if defined(Q_OS_ANDROID) && defined(KRITA_QT_SCREEN_DENSITY_ADJUSTMENT)
	connect(
		interfaceScaleAction, &QAction::triggered, &dpApp(),
		&DrawpileApp::showAndroidScalingDialog);
#endif
	connect(
		layoutsAction, &QAction::triggered, this,
		&MainWindow::showLayoutsDialog);
	connect(
		toolbarconfig, &QAction::triggered, this,
		&MainWindow::showToolBarConfigDialog);
	connect(
		m_statusChatButton, &QToolButton::clicked, toggleChat,
		&QAction::trigger);

	connect(
		m_chatbox, &widgets::ChatBox::requestUserInfo, this,
		&MainWindow::showUserInfoDialog);
	connect(
		m_chatbox, &widgets::ChatBox::requestCurrentBrush, this,
		&MainWindow::requestCurrentBrush);
	connect(
		m_chatbox, &widgets::ChatBox::expandedChanged, toggleChat,
		&QAction::setChecked);
	connect(
		m_chatbox, &widgets::ChatBox::expandedChanged, m_statusChatButton,
		&QToolButton::hide);
	connect(
		m_chatbox, &widgets::ChatBox::expandPlease, toggleChat,
		&QAction::trigger);

	connect(toggleChat, &QAction::triggered, this, [this, cfg](bool show) {
		if(m_smallScreenMode) {
			sendToggleAction(int(HudAction::Type::ToggleChat));
		} else {
			if(show) {
				QByteArray state = cfg->getLastWindowViewState();
				if(!state.isEmpty()) {
					m_splitter->restoreState(state);
				}

				if(m_chatbox->isCollapsed()) {
					int h = height();
					m_splitter->setSizes({h * 2 / 3, h / 3});
				}

				m_chatbox->focusInput();
				m_saveSplitterDebounce.start();
			} else {
				saveSplitterState();
				m_splitter->setSizes({1, 0});
				m_canvasView->viewWidget()->setFocus();
			}
		}
	});
	connect(
		m_chatbox, &widgets::ChatBox::muteChanged, this,
		&MainWindow::setNotificationsMuted);

	connect(
		smallScreenSideToolbar, &QAction::triggered, this,
		&MainWindow::updateSmallScreenToolBarVisibility);
	connect(
		smallScreenBottomToolbar, &QAction::triggered, this,
		&MainWindow::updateSmallScreenToolBarVisibility);
	connect(
		showrulers, &QAction::toggled, m_canvasFrame,
		&widgets::CanvasFrame::setShowRulers);
	connect(
		showactionbar, &QAction::triggered, this,
		std::bind(&MainWindow::setActionBarEnabled, this, _1, true));
	connect(
		showselectionmask, &QAction::toggled, this,
		&MainWindow::updateSelectionMaskVisibility);
	connect(
		setselectionmaskcolor, &QAction::triggered, this,
		&MainWindow::showSelectionMaskColorPicker);

	QActionGroup *actionBarLocations = new QActionGroup(this);
	actionBarLocations->addAction(actionbartopleft);
	actionBarLocations->addAction(actionbartopcenter);
	actionBarLocations->addAction(actionbartopright);
	actionBarLocations->addAction(actionbarbottomleft);
	actionBarLocations->addAction(actionbarbottomcenter);
	actionBarLocations->addAction(actionbarbottomright);
	connect(
		actionBarLocations, &QActionGroup::triggered, this,
		&MainWindow::onActionBarLocationActionTriggered);

	m_canvasView->connectActions(
		{moveleft,		moveright,		moveup,			 movedown,
		 zoomin,		zoomincenter,	zoomout,		 zoomoutcenter,
		 zoomorig,		zoomorigcenter, zoomfit,		 zoomfitwidth,
		 zoomfitheight, rotateorig,		rotatecw,		 rotateccw,
		 viewflip,		viewmirror,		showgrid,		 showusermarkers,
		 showusernames, showuserlayers, showuseravatars, evadeusercursors});

#ifdef SINGLE_MAIN_WINDOW
	connect(fittoscreen, &QAction::triggered, this, &MainWindow::refitWindow);
#endif
#if (!defined(Q_OS_MACOS) && !defined(SINGLE_MAIN_WINDOW)) ||                  \
	defined(__EMSCRIPTEN__)
	connect(
		fullscreen, &QAction::triggered, this, &MainWindow::toggleFullscreen);
#endif
	// clang-format off

	connect(showannotations, &QAction::toggled, this, &MainWindow::setShowAnnotations);
	connect(showlasers, &QAction::toggled, this, &MainWindow::setShowLaserTrails);

	m_viewstatus->setActions(viewflip, viewmirror, rotateorig, {zoomorig, zoomfit, zoomfitwidth, zoomfitheight});

	// clang-format on
	QMenu *viewmenu = menuBar()->addMenu(tr("View"));
#if defined(Q_OS_ANDROID) && defined(KRITA_QT_SCREEN_DENSITY_ADJUSTMENT)
	viewmenu->addAction(interfaceScaleAction);
#endif
	viewmenu->addAction(layoutsAction);
	m_desktopModeActions->addAction(layoutsAction);
	viewmenu->addAction(toolbartoggles);
	viewmenu->addAction(docktoggles);
	m_desktopModeActions->addAction(docktoggles);
	viewmenu->addAction(toggleChat);
	m_desktopModeActions->addAction(toggleChat);
	viewmenu->addAction(smallScreenSideToolbar);
	m_smallScreenModeActions->addAction(smallScreenSideToolbar);
	viewmenu->addAction(smallScreenBottomToolbar);
	m_smallScreenModeActions->addAction(smallScreenBottomToolbar);
	viewmenu->addAction(smallScreenLeftyMode);
	m_smallScreenModeActions->addAction(smallScreenLeftyMode);
	viewmenu->addSeparator();

	QMenu *zoommenu = viewmenu->addMenu(tr("&Zoom"));
	zoommenu->addAction(zoomin);
	zoommenu->addAction(zoomout);
	zoommenu->addAction(zoomorig);
	zoommenu->addAction(zoomfit);
	zoommenu->addAction(zoomfitwidth);
	zoommenu->addAction(zoomfitheight);

	QMenu *rotatemenu = viewmenu->addMenu(tr("Rotation"));
	rotatemenu->addAction(rotateorig);
	rotatemenu->addAction(rotatecw);
	rotatemenu->addAction(rotateccw);

	viewmenu->addAction(viewflip);
	viewmenu->addAction(viewmirror);

	viewmenu->addSeparator();

	m_layerViewNormal = makeAction("layerviewnormal", tr("Normal View"))
							.statusTip(tr("Show all layers normally"))
							.noDefaultShortcut()
							.checkable()
							.checked();
	m_layerViewCurrentLayer =
		makeAction("layerviewcurrentlayer", tr("Layer View"))
			.statusTip(tr("Show only the current layer"))
			.shortcut("Home")
			.checkable();
	m_layerViewCurrentGroup =
		makeAction("layerviewcurrentgroup", tr("Group View"))
			.statusTip(tr("Show only the current parent layer group"))
			.shortcut("Ctrl+Home")
			.checkable();
	m_layerViewCurrentFrame =
		makeAction("layerviewcurrentframe", tr("Frame View"))
			.statusTip(tr("Show only layers in the current frame"))
			.shortcut("Shift+Home")
			.checkable();
	QAction *layerViewNotices =
		makeAction("layerviewnotices", tr("On-canvas view mode notices"))
			.noDefaultShortcut()
			.checkable();
	QAction *layerUncensor =
		makeAction("layerviewuncensor", tr("Show Censored Layers"))
			.noDefaultShortcut()
			.checkable();
	m_lastLayerViewMode = m_layerViewNormal;

	QActionGroup *layerViewModeGroup = new QActionGroup(this);
	layerViewModeGroup->setExclusive(true);
	layerViewModeGroup->addAction(m_layerViewNormal);
	layerViewModeGroup->addAction(m_layerViewCurrentLayer);
	layerViewModeGroup->addAction(m_layerViewCurrentGroup);
	layerViewModeGroup->addAction(m_layerViewCurrentFrame);

	QMenu *layerViewMenu = viewmenu->addMenu(tr("Layer View Mode"));
	layerViewMenu->addAction(m_layerViewNormal);
	layerViewMenu->addAction(m_layerViewCurrentLayer);
	layerViewMenu->addAction(m_layerViewCurrentGroup);
	layerViewMenu->addAction(m_layerViewCurrentFrame);
	layerViewMenu->addSeparator();
	layerViewMenu->addAction(layerViewNotices);
	viewmenu->addAction(layerUncensor);

	// clang-format off
	connect(layerViewModeGroup, &QActionGroup::triggered, this, &MainWindow::toggleLayerViewMode);
	connect(layerUncensor, &QAction::toggled, this, &MainWindow::updateLayerViewMode);

	viewmenu->addSeparator();
	QMenu *userpointermenu = viewmenu->addMenu(tr("User Pointers"));
	userpointermenu->addAction(showusermarkers);
	userpointermenu->addAction(showlasers);
	userpointermenu->addSeparator();
	userpointermenu->addAction(showusernames);
	userpointermenu->addAction(showuserlayers);
	userpointermenu->addAction(showuseravatars);
	userpointermenu->addAction(evadeusercursors);

	QMenu *stayTimeMenu = userpointermenu->addMenu(tr("Stay Time"));
	QActionGroup *stayTimeGroup = new QActionGroup(this);
	stayTimeGroup->setExclusive(true);
	QPair<QString, int> stayTimeActions[] = {
		{tr("1 Second", "user pointer stay time"), 1000},
		{tr("10 Seconds", "user pointer stay time"), 10000},
		{tr("1 Minute", "user pointer stay time"), 60000},
		{tr("1 Hour", "user pointer stay time"), 3600000},
		{tr("Forever", "user pointer stay time"), -1},
	};
	int userMarkerPersistence = cfg->getUserMarkerPersistence();
	for(const QPair<QString, int> &p : stayTimeActions) {
		QAction *action = stayTimeMenu->addAction(p.first);
		action->setCheckable(true);
		int persistence = p.second;
		action->setChecked(userMarkerPersistence == persistence);
		stayTimeGroup->addAction(action);
		connect(
			action, &QAction::toggled, this, [cfg, persistence](bool checked) {
				if(checked) {
					cfg->setUserMarkerPersistence(persistence);
				}
			});
	}

	// clang-format on
	viewmenu->addAction(showannotations);

	viewmenu->addAction(showgrid);
	viewmenu->addAction(showrulers);
	viewmenu->addAction(showselectionmask);
	viewmenu->addAction(setselectionmaskcolor);

	viewmenu->addSeparator();
	viewmenu->addAction(showactionbar);

	m_actionBarLocationMenu =
		viewmenu->addMenu(tr("Selection Action Bar Location"));
	m_actionBarLocationMenu->addActions(actionBarLocations->actions());

	viewmenu->addSeparator();
#ifdef SINGLE_MAIN_WINDOW
	viewmenu->addAction(fittoscreen);
#endif
#if (!defined(Q_OS_MACOS) && !defined(SINGLE_MAIN_WINDOW)) ||                  \
	defined(__EMSCRIPTEN__)
	viewmenu->addAction(fullscreen);
#	ifdef __EMSCRIPTEN__
	connect(viewmenu, &QMenu::aboutToShow, this, [fullscreen] {
		QSignalBlocker blocker(fullscreen);
		fullscreen->setEnabled(browser::isFullscreenSupported());
		fullscreen->setChecked(browser::isFullscreen());
	});
#	else
	connect(viewmenu, &QMenu::aboutToShow, this, [this, fullscreen] {
		QSignalBlocker blocker(fullscreen);
		fullscreen->setChecked(windowState().testFlag(Qt::WindowFullScreen));
	});
#	endif
#endif
	// clang-format off

	//
	// Layer menu
	//
	QAction *layerAdd = makeAction("layeradd", tr("New Layer")).shortcut("Shift+Ctrl+Insert").icon("list-add");
	QAction *groupAdd = makeAction("groupadd", tr("New Layer Group")).icon("folder-new").noDefaultShortcut();
	QAction *layerDupe = makeAction("layerdupe", tr("Duplicate Layer")).icon("edit-copy").noDefaultShortcut();
	QAction *layerMerge = makeAction("layermerge", tr("Merge Layer")).icon("arrow-down-double").noDefaultShortcut();
	// clang-format on
	QVector<QAction *> layerColors;
	QActionGroup *selectLayerByColor = new QActionGroup(this);
	selectLayerByColor->setExclusive(false);
	for(const utils::MarkerColor &mc : utils::markerColors()) {
		QIcon markerIcon = utils::makeColorIcon(16, mc.color);
		layerColors.append(makeAction(mc.layerActionName, mc.layerActionText)
							   .icon(markerIcon)
							   .property("markercolor", mc.color)
							   .noDefaultShortcut());
		if(mc.layerSelectActionName) {
			selectLayerByColor->addAction(
				makeAction(mc.layerSelectActionName, mc.layerSelectActionText)
					.icon(markerIcon)
					.property("markercolor", mc.color)
					.noDefaultShortcut());
		}
	}
	// clang-format off
	QAction *layerProperties = makeAction("layerproperties", tr("Layer Properties…")).icon("configure").noDefaultShortcut();
	QAction *layerDelete = makeAction("layerdelete", tr("Delete Layer")).icon("trash-empty").noDefaultShortcut();
	QAction *layerVisibilityToggle = makeAction("layervisibilitytoggle", tr("Toggle Layer &Visibility")).icon("view-visible").noDefaultShortcut();
	QAction *layerSketchToggle = makeAction("layersketchtoggle", tr("Toggle Layer &Sketch Mode")).icon("draw-freehand").noDefaultShortcut();
	QAction *layerSetFillSource = makeAction("layersetfillsource", tr("Set as Fill Source")).icon("tag").noDefaultShortcut();
	QAction *layerClearFillSource = makeAction("layerclearfillsource", tr("Clear Fill Source")).icon("tag-delete").noDefaultShortcut();

	// clang-format on
	QAction *layerAlphaBlend =
		makeAction(
			"layeralphablend", QCoreApplication::translate(
								   "dialogs::LayerProperties", "Blend alpha"))
			.checkable()
			.checked()
			.noDefaultShortcutWithTitle(tr("Set layer blend alpha"));
	QAction *layerAlphaPreserve =
		makeAction(
			"layeralphapreserve",
			QCoreApplication::translate(
				"dialogs::LayerProperties", "Inherit alpha"))
			.checkable()
			.noDefaultShortcutWithTitle(tr("Set layer inherit alpha"));
	QAction *layerAlphaPreserveToggle =
		makeAction("layeralphapreservetoggle", tr("Toggle layer inherit alpha"))
			.noDefaultShortcut();
	QAction *layerClip =
		makeAction(
			"layerclip", QCoreApplication::translate(
							 "dialogs::LayerProperties", "Clip to layer below"))
			.checkable()
			.noDefaultShortcutWithTitle(tr("Set clip to layer below"));
	QAction *layerClipToggle =
		makeAction("layercliptoggle", tr("Toggle clip to layer below"))
			.noDefaultShortcut();
	QActionGroup *layerAlphaGroup = new QActionGroup(this);
	layerAlphaGroup->addAction(layerAlphaBlend);
	layerAlphaGroup->addAction(layerAlphaPreserve);
	layerAlphaGroup->addAction(layerClip);
	QAction *layerAutomaticAlphaPreserve =
		makeAction(
			"layerautomaticalphapreserve", tr("Automatically inherit alpha"))
			.statusTip(tr("Inherit and preserve alpha based on blend mode"))
			.checkable()
			.noDefaultShortcut();

	QAction *layerAlphaLock =
		makeAction("layeralphalock", tr("Alpha lock layer for you"))
			.checkable()
			.noDefaultShortcut();
	QAction *layerCensor = makeAction("layercensor", tr("Censor layer"))
							   .checkable()
							   .noDefaultShortcut();
	QAction *layerCensorLocal =
		makeAction("layercensorlocal", tr("Block layer (censor for you)"))
			.checkable()
			.noDefaultShortcut();
	QAction *layerLockAll =
		makeAction("layerlockall", tr("Lock layer entirely"))
			.checkable()
			.noDefaultShortcut();
	QAction *layerLockContent =
		makeAction("layerlockcontent", tr("Lock layer content"))
			.checkable()
			.noDefaultShortcut();
	QAction *layerLockProps =
		makeAction("layerlockprops", tr("Lock layer properties"))
			.checkable()
			.noDefaultShortcut();
	QAction *layerLockMove =
		makeAction("layerlockmove", tr("Lock layer position"))
			.checkable()
			.noDefaultShortcut();

	QAction *layerUpAct = makeAction("layer-up", tr("Select Above"))
							  .shortcutWithTitle(
								  tr("Select Layer Above"),
								  QKeySequence(QStringLiteral("Shift+X")))
							  .autoRepeat();
	QAction *layerDownAct =
		makeAction("layer-down", tr("Select Below"))
			.shortcutWithTitle(
				tr("Select Layer Below"), QStringLiteral("Shift+Z"))
			.autoRepeat();

	QAction *layerCheckToggle =
		makeAction("layerchecktoggle", tr("&Toggle Layer Check State"))
			.noDefaultShortcut();
	QAction *layerCheckAll =
		makeAction("layercheckall", tr("&Check All")).noDefaultShortcut();
	QAction *layerUncheckAll =
		makeAction("layeruncheckall", tr("&Uncheck All")).noDefaultShortcut();
	// clang-format off

	connect(layerUpAct, &QAction::triggered, m_dockLayers, &docks::LayerList::selectAbove);
	connect(layerDownAct, &QAction::triggered, m_dockLayers, &docks::LayerList::selectBelow);

	// clang-format on
	QMenu *layerMenu = menuBar()->addMenu(tr("Layer"));
	layerMenu->addAction(layerAdd);
	layerMenu->addAction(groupAdd);
	layerMenu->addAction(layerDupe);
	layerMenu->addAction(layerMerge);
	layerMenu->addAction(layerDelete);
	QMenu *layerColorMenu = layerMenu->addMenu(
		utils::makeColorIcon(16, QColor()), tr("Layer Color Marker"));
	for(QAction *layerColor : layerColors) {
		layerColorMenu->addAction(layerColor);
	}
	layerMenu->addAction(layerProperties);
	layerMenu->addAction(layerVisibilityToggle);
	layerMenu->addAction(layerSketchToggle);
	layerMenu->addAction(layerSetFillSource);
	layerMenu->addAction(layerClearFillSource);

	layerMenu->addSeparator();
	layerMenu->addAction(layerAlphaBlend);
	layerMenu->addAction(layerAlphaPreserve);
	layerMenu->addAction(layerClip);
	layerMenu->addAction(layerAutomaticAlphaPreserve);

	layerMenu->addSeparator();
	QMenu *layerLockMenu =
		layerMenu->addMenu(QIcon::fromTheme("object-locked"), tr("&Locks"));
	layerLockMenu->addAction(layerAlphaLock);
	layerLockMenu->addSeparator();
	layerLockMenu->addAction(layerLockAll);
	layerLockMenu->addAction(layerLockContent);
	layerLockMenu->addAction(layerLockProps);
	layerLockMenu->addAction(layerLockMove);
	layerMenu->addAction(layerCensor);
	layerMenu->addAction(layerCensorLocal);

	layerMenu->addSeparator();
	layerMenu->addAction(layerUpAct);
	layerMenu->addAction(layerDownAct);

	layerMenu->addSeparator();
	layerMenu->addAction(layerCheckToggle);
	layerMenu->addAction(layerCheckAll);
	layerMenu->addAction(layerUncheckAll);

	connect(
		layerMenu, &QMenu::aboutToShow, m_dockLayers,
		&docks::LayerList::updateLayerColorMenuIcon);

	//
	// Select menu
	//
	QAction *selectall = makeAction("selectall", tr("Select &All"))
							 .shortcut(QKeySequence::SelectAll)
							 .icon("edit-select-all");
	QAction *selectnone =
		makeAction("selectnone", tr("&Deselect"))
			.shortcut(QKeySequence("Ctrl+Shift+A"), QKeySequence("Ctrl+D"))
			.icon("edit-select-none");
	QAction *selectinvert = makeAction("selectinvert", tr("&Invert Selection"))
								.noDefaultShortcut()
								.icon("edit-select-invert");
	QAction *selectlayerbounds =
		makeAction("selectlayerbounds", tr("Select Layer &Bounds"))
			.shortcut(Qt::SHIFT | Qt::Key_B)
			.icon("select-rectangular");
	QAction *selectlayercontents =
		makeAction("selectlayercontents", tr("&Layer to Selection"))
			.shortcut(Qt::SHIFT | Qt::Key_L)
			.icon("edit-image");
	QAction *selectalter =
		//: "Feather" is a verb here, referring to blurring the selection.
		makeAction("selectalter", tr("&Expand/Shrink/Feather Selection"))
			.noDefaultShortcut()
			.icon(QStringLiteral("zoom-in"));
	QAction *fillfgarea = makeAction("fillfgarea", tr("Fill Selection"))
							  .shortcut(CTRL_KEY | Qt::Key_Comma);
	QAction *recolorarea = makeAction("recolorarea", tr("Recolor Selection"))
							   .shortcut(CTRL_KEY | Qt::SHIFT | Qt::Key_Comma);
	QAction *colorerasearea =
		makeAction("colorerasearea", tr("Color Erase Selection"))
			.shortcut(Qt::SHIFT | Qt::Key_Delete);
	QAction *lightnesstoalphaarea =
		makeAction("lightnesstoalphaarea", tr("Selection Lightness to Alpha"))
			.noDefaultShortcut();
	QAction *darknesstoalphaarea =
		makeAction("darknesstoalphaarea", tr("Selection Darkness to Alpha"))
			.noDefaultShortcut();
	QAction *selectcrop =
		makeAction("selectcrop", tr("Cr&op canvas to selection/transform…"))
			.icon(QStringLiteral("drawpile_crop"))
			.noDefaultShortcut();
	QAction *starttransform =
		makeAction("starttransform", tr("&Transform"))
			.shortcut("T")
			.icon("drawpile_transform")
			.statusTip(
				tr("Transform the selection, switch back tools afterwards"));
	QAction *starttransformmask =
		makeAction("starttransformmask", tr("Transform Selection &Mask"))
			.icon("transform-crop-and-resize")
			.statusTip(
				tr("Transform only the selection mask itself, switch "
				   "back tools afterwards"));
	QAction *startliquify =
		makeAction("startliquify", tr("Li&quify"))
			.shortcut("Q")
			.icon("drawpile_liquify")
			.statusTip(
				tr("Liquify the selection, switch back tools afterwards"));
	QAction *transformmirror =
		makeAction("transformmirror", tr("&Mirror Transform"))
			.icon("drawpile_mirror")
			.statusTip(tr("Mirror the transformed image horizontally"))
			.noDefaultShortcutWithSearchText(
				tr("mirror/flip transformed image horizontally"));
	QAction *transformflip =
		makeAction("transformflip", tr("&Flip Transform"))
			.icon("drawpile_flip")
			.statusTip(tr("Flip the transformed image upside-down"))
			.noDefaultShortcutWithSearchText(
				tr("mirror/flip transformed image vertically"));
	QAction *transformrotatecw =
		makeAction("transformrotatecw", tr("&Rotate Transform Clockwise"))
			.icon("drawpile_rotate_right")
			.noDefaultShortcut();
	QAction *transformrotateccw =
		makeAction(
			"transformrotateccw", tr("Rotate Transform &Counter-Clockwise"))
			.icon("drawpile_rotate_left")
			.noDefaultShortcut();
	QAction *transformshrinktoview =
		makeAction("transformshrinktoview", tr("Shrink Transform to &Fit View"))
			.icon("zoom-out")
			.noDefaultShortcut();
	QAction *stamp =
		makeAction("stamp", tr("&Stamp Transform/Liquify"))
			.statusTip(tr("Apply the transform or liquify and keep going"))
			.shortcut("Ctrl+T");
	QAction *editselection =
		makeAction("editselection", tr("Dra&w on Selection"))
			.checkable()
			.noDefaultShortcut();
	QAction *maskselection =
		makeAction(
			"maskselection", tr("Mas&k Strokes/Shape Fills by Selection"))
			.statusTip(tr("Keep brush strokes inside the selection mask"))
			.checkable()
			.checked()
			.noDefaultShortcut();

	m_currentdoctools->addAction(selectall);
	m_currentdoctools->addAction(selectnone);
	m_currentdoctools->addAction(selectinvert);
	m_currentdoctools->addAction(selectlayerbounds);
	m_currentdoctools->addAction(selectlayercontents);
	m_currentdoctools->addAction(selectalter);
	m_currentdoctools->addAction(editselection);

	m_putimagetools->addAction(fillfgarea);
	m_putimagetools->addAction(recolorarea);
	m_putimagetools->addAction(colorerasearea);
	m_putimagetools->addAction(lightnesstoalphaarea);
	m_putimagetools->addAction(darknesstoalphaarea);
	m_putimagetools->addAction(stamp);

	m_resizetools->addAction(selectcrop);

	connect(selectall, &QAction::triggered, m_doc, &Document::selectAll);
	connect(
		selectnone, &QAction::triggered, m_doc,
		std::bind(&Document::selectNone, m_doc, true));
	connect(selectinvert, &QAction::triggered, m_doc, &Document::selectInvert);
	connect(
		selectlayerbounds, &QAction::triggered, m_doc,
		&Document::selectLayerBounds);
	connect(
		selectlayercontents, &QAction::triggered, m_doc,
		&Document::selectLayerContents);
	connect(
		selectalter, &QAction::triggered, this,
		&MainWindow::showAlterSelectionDialog);
	connect(selectcrop, &QAction::triggered, resize, &QAction::trigger);
	connect(
		fillfgarea, &QAction::triggered, this,
		std::bind(
			&MainWindow::fillAreaWithBlendMode, this, DP_BLEND_MODE_NORMAL));
	connect(
		recolorarea, &QAction::triggered, this,
		std::bind(
			&MainWindow::fillAreaWithBlendMode, this, DP_BLEND_MODE_RECOLOR));
	connect(
		colorerasearea, &QAction::triggered, this,
		std::bind(
			&MainWindow::fillAreaWithBlendMode, this,
			DP_BLEND_MODE_COLOR_ERASE));
	connect(
		lightnesstoalphaarea, &QAction::triggered, this,
		std::bind(
			&MainWindow::fillAreaWithBlendMode, this,
			DP_BLEND_MODE_LIGHT_TO_ALPHA));
	connect(
		darknesstoalphaarea, &QAction::triggered, this,
		std::bind(
			&MainWindow::fillAreaWithBlendMode, this,
			DP_BLEND_MODE_DARK_TO_ALPHA));
	connect(
		stamp, &QAction::triggered, m_doc->toolCtrl(),
		&tools::ToolController::stamp);
	connect(
		starttransform, &QAction::triggered, m_dockToolSettings,
		&docks::ToolSettings::startTransformMoveActiveLayer);
	connect(
		starttransformmask, &QAction::triggered, m_dockToolSettings,
		&docks::ToolSettings::startTransformMoveMask);
	connect(
		startliquify, &QAction::triggered, m_dockToolSettings,
		&docks::ToolSettings::startLiquifyActiveLayer);
	connect(
		editselection, &QAction::triggered, m_doc->toolCtrl(),
		&tools::ToolController::setSelectionEditActive);
	connect(
		m_doc->toolCtrl(), &tools::ToolController::selectionEditActiveChanged,
		editselection, &QAction::setChecked);
	connect(
		m_doc->toolCtrl(), &tools::ToolController::selectionEditActiveChanged,
		this, &MainWindow::updateSelectTransformActions);
	connect(
		m_doc->toolCtrl(), &tools::ToolController::selectionEditActiveChanged,
		this, &MainWindow::updateSelectionMaskVisibility);
	connect(
		maskselection, &QAction::triggered, m_doc->toolCtrl(),
		&tools::ToolController::setSelectionMaskingEnabled);

	QMenu *selectMenu = menuBar()->addMenu(tr("Selection"));
	selectMenu->addAction(selectall);
	selectMenu->addAction(selectnone);
	selectMenu->addAction(selectinvert);
	selectMenu->addAction(selectlayerbounds);
	selectMenu->addAction(selectlayercontents);
	selectMenu->addAction(selectalter);
	selectMenu->addSeparator();
	selectMenu->addAction(cleararea);
	selectMenu->addAction(fillfgarea);
	selectMenu->addAction(recolorarea);
	selectMenu->addAction(colorerasearea);
	selectMenu->addAction(lightnesstoalphaarea);
	selectMenu->addAction(darknesstoalphaarea);
	selectMenu->addAction(selectcrop);
	selectMenu->addSeparator();
	selectMenu->addAction(starttransform);
	selectMenu->addAction(starttransformmask);
	selectMenu->addAction(startliquify);
	selectMenu->addAction(transformmirror);
	selectMenu->addAction(transformflip);
	selectMenu->addAction(transformrotatecw);
	selectMenu->addAction(transformrotateccw);
	selectMenu->addAction(transformshrinktoview);
	selectMenu->addAction(stamp);
	selectMenu->addSeparator();
	selectMenu->addAction(editselection);
	selectMenu->addAction(showselectionmask);
	selectMenu->addAction(setselectionmaskcolor);
	selectMenu->addAction(maskselection);

	m_dockToolSettings->gradientSettings()->setActions(
		selectall, selectlayerbounds);
	m_dockToolSettings->transformSettings()->setActions(
		transformmirror, transformflip, transformrotatecw, transformrotateccw,
		transformshrinktoview, stamp);

	//
	// Animation menu
	//
	QAction *showFlipbook = makeAction("showflipbook", tr("Flipbook"))
								.icon("media-playback-start")
								.statusTip(tr("Show animation preview window"))
								.shortcut("Ctrl+F");
	QAction *animationProperties =
		makeAction("frame-count-set", tr("Change Frame Range or FPS..."))
			.icon("kdenlive-show-video")
			.noDefaultShortcut();
	QAction *timelineToolNormal =
		makeAction("timeline-tool-normal", tr("Edit"))
			.icon(QStringLiteral("cursor-arrow"))
			.noDefaultShortcutWithTitle(tr("Timeline tool: edit"))
			.checkable()
			.checked();
	QAction *timelineToolSelect =
		makeAction("timeline-tool-select", tr("Select"))
			.icon(QStringLiteral("draw-highlight"))
			.noDefaultShortcutWithTitle(tr("Timeline tool: select"))
			.checkable();
	QAction *timelineToolExposure =
		makeAction("timeline-tool-exposure", tr("Exposure"))
			.icon(QStringLiteral("drawpile_exposure"))
			.noDefaultShortcutWithTitle(tr("Timeline tool: exposure"))
			.checkable();
	QAction *timelineZoomIn =
		makeAction("timeline-zoom-in", tr("Zoom in"))
			.icon(QStringLiteral("zoom-in"))
			.noDefaultShortcutWithTitle(tr("Timeline: zoom in"))
			.autoRepeat();
	QAction *timelineZoomOut =
		makeAction("timeline-zoom-out", tr("Zoom out"))
			.icon(QStringLiteral("zoom-out"))
			.noDefaultShortcutWithTitle(tr("Timeline: zoom out"))
			.autoRepeat();
	QAction *timelineZoomReset =
		makeAction("timeline-zoom-reset", tr("Reset zoom"))
			.icon(QStringLiteral("zoom-original"))
			.noDefaultShortcutWithTitle(tr("Timeline: reset zoom"));
	QAction *keyFrameSetLayer =
		makeAction(
			"key-frame-set-layer",
			tr("Set Key Frame(s) to Current Layer", nullptr, 1))
			.icon("keyframe")
			.shortcut("Ctrl+Shift+F");
	QAction *keyFrameSetEmpty =
		makeAction(
			"key-frame-set-empty", tr("Set Blank Key Frame(s)", nullptr, 1))
			.icon("keyframe-disable")
			.shortcut("Ctrl+Shift+B");
	QAction *keyFrameCut =
		makeAction("key-frame-cut", tr("Cut Key Frame(s)", nullptr, 1))
			.icon("edit-cut")
			.noDefaultShortcut();
	QAction *keyFrameCopy =
		makeAction("key-frame-copy", tr("Copy Key Frame(s)", nullptr, 1))
			.icon("edit-copy")
			.noDefaultShortcut();
	QAction *keyFramePaste =
		makeAction("key-frame-paste", tr("Paste Key Frame(s)", nullptr, 1))
			.icon("edit-paste")
			.noDefaultShortcut();
	QAction *keyFramePasteDeclone =
		makeAction(
			"key-frame-paste-declone", tr("Paste Decloned Key Frame Layers"))
			.icon("special_paste")
			.noDefaultShortcut();
	QVector<QAction *> keyFrameColors;
	for(const utils::MarkerColor &mc : utils::markerColors()) {
		keyFrameColors.append(
			makeAction(mc.keyFrameActionName, mc.keyFrameActionText)
				.icon(utils::makeColorIcon(16, mc.color))
				.property("markercolor", mc.color)
				.noDefaultShortcut());
	}
	QAction *keyFrameProperties =
		makeAction("key-frame-properties", tr("Key Frame Properties..."))
			.icon("configure")
			.shortcut("Ctrl+Shift+P");
	QAction *keyFrameDeleteLayer =
		makeAction("key-frame-delete", tr("Delete Key Frame(s)", nullptr, 1))
			.icon("keyframe-remove")
			.shortcut("Ctrl+Shift+G");
	QAction *keyFrameUnassign =
		makeAction(
			"key-frame-unassign", tr("Unassign Key Frame(s)", nullptr, 1))
			.icon("drawpile_keyframe_unlink")
			.noDefaultShortcut();
	QAction *keyFrameDeclone =
		makeAction("key-frame-declone", tr("Declone Key Frame Layers"))
			.icon("edit-clone-unlink")
			.noDefaultShortcut();
	QAction *keyFrameExposureIncrease =
		makeAction(
			"key-frame-exposure-increase",
			tr("Increase Exposure on Current Track"))
			.icon("sidebar-expand-left")
			.shortcut("Ctrl+Shift++");
	QAction *keyFrameExposureIncreaseAll =
		makeAction(
			"key-frame-exposure-increase-visible",
			tr("Increase Exposure on All Tracks"))
			.shortcut("Ctrl+Shift+Alt++");
	QAction *keyFrameExposureDecrease =
		makeAction(
			"key-frame-exposure-decrease",
			tr("Decrease Exposure on Current Track"))
			.icon("sidebar-collapse-left")
			.shortcut("Ctrl+Shift+-");
	QAction *keyFrameExposureDecreaseAll =
		makeAction(
			"key-frame-exposure-decrease-visible",
			tr("Decrease Exposure on All Tracks"))
			.shortcut("Ctrl+Shift+Alt+-");
	// clang-format off
	QAction *trackAdd = makeAction("track-add", tr("New Track")).icon("list-add").noDefaultShortcut();
	QAction *trackVisible = makeAction("track-visible", tr("Track Visible for You")).checkable().noDefaultShortcut();
	QAction *trackOnionSkin = makeAction("track-onion-skin", tr("Track Onion Skin for You")).checkable().shortcut("Ctrl+Shift+O");
	QAction *trackMoveLock = makeAction("track-move-lock", tr("Track Frame Move Locked for You")).checkable().noDefaultShortcut();
	QAction *trackDuplicate = makeAction("track-duplicate", tr("Duplicate Track")).icon("edit-copy").noDefaultShortcut();
	QAction *trackRetitle = makeAction("track-retitle", tr("Rename Track")).icon("edit-rename").noDefaultShortcut();
	QAction *trackDelete = makeAction("track-delete", tr("Delete Track")).icon("trash-empty").noDefaultShortcut();
	QAction *frameNext = makeAction("frame-next", tr("Next Frame")).icon("keyframe-next").shortcut("Ctrl+Shift+L").autoRepeat();
	QAction *framePrev = makeAction("frame-prev", tr("Previous Frame")).icon("keyframe-previous").shortcut("Ctrl+Shift+H").autoRepeat();
	QAction *frameNextClamp = makeAction("frame-next-clamp", tr("Next Frame Within Range")).icon("keyframe-next").noDefaultShortcut().autoRepeat();
	QAction *framePrevClamp = makeAction("frame-prev-clamp", tr("Previous Frame Within Range")).icon("keyframe-previous").noDefaultShortcut().autoRepeat();
	QAction *keyFrameNext = makeAction("key-frame-next", tr("Next Key Frame")).icon("keyframe-next").shortcut("Ctrl+Alt+Shift+L").autoRepeat();
	QAction *keyFramePrev = makeAction("key-frame-prev", tr("Previous Key Frame")).icon("keyframe-previous").shortcut("Ctrl+Alt+Shift+H").autoRepeat();
	QAction *trackAbove = makeAction("track-above", tr("Track Above")).icon("arrow-up").shortcut("Ctrl+Shift+K").autoRepeat();
	QAction *trackBelow = makeAction("track-below", tr("Track Below")).icon("arrow-down").shortcut("Ctrl+Shift+J").autoRepeat();

	// clang-format on
	QAction *keyFrameCreateLayer =
		makeAction(
			"key-frame-create-layer",
			//: Note that "layers" is always supposed to be plural! This may
			//: create multiple layers even on a single key frame.
			tr("Create Layers on Current Key Frame(s)", nullptr, 1))
			.icon(QStringLiteral("keyframe-add"))
			.shortcut(QStringLiteral("Ctrl+Shift+R"));
	// clang-format off
	QAction *keyFrameCreateLayerNext = makeAction("key-frame-create-layer-next", tr("Create Layers on Next Key Frame")).icon("keyframe-next").shortcut("Ctrl+Shift+T");
	QAction *keyFrameCreateLayerPrev = makeAction("key-frame-create-layer-prev", tr("Create Layers on Previous Key Frame")).icon("keyframe-previous").shortcut("Ctrl+Shift+E");
	// clang-format on
	QAction *keyFrameCreateGroup =
		makeAction(
			"key-frame-create-group",
			tr("Create Layer Group(s) on Current Key Frame(s)", nullptr, 1))
			.icon(QStringLiteral("keyframe-add"))
			.noDefaultShortcut();
	// clang-format off
	QAction *keyFrameCreateGroupNext = makeAction("key-frame-create-group-next", tr("Create Group on Next Key Frame")).icon("keyframe-next").noDefaultShortcut();
	QAction *keyFrameCreateGroupPrev = makeAction("key-frame-create-group-prev", tr("Create Group on Previous Key Frame")).icon("keyframe-previous").noDefaultShortcut();
	QAction *keyFrameDuplicateNext = makeAction("key-frame-duplicate-next", tr("Duplicate to Next Key Frame")).icon("keyframe-next").shortcut("Ctrl+Alt+Shift+T");
	QAction *keyFrameDuplicatePrev = makeAction("key-frame-duplicate-prev", tr("Duplicate to Previous Key Frame")).icon("keyframe-previous").shortcut("Ctrl+Alt+Shift+E");

	QActionGroup *timelineToolGroup = new QActionGroup(this);
	timelineToolGroup->addAction(timelineToolNormal);
	timelineToolGroup->addAction(timelineToolSelect);
	timelineToolGroup->addAction(timelineToolExposure);

	QActionGroup *layerKeyFrameGroup = new QActionGroup{this};
	layerKeyFrameGroup->addAction(keyFrameCreateLayer);
	layerKeyFrameGroup->addAction(keyFrameCreateLayerNext);
	layerKeyFrameGroup->addAction(keyFrameCreateLayerPrev);
	layerKeyFrameGroup->addAction(keyFrameCreateGroup);
	layerKeyFrameGroup->addAction(keyFrameCreateGroupNext);
	layerKeyFrameGroup->addAction(keyFrameCreateGroupPrev);
	layerKeyFrameGroup->addAction(keyFrameDuplicateNext);
	layerKeyFrameGroup->addAction(keyFrameDuplicatePrev);

	QMenu *animationMenu = menuBar()->addMenu(tr("Animation"));
	animationMenu->addAction(showFlipbook);
	animationMenu->addAction(animationProperties);
	animationMenu->addAction(exportAnimation);
	animationMenu->addSeparator();
	animationMenu->addAction(keyFrameSetLayer);
	animationMenu->addAction(keyFrameSetEmpty);
	animationMenu->addAction(keyFrameCut);
	animationMenu->addAction(keyFrameCopy);
	animationMenu->addAction(keyFramePaste);
	animationMenu->addAction(keyFramePasteDeclone);
	QMenu *animationKeyFrameColorMenu = animationMenu->addMenu(
		utils::makeColorIcon(16, QColor()), tr("Key Frame Color Marker"));
	for(QAction *keyFrameColor : keyFrameColors) {
		animationKeyFrameColorMenu->addAction(keyFrameColor);
	}
	animationMenu->addAction(keyFrameProperties);
	animationMenu->addAction(keyFrameDeleteLayer);
	animationMenu->addAction(keyFrameUnassign);
	animationMenu->addAction(keyFrameDeclone);
	animationMenu->addSeparator();
	animationMenu->addAction(keyFrameExposureIncrease);
	animationMenu->addAction(keyFrameExposureIncreaseAll);
	animationMenu->addAction(keyFrameExposureDecrease);
	animationMenu->addAction(keyFrameExposureDecreaseAll);
	animationMenu->addSeparator();
	QMenu *animationLayerMenu = animationMenu->addMenu(
		QIcon::fromTheme("layer-visible-on"), tr("Create Layers on Key Frame"));
	animationLayerMenu->addAction(keyFrameCreateLayer);
	animationLayerMenu->addAction(keyFrameCreateLayerNext);
	animationLayerMenu->addAction(keyFrameCreateLayerPrev);
	QMenu *animationGroupMenu = animationMenu->addMenu(
		QIcon::fromTheme("folder"), tr("Create Group on Key Frame"));
	animationGroupMenu->addAction(keyFrameCreateGroup);
	animationGroupMenu->addAction(keyFrameCreateGroupNext);
	animationGroupMenu->addAction(keyFrameCreateGroupPrev);
	QMenu *animationDuplicateMenu = animationMenu->addMenu(
		QIcon::fromTheme("edit-copy"), tr("Duplicate Key Frame"));
	animationDuplicateMenu->addAction(keyFrameDuplicateNext);
	animationDuplicateMenu->addAction(keyFrameDuplicatePrev);
	animationMenu->addSeparator();
	animationMenu->addAction(trackAdd);
	animationMenu->addAction(trackDuplicate);
	animationMenu->addAction(trackRetitle);
	animationMenu->addAction(trackDelete);
	animationMenu->addAction(trackVisible);
	animationMenu->addAction(trackOnionSkin);
	animationMenu->addAction(trackMoveLock);
	animationMenu->addSeparator();
	animationMenu->addAction(frameNext);
	animationMenu->addAction(framePrev);
	animationMenu->addAction(frameNextClamp);
	animationMenu->addAction(framePrevClamp);
	animationMenu->addAction(keyFrameNext);
	animationMenu->addAction(keyFramePrev);
	animationMenu->addAction(trackAbove);
	animationMenu->addAction(trackBelow);

	m_currentdoctools->addAction(showFlipbook);
	m_dockLayers->setLayerEditActions({
		layerAdd,
		groupAdd,
		layerDupe,
		layerMerge,
		layerProperties,
		layerDelete,
		layerVisibilityToggle,
		layerSketchToggle,
		layerSetFillSource,
		layerClearFillSource,
		keyFrameSetLayer,
		keyFrameCreateLayer,
		keyFrameCreateLayerNext,
		keyFrameCreateLayerPrev,
		keyFrameCreateGroup,
		keyFrameCreateGroupNext,
		keyFrameCreateGroupPrev,
		keyFrameDuplicateNext,
		keyFrameDuplicatePrev,
		layerKeyFrameGroup,
		layerCheckToggle,
		layerCheckAll,
		layerUncheckAll,
		layerAlphaGroup,
		layerAlphaBlend,
		layerAlphaPreserve,
		layerAlphaPreserveToggle,
		layerClip,
		layerClipToggle,
		layerAutomaticAlphaPreserve,
		layerColorMenu,
		layerViewMenu,
		layerLockMenu,
		layerAlphaLock,
		layerLockAll,
		layerLockContent,
		layerLockProps,
		layerLockMove,
		layerCensor,
		layerCensorLocal,
		selectLayerByColor,
	});
	m_dockTimeline->setActions(
		{
			timelineToolGroup,
			timelineToolNormal,
			timelineToolSelect,
			timelineToolExposure,
			timelineZoomIn,
			timelineZoomOut,
			timelineZoomReset,
			keyFrameSetLayer,
			keyFrameSetEmpty,
			keyFrameCreateLayer,
			keyFrameCreateLayerNext,
			keyFrameCreateLayerPrev,
			keyFrameCreateGroup,
			keyFrameCreateGroupNext,
			keyFrameCreateGroupPrev,
			keyFrameDuplicateNext,
			keyFrameDuplicatePrev,
			keyFrameCut,
			keyFrameCopy,
			keyFramePaste,
			keyFramePasteDeclone,
			keyFrameProperties,
			keyFrameDeleteLayer,
			keyFrameUnassign,
			keyFrameDeclone,
			keyFrameExposureIncrease,
			keyFrameExposureIncreaseAll,
			keyFrameExposureDecrease,
			keyFrameExposureDecreaseAll,
			trackAdd,
			trackVisible,
			trackOnionSkin,
			trackMoveLock,
			trackDuplicate,
			trackRetitle,
			trackDelete,
			animationProperties,
			frameNext,
			framePrev,
			frameNextClamp,
			framePrevClamp,
			keyFrameNext,
			keyFramePrev,
			trackAbove,
			trackBelow,
			animationKeyFrameColorMenu,
			animationLayerMenu,
			animationGroupMenu,
			animationDuplicateMenu,
		},
		m_layerViewCurrentFrame, showFlipbook);
	m_dockToolSettings->fillSettings()->setActions(layerAutomaticAlphaPreserve);

	connect(showFlipbook, &QAction::triggered, this, &MainWindow::showFlipbook);
	connect(
		animationMenu, &QMenu ::aboutToShow, m_dockTimeline,
		&docks::Timeline::updateKeyFrameColorMenuIcon);
	// clang-format off

	//
	// Session menu
	//
	QAction *host = makeAction("hostsession", tr("&Host...")).statusTip(tr("Share your canvas with others")).noDefaultShortcut().icon("network-server");
	QAction *invite = makeAction("invitesession", tr("&Invite...")).statusTip(tr("Invite another user to this session")).noDefaultShortcut().icon("resource-group-new").disabled();
	QAction *join = makeAction("joinsession", tr("&Join...")).statusTip(tr("Join another user's drawing session")).noDefaultShortcut().icon("network-connect");
	QAction *browse = makeAction("browsesession", tr("&Browse...")).statusTip(tr("Browse session listings")).noDefaultShortcut().icon("edit-find");
	QAction *logout = makeAction("leavesession", tr("&Leave")).statusTip(tr("Leave this drawing session")).noDefaultShortcut().icon("network-disconnect").disabled();

	QAction *serverlog = makeAction("viewserverlog", tr("Event Log")).noDefaultShortcut();
	QAction *sessionSettings = makeAction("sessionsettings", tr("Settings...")).statusTip(tr("Change session settings, permissions, announcements and bans")).icon("configure").noDefaultShortcut().disabled();
	QAction *sessionUndoDepthLimit = makeAction("sessionundodepthlimit", tr("Undo Limit…")).noDefaultShortcut().disabled();

	QAction *gainop = makeAction("gainop", tr("Become Operator...")).noDefaultShortcut().disabled();
	QAction *resetsession = makeAction("resetsession", tr("&Reset...")).noDefaultShortcut().disabled();
	QAction *terminatesession = makeAction("terminatesession", tr("Terminate")).noDefaultShortcut();
	QAction *reportabuse = makeAction("reportabuse", tr("Report...")).noDefaultShortcut().disabled();

	QAction *locksession = makeAction("locksession", tr("Lock Everything")).statusTip(tr("Prevent changes to the canvas")).shortcut("F12").checkable();

	// clang-format on
	m_admintools->addAction(locksession);
	terminatesession->setEnabled(false);
	m_admintools->setEnabled(false);

	connect(host, &QAction::triggered, this, &MainWindow::host);
	connect(this, &MainWindow::hostSessionEnabled, host, &QAction::setEnabled);
	connect(invite, &QAction::triggered, this, &MainWindow::invite);
	connect(join, &QAction::triggered, this, &MainWindow::join);
	connect(browse, &QAction::triggered, this, &MainWindow::browse);
	connect(logout, &QAction::triggered, this, &MainWindow::leave);
	connect(
		sessionSettings, &QAction::triggered, this,
		&MainWindow::showSessionSettings);
	// clang-format off
	connect(sessionUndoDepthLimit, &QAction::triggered, this, &MainWindow::changeUndoDepthLimit);
	connect(serverlog, &QAction::triggered, m_serverLogDialog, [this](){
		utils::showWindow(m_serverLogDialog, shouldShowDialogMaximized());
	});
	connect(reportabuse, &QAction::triggered, this, &MainWindow::reportAbuse);
	connect(gainop, &QAction::triggered, this, &MainWindow::tryToGainOp);
	connect(locksession, &QAction::triggered, m_doc, &Document::sendLockSession);

	connect(m_doc, &Document::sessionOpwordChanged, this, [gainop, this](bool hasOpword) {
		gainop->setEnabled(hasOpword && !m_doc->canvas()->aclState()->amOperator());
	});

	connect(resetsession, &QAction::triggered, this, &MainWindow::resetSession);
	connect(terminatesession, &QAction::triggered, this, &MainWindow::terminateSession);

	QMenu *sessionmenu = menuBar()->addMenu(tr("Session"));
	sessionmenu->addAction(host);
	sessionmenu->addAction(invite);
	sessionmenu->addAction(join);
	sessionmenu->addAction(browse);
	sessionmenu->addAction(logout);
	sessionmenu->addSeparator();

	QMenu *modmenu = sessionmenu->addMenu(tr("Moderation"));
	modmenu->addAction(gainop);
	modmenu->addAction(terminatesession);
	modmenu->addAction(reportabuse);

	sessionmenu->addAction(resetsession);
	sessionmenu->addSeparator();
	sessionmenu->addAction(serverlog);
	sessionmenu->addAction(sessionSettings);
	sessionmenu->addAction(sessionUndoDepthLimit);
	sessionmenu->addAction(locksession);

	m_chatbox->setActions(invite, sessionSettings);

	//
	// Tools menu and toolbar
	//
	// clang-format on
	QAction *finishAction = makeAction("finishstroke", tr("Finish action"))
								.shortcut(Qt::Key_Return, Qt::Key_Enter);
	connect(
		finishAction, &QAction::triggered, m_doc->toolCtrl(),
		&tools::ToolController::finishMultipartDrawing);

	QAction *cancelAction = makeAction("cancelaction", tr("Cancel action"))
								.shortcut(Qt::Key_Escape);
	connect(
		cancelAction, &QAction::triggered, m_doc->toolCtrl(),
		&tools::ToolController::cancelMultipartDrawing);
	// clang-format off

	m_freehandAction = makeAction("toolbrush", tr("Freehand")).icon("draw-brush").statusTip(tr("Freehand brush tool")).shortcut("B").checkable();
	QAction *erasertool = makeAction("tooleraser", tr("Eraser")).icon("draw-eraser").statusTip(tr("Freehand eraser brush")).shortcut("E").checkable();
	QAction *linetool = makeAction("toolline", tr("&Line")).icon("draw-line").statusTip(tr("Draw straight lines")).shortcut("U").checkable();
	QAction *recttool = makeAction("toolrect", tr("&Rectangle")).icon("draw-rectangle").statusTip(tr("Draw unfilled squares and rectangles")).shortcut("R").checkable();
	QAction *ellipsetool = makeAction("toolellipse", tr("&Ellipse")).icon("draw-ellipse").statusTip(tr("Draw unfilled circles and ellipses")).shortcut("O").checkable();
	QAction *beziertool = makeAction("toolbezier", tr("Bezier Curve")).icon("draw-bezier-curves").statusTip(tr("Draw bezier curves")).shortcut("Ctrl+B").checkable();
	QAction *filltool = makeAction("toolfill", tr("&Flood Fill")).icon("fill-color").statusTip(tr("Fill areas")).shortcut("F").checkable();
	QAction *lassofilltool = makeAction("toollassofill", tr("S&hape Fill")).icon("drawpile_lassofill").statusTip(tr("Fill enclosed areas")).shortcut("Shift+F").checkable();
	QAction *gradienttool = makeAction("toolgradient", tr("&Gradient")).icon("drawpile_gradient").statusTip(tr("Create a gradient inside selected areas")).shortcut("G").checkable();
	QAction *annotationtool = makeAction("tooltext", tr("&Annotation")).icon("draw-text").statusTip(tr("Add text to the picture")).shortcut("A").checked();

	QAction *pickertool = makeAction("toolpicker", tr("&Color Picker")).icon("color-picker").statusTip(tr("Pick colors from the image")).shortcut("I").checkable();
	QAction *lasertool = makeAction("toollaser", tr("&Laser Pointer")).icon("cursor-arrow").statusTip(tr("Point out things on the canvas")).shortcut("L").checkable();
	QAction *selectiontool = makeAction("toolselectrect", tr("&Select")).icon("select-rectangular").statusTip(tr("Select rectangular area")).shortcut("S").checkable();
	QAction *lassotool = makeAction("toolselectpolygon", tr("&Lasso Select")).icon("edit-select-lasso").statusTip(tr("Select a free-form area")).shortcut("D").checkable();
	QAction *magicwandtool = makeAction("toolselectmagicwand", tr("&Magic Wand Select")).icon("drawpile_magicwand").statusTip(tr("Select areas with similar colors")).shortcut("W").checkable();
	QAction *transformtool = makeAction("tooltransform", tr("&Transform Tool")).icon("drawpile_transform").statusTip(tr("Transform selection")).noDefaultShortcut().checkable();
	// clang-format on
	QAction *liquifytool = makeAction("toolliquify", tr("&Liquify"))
							   .icon(QStringLiteral("drawpile_liquify"))
							   .statusTip(tr("Liquify selection"))
							   .noDefaultShortcut()
							   .checkable();
	QAction *croptool =
		makeAction("toolcrop", tr("Cro&p"))
			.icon(QStringLiteral("drawpile_crop"))
			.statusTip(tr("Crop rectangular areas of the canvas"))
			.noDefaultShortcut()
			.checkable();
	// clang-format off
	QAction *pantool = makeAction("toolpan", tr("Pan")).icon("hand").statusTip(tr("Pan canvas view")).shortcut("P").checkable();
	QAction *zoomtool = makeAction("toolzoom", tr("Zoom")).icon("edit-find").statusTip(tr("Zoom the canvas view")).shortcut("Z").checkable();
	QAction *rotationtool = makeAction("toolrotation", tr("Rotation")).icon("drawpile_rotate").statusTip(tr("Rotate the canvas view")).shortcut("Shift+R").checkable();
	QAction *inspectortool = makeAction("toolinspector", tr("Inspector")).icon("help-whatsthis").statusTip(tr("Find out who did it")).shortcut("Ctrl+I").checkable();

	// clang-format on
	m_drawingtools->addAction(m_freehandAction);
	m_drawingtools->addAction(erasertool);
	m_drawingtools->addAction(linetool);
	m_drawingtools->addAction(recttool);
	m_drawingtools->addAction(ellipsetool);
	m_drawingtools->addAction(beziertool);
	m_drawingtools->addAction(filltool);
	m_drawingtools->addAction(lassofilltool);
	m_drawingtools->addAction(gradienttool);
	m_drawingtools->addAction(annotationtool);
	m_drawingtools->addAction(pickertool);
	m_drawingtools->addAction(lasertool);
	m_drawingtools->addAction(selectiontool);
	m_drawingtools->addAction(lassotool);
	m_drawingtools->addAction(magicwandtool);
	m_drawingtools->addAction(transformtool);
	m_drawingtools->addAction(liquifytool);
	m_drawingtools->addAction(croptool);
	m_drawingtools->addAction(pantool);
	m_drawingtools->addAction(zoomtool);
	m_drawingtools->addAction(rotationtool);
	m_drawingtools->addAction(inspectortool);

	m_deselecttools = new QActionGroup(this);
	for(QAction *toolAction : m_drawingtools->actions()) {
		QString name =
			QStringLiteral("%1deselect").arg(toolAction->objectName());
		//: This is the text for keyboard shortcuts that switch tools and
		//: remove the selection in a single action. %1 is the name of a tool,
		//: like "Freehand", "Eraser" or "Line".
		QString text = tr("%1 and Deselect").arg(toolAction->text());
		QAction *deselectAction =
			makeAction(qUtf8Printable(name), text)
				.icon(toolAction->icon())
				.statusTip(tr("Switch tool to %1 and deselect at once")
							   .arg(toolAction->text()))
				.noDefaultShortcut();
		connect(
			deselectAction, &QAction::triggered, toolAction, &QAction::trigger);
		connect(
			deselectAction, &QAction::triggered, selectnone, &QAction::trigger);
		m_deselecttools->addAction(deselectAction);
	}

	QMenu *toolsmenu = menuBar()->addMenu(tr("Tools"));
	toolsmenu->addActions(m_drawingtools->actions());
	toolsmenu->addAction(toolbarconfig);
	toolsmenu->addSeparator();

	QMenu *toolshortcuts = toolsmenu->addMenu(tr("&Shortcuts"));
	QMenu *deselectshortcuts = toolsmenu->addMenu(tr("Deselect Shortcuts"));
	deselectshortcuts->addActions(m_deselecttools->actions());

	QAction *liquifyMove = makeAction("liquifymove", tr("Move", "liquify"))
							   .icon(QStringLiteral("drawpile_liquify_move"))
							   .statusTip(tr("Move", "liquify"))
							   .checkable()
							   .checked()
							   .noDefaultShortcut();
	QAction *liquifyRotateLeft =
		makeAction(
			"liquifyrotateleft", tr("Rotate counter-clockwise", "liquify"))
			.icon(QStringLiteral("drawpile_liquify_rotate_left"))
			.statusTip(tr("Rotate counter-clockwise", "liquify"))
			.checkable()
			.noDefaultShortcut();
	QAction *liquifyRotateRight =
		makeAction("liquifyrotateright", tr("Rotate clockwise", "liquify"))
			.icon(QStringLiteral("drawpile_liquify_rotate_right"))
			.statusTip(tr("Rotate clockwise", "liquify"))
			.checkable()
			.noDefaultShortcut();
	QAction *liquifyExpand =
		makeAction("liquifyexpand", tr("Expand", "liquify"))
			.icon(QStringLiteral("drawpile_liquify_expand"))
			.statusTip(tr("Expand", "liquify"))
			.checkable()
			.noDefaultShortcut();
	QAction *liquifyShrink =
		makeAction("liquifyshrink", tr("Shrink", "liquify"))
			.icon(QStringLiteral("drawpile_liquify_shrink"))
			.statusTip(tr("Shrink", "liquify"))
			.checkable()
			.noDefaultShortcut();
	QAction *liquifySmoothe =
		makeAction("liquifysmoothe", tr("Smoothe", "liquify"))
			.icon(QStringLiteral("drawpile_liquify_smoothe"))
			.statusTip(tr("Smoothe", "liquify"))
			.checkable()
			.noDefaultShortcut();
	QAction *liquifyErase = makeAction("liquifyerase", tr("Erase", "liquify"))
								.icon(QStringLiteral("drawpile_liquify_erase"))
								.statusTip(tr("Erase", "liquify"))
								.checkable()
								.noDefaultShortcut();
	QAction *liquifyOffset =
		makeAction("liquifyoffset", tr("Reposition", "liquify"))
			.icon(QStringLiteral("hand"))
			.statusTip(tr("Move the position of the liquified area", "liquify"))
			.checkable()
			.noDefaultShortcut();
	QActionGroup *liquifyOperations = new QActionGroup(this);
	liquifyOperations->addAction(liquifyMove);
	liquifyOperations->addAction(liquifyRotateLeft);
	liquifyOperations->addAction(liquifyRotateRight);
	liquifyOperations->addAction(liquifyExpand);
	liquifyOperations->addAction(liquifyShrink);
	liquifyOperations->addAction(liquifySmoothe);
	liquifyOperations->addAction(liquifyErase);
	liquifyOperations->addAction(liquifyOffset);

	QAction *cropUseSelection =
		makeAction("cropuseselection", tr("Selection to crop", "crop"))
			.statusTip(tr("Use the current selection as the crop area", "crop"))
			.noDefaultShortcut();
	QAction *cropUseLayerBounds =
		makeAction("cropuselayerbounds", tr("Layer bounds to crop", "crop"))
			.statusTip(
				tr("Use the active layer bounds as the crop area", "crop"))
			.noDefaultShortcut();
	QAction *cropUsePrevious =
		makeAction("cropuseprevious", tr("Resume last crop", "crop"))
			.statusTip(tr("Use the previous crop area", "crop"))
			.noDefaultShortcut();

	QAction *cropSelect =
		makeAction("cropselect", tr("&Select", "crop"))
			.icon(QStringLiteral("select-rectangular"))
			.statusTip(tr("Select cropped area", "crop"))
			.noDefaultShortcutWithTitle(tr("Crop: select", "crop"));
	QAction *cropCanvas =
		makeAction("cropcanvas", tr("Crop &canvas…", "crop"))
			.icon(QStringLiteral("drawpile_crop"))
			.statusTip(tr("Resize the canvas to the cropped area", "crop"))
			.noDefaultShortcutWithTitle(tr("Crop: crop canvas", "crop"));
	QAction *cropLayers =
		makeAction("croplayers", tr("Crop &layers", "crop"))
			.icon(QStringLiteral("layer-visible-on"))
			.statusTip(
				tr("Delete layer contents outside of the cropped area", "crop"))
			.noDefaultShortcutWithTitle(tr("Crop: crop layer", "crop"));
	QAction *cropExport =
		makeAction("cropexport", tr("&Export image…", "crop"))
			.icon(QStringLiteral("document-save"))
			.statusTip(tr("Export a cropped image", "crop"))
			.noDefaultShortcutWithTitle(tr("Crop: export image", "crop"));
	QAction *cropFlipbook =
		makeAction("cropflipbook", tr("Play &animation", "crop"))
			.icon(QStringLiteral("media-playback-start"))
			.statusTip(tr("Open the flipbook on the cropped area", "crop"))
			.noDefaultShortcutWithTitleAndSearchText(
				tr("Crop: play animation", "crop"),
				tr("Play animation in flipbook", "crop"));
#ifdef DRAWPILE_TIMELAPSE_DIALOG
	QAction *cropTimelapse =
		makeAction("croptimelapse", tr("Make &timelapse…", "crop"))
			.icon(QStringLiteral("kdenlive-show-video"))
			.statusTip(tr("Make timelapse of the cropped area", "crop"))
			.noDefaultShortcutWithTitle(tr("Crop: make timelapse", "crop"));
#endif

	QAction *cropDefaultAsk =
		makeAction("cropdefaultask", tr("Show menu", "crop"))
			.checkable()
			.checked()
			.noDefaultShortcutWithTitle(
				tr("Crop default action: show menu", "crop"))
			.property("drawpile_cropdefault", QString());
	QAction *cropDefaultSelect =
		makeAction(
			"cropdefaultselect", utils::scrubActionText(cropSelect->text()))
			.checkable()
			.noDefaultShortcutWithTitle(
				tr("Crop default action: select", "crop"))
			.property("drawpile_cropdefault", cropSelect->objectName());
	QAction *cropDefaultCanvas =
		makeAction(
			"cropdefaultcanvas", utils::scrubActionText(cropCanvas->text()))
			.checkable()
			.noDefaultShortcutWithTitle(
				tr("Crop default action: crop canvas", "crop"))
			.property("drawpile_cropdefault", cropCanvas->objectName());
	QAction *cropDefaultLayers =
		makeAction(
			"cropdefaultlayers", utils::scrubActionText(cropLayers->text()))
			.checkable()
			.noDefaultShortcutWithTitle(
				tr("Crop default action: crop layers", "crop"))
			.property("drawpile_cropdefault", cropLayers->objectName());
	QAction *cropDefaultExport =
		makeAction(
			"cropdefaultexport", utils::scrubActionText(cropExport->text()))
			.checkable()
			.noDefaultShortcutWithTitle(
				tr("Crop default action: export image", "crop"))
			.property("drawpile_cropdefault", cropExport->objectName());
	QAction *cropDefaultFlipbook =
		makeAction(
			"cropdefaultflipbook", utils::scrubActionText(cropFlipbook->text()))
			.checkable()
			.noDefaultShortcutWithTitle(
				tr("Crop default action: play animation", "crop"))
			.property("drawpile_cropdefault", cropFlipbook->objectName());
#ifdef DRAWPILE_TIMELAPSE_DIALOG
	QAction *cropDefaultTimelapse =
		makeAction(
			"cropdefaulttimelapse",
			utils::scrubActionText(cropTimelapse->text()))
			.checkable()
			.noDefaultShortcutWithTitle(
				tr("Crop default action: make timelapse", "crop"))
			.property("drawpile_cropdefault", cropTimelapse->objectName());
#endif

	QActionGroup *cropDefaultsGroup = new QActionGroup(this);
	cropDefaultsGroup->addAction(cropDefaultAsk);
	cropDefaultsGroup->addAction(cropDefaultSelect);
	cropDefaultsGroup->addAction(cropDefaultCanvas);
	cropDefaultsGroup->addAction(cropDefaultLayers);
	cropDefaultsGroup->addAction(cropDefaultExport);
	cropDefaultsGroup->addAction(cropDefaultFlipbook);
#ifdef DRAWPILE_TIMELAPSE_DIALOG
	cropDefaultsGroup->addAction(cropDefaultTimelapse);
#endif

	QAction *cropColor =
		makeAction("cropcolor", tr("Set s&hade color…", "crop"))
			.statusTip(tr(
				"Change the color and opacity around the crop preview", "crop"))
			.noDefaultShortcutWithTitle(tr("Crop: set shade color", "crop"));

	QAction *cropGuidesNone =
		makeAction("cropguidesnone", tr("None", "cropguides"))
			.checkable()
			.checked()
			.noDefaultShortcutWithTitle(tr("Crop guides: none", "cropguides"))
			.property("drawpile_cropguides", int(view::CropGuides::None));
	QAction *cropGuidesThirds =
		makeAction("cropguidesthirds", tr("Thirds", "cropguides"))
			.checkable()
			.noDefaultShortcutWithTitle(tr("Crop guides: thirds", "cropguides"))
			.property("drawpile_cropguides", int(view::CropGuides::Thirds));
	QAction *cropGuidesFifths =
		makeAction("cropguidesfifths", tr("Fifths", "cropguides"))
			.checkable()
			.noDefaultShortcutWithTitle(tr("Crop guides: fifths", "cropguides"))
			.property("drawpile_cropguides", int(view::CropGuides::Fifths));
	QAction *cropGuidesPlus =
		makeAction("cropguidesplus", tr("Crosshair", "cropguides"))
			.checkable()
			.noDefaultShortcutWithTitle(
				tr("Crop guides: crosshair", "cropguides"))
			.property("drawpile_cropguides", int(view::CropGuides::Plus));

	QActionGroup *cropGuidesGroup = new QActionGroup(this);
	cropGuidesGroup->addAction(cropGuidesNone);
	cropGuidesGroup->addAction(cropGuidesThirds);
	cropGuidesGroup->addAction(cropGuidesFifths);
	cropGuidesGroup->addAction(cropGuidesPlus);

	QAction *cropCopy =
		makeAction("cropcopy", tr("Copy crop parameters", "crop"))
			.noDefaultShortcut();
	QAction *cropPaste =
		makeAction("croppaste", tr("Paste crop parameters", "crop"))
			.noDefaultShortcut();

	QMenu *devtoolsmenu = toolsmenu->addMenu(tr("Developer Tools"));
	// clang-format off
	QAction *systeminfo = makeAction("systeminfo", tr("System Information…")).noDefaultShortcut();
	QAction *tableteventlog = makeAction("tableteventlog", tr("Tablet Event Log...")).noDefaultShortcut();
	QAction *profile = makeAction("profile", tr("Profile...")).noDefaultShortcut();
#ifndef __EMSCRIPTEN__
	QAction *debugDump = makeAction("debugdump", tr("Record Debug Dumps")).checkable().noDefaultShortcut();
#endif
	QAction *openDebugDump = makeAction("opendebugdump", tr("Open Debug Dump...")).noDefaultShortcut();
#ifdef DRAWPILE_PROJECT_INFO_DIALOG
	QAction *projectInfo = makeAction("projectinfo", tr("Project Information…"));
#endif
	// clang-format on
	QAction *inputDebug =
		makeAction("inputdebug", tr("Debug Input Events…")).noDefaultShortcut();
#ifdef Q_OS_ANDROID
	QAction *androidTextDebug =
		makeAction("androidtextdebug", tr("Text Input Debug Overlay"))
			.checkable()
			.noDefaultShortcut();
#endif
#ifdef DP_HAVE_ACTIVITYBROADCAST
	QAction *activityBroadcast =
		// "UDP" is a technical term, don't attempt to translate it.
		makeAction("activitybroadcast", tr("UDP Activity Stream…"))
			.noDefaultShortcut();
#endif
	// clang-format off
	QAction *showNetStats = makeAction("shownetstats", tr("Statistics…")).noDefaultShortcut();
	devtoolsmenu->addAction(systeminfo);
	devtoolsmenu->addAction(tableteventlog);
	devtoolsmenu->addAction(profile);
#ifndef __EMSCRIPTEN__
	devtoolsmenu->addAction(debugDump);
#endif
	devtoolsmenu->addAction(openDebugDump);
#ifdef DRAWPILE_PROJECT_INFO_DIALOG
	devtoolsmenu->addAction(projectInfo);
#endif
	// clang-format on
	devtoolsmenu->addAction(inputDebug);
#ifdef Q_OS_ANDROID
	devtoolsmenu->addAction(androidTextDebug);
#endif
#ifdef DP_HAVE_ACTIVITYBROADCAST
	devtoolsmenu->addAction(activityBroadcast);
#endif
	devtoolsmenu->addAction(showNetStats);
	// clang-format off
	connect(devtoolsmenu, &QMenu::aboutToShow, this, &MainWindow::updateDevToolsActions);
	connect(systeminfo, &QAction::triggered, this, &MainWindow::showSystemInfo);
	connect(tableteventlog, &QAction::triggered, this, &MainWindow::toggleTabletEventLog);
	connect(profile, &QAction::triggered, this, &MainWindow::toggleProfile);
#ifndef __EMSCRIPTEN__
	connect(debugDump, &QAction::triggered, this, &MainWindow::toggleDebugDump);
#endif
	connect(openDebugDump, &QAction::triggered, this, &MainWindow::openDebugDump);
#ifdef DRAWPILE_PROJECT_INFO_DIALOG
	connect(projectInfo, &QAction::triggered, this, &MainWindow::openProjectInfo);
#endif
	// clang-format on
	connect(
		inputDebug, &QAction::triggered, this,
		&MainWindow::openInputDebugDialog);
#ifdef Q_OS_ANDROID
	connect(androidTextDebug, &QAction::triggered, this, [](bool checked) {
		if(checked) {
			qputenv(
				"KRITA_ANDROID_EDIT_TEXT_DEBUG_DRAW", QByteArrayLiteral("1"));
		} else {
			qunsetenv("KRITA_ANDROID_EDIT_TEXT_DEBUG_DRAW");
		}
	});
#endif
#ifdef DP_HAVE_ACTIVITYBROADCAST
	connect(
		activityBroadcast, &QAction::triggered, this,
		&MainWindow::showActivityBroadcastDialog);
#endif
	// clang-format off
	connect(showNetStats, &QAction::triggered, m_netstatus, &widgets::NetStatus::showNetStats);

	// clang-format on
	if(DrawpileApp::isEnvTrue("DRAWPILE_DEV_MODE")) {
		QAction *artificialLag =
			makeAction("artificiallag", tr("Set Artificial Lag..."))
				.noDefaultShortcut();
		QAction *artificialDisconnect =
			makeAction("artificialdisconnect", tr("Artifical Disconnect..."))
				.noDefaultShortcut();
		QAction *causeCrash =
			makeAction("causecrash", tr("Cause Crash…")).noDefaultShortcut();
		QAction *retainProjectRecordings =
			makeAction(
				"retainprojectrecordings",
				QStringLiteral("Retain project recordings"))
				.checkable()
				.noDefaultShortcut();
		QAction *requestProjectSnapshot =
			makeAction(
				"requestprojectsnapshot",
				QStringLiteral("Request project snapshot"))
				.noDefaultShortcut();
		devtoolsmenu->addSeparator();
		devtoolsmenu->addAction(artificialLag);
		devtoolsmenu->addAction(artificialDisconnect);
		devtoolsmenu->addAction(causeCrash);
		devtoolsmenu->addAction(retainProjectRecordings);
		devtoolsmenu->addAction(requestProjectSnapshot);
		connect(
			artificialLag, &QAction::triggered, this,
			&MainWindow::setArtificialLag);
		connect(
			artificialDisconnect, &QAction::triggered, this,
			&MainWindow::setArtificialDisconnect);
		connect(causeCrash, &QAction::triggered, this, &MainWindow::causeCrash);
		connect(
			requestProjectSnapshot, &QAction::triggered, this,
			&MainWindow::requestProjectSnapshot);
	}
	// clang-format off

	QAction *currentEraseMode = makeAction("currenterasemode", tr("Toggle Eraser Mode")).shortcut("Ctrl+E");
	QAction *currentRecolorMode =
		makeAction("currentrecolormode", tr("Toggle Alpha Preserve"))
			.shortcutWithSearchText(
				tr("toggle recolor mode/alpha preserve"),
				QKeySequence("Shift+E"));
	QAction *changeForegroundColor = makeAction("chnageforegroundcolor", widgets::DualColorButton::foregroundText()).statusTip(tr("Choose the current foreground color")).noDefaultShortcut();
	QAction *changeBackgroundColor = makeAction("changebackgroundcolor", widgets::DualColorButton::backgroundText()).statusTip(tr("Choose the current background color")).noDefaultShortcut();
	QAction *swapcolors = makeAction("swapcolors", widgets::DualColorButton::swapText()).statusTip(tr("Swap current foreground and background color with each other")).shortcut("X");
	QAction *resetcolors = makeAction("resetcolors", widgets::DualColorButton::resetText()).statusTip(tr("Set foreground color to black and background color to white")).noDefaultShortcut();
	// clang-format on
	QAction *smallerbrush =
		makeAction("ensmallenbrush", tr("&Decrease Brush Size"))
			.shortcut(Qt::Key_BracketLeft)
			.autoRepeat();
	QAction *biggerbrush =
		makeAction("embiggenbrush", tr("&Increase Brush Size"))
			.shortcut(Qt::Key_BracketRight)
			.autoRepeat();
	QAction *stepdown2 = makeAction("stepdown2", tr("Decrease Brush Opacity"))
							 .noDefaultShortcut()
							 .autoRepeat();
	QAction *stepup2 = makeAction("stepup2", tr("Increase Brush Opacity"))
						   .noDefaultShortcut()
						   .autoRepeat();
	QAction *stepdown3 = makeAction("stepdown3", tr("Decrease Brush Hardness"))
							 .noDefaultShortcut()
							 .autoRepeat();
	QAction *stepup3 = makeAction("stepup3", tr("Increase Brush Hardness"))
						   .noDefaultShortcut()
						   .autoRepeat();
	QAction *reloadPreset = makeAction("reloadpreset", tr("&Reset Brush"))
								.icon("view-refresh")
								.shortcut("Shift+P");
	QAction *reloadPresetSlots =
		makeAction("reloadpresetslots", tr("Reset All Brush &Slots"))
			.noDefaultShortcut();
	QAction *reloadAllPresets =
		makeAction("reloadallpresets", tr("Reset All &Brushes"))
			.shortcut("Shift+Alt+P");
	QAction *nextPreset =
		makeAction("nextpreset", tr("&Next Brush")).shortcut(".").autoRepeat();
	QAction *previousPreset = makeAction("prevpreset", tr("&Previous Brush"))
								  .shortcut(",")
								  .autoRepeat();
	QAction *nextTag = makeAction("nexttag", tr("Next Brush Tag"))
						   .noDefaultShortcut()
						   .autoRepeat();
	QAction *previousTag = makeAction("prevtag", tr("Previous Brush Tag"))
							   .noDefaultShortcut()
							   .autoRepeat();
	QAction *nextSlot = makeAction("nextslot", tr("Next Brush Slot"))
							.noDefaultShortcut()
							.autoRepeat();
	QAction *previousSlot = makeAction("prevslot", tr("Previous Brush Slot"))
								.noDefaultShortcut()
								.autoRepeat();

	QAction *freehandRightClickNone =
		makeAction("freehand-right-click-none", tr("None"))
			.noDefaultShortcutWithTitle(tr("Right-click drawing: none"))
			.checkable();
	QAction *freehandRightClickBackground =
		makeAction(
			"freehand-right-click-background", tr("Use background color"))
			.noDefaultShortcutWithTitle(
				tr("Right-click drawing: use background color"))
			.checkable();
	QAction *freehandRightClickErase =
		makeAction("freehand-right-click-erase", tr("Erase"))
			.noDefaultShortcutWithTitle(tr("Right-click drawing: erase"))
			.checkable();

	QActionGroup *freehandRightClickActionGroup = new QActionGroup(this);
	freehandRightClickActionGroup->addAction(freehandRightClickNone);
	freehandRightClickActionGroup->addAction(freehandRightClickBackground);
	freehandRightClickActionGroup->addAction(freehandRightClickErase);
	connect(
		freehandRightClickActionGroup, &QActionGroup::triggered, this,
		&MainWindow::onFreehandRightClickActionTriggered);

	connect(
		currentEraseMode, &QAction::triggered, m_dockToolSettings,
		&docks::ToolSettings::toggleEraserMode);
	connect(
		currentRecolorMode, &QAction::triggered, m_dockToolSettings,
		&docks::ToolSettings::toggleAlphaPreserve);
	connect(
		changeForegroundColor, &QAction::triggered, m_dockToolSettings,
		&docks::ToolSettings::changeForegroundColor);
	connect(
		changeBackgroundColor, &QAction::triggered, m_dockToolSettings,
		&docks::ToolSettings::changeBackgroundColor);
	connect(
		swapcolors, &QAction::triggered, m_dockToolSettings,
		&docks::ToolSettings::swapColors);
	connect(
		resetcolors, &QAction::triggered, m_dockToolSettings,
		&docks::ToolSettings::resetColors);

	connect(cropSelect, &QAction::triggered, m_doc, &Document::cropSelect);
	connect(cropCanvas, &QAction::triggered, m_doc, &Document::cropCanvas);
	connect(cropLayers, &QAction::triggered, m_doc, &Document::cropLayers);
#ifdef __EMSCRIPTEN__
	connect(
		cropExport, &QAction::triggered, this, &MainWindow::downloadSelection);
#else
	connect(cropExport, &QAction::triggered, this, &MainWindow::saveSelection);
#endif
	connect(cropFlipbook, &QAction::triggered, this, &MainWindow::showFlipbook);
#ifdef DRAWPILE_TIMELAPSE_DIALOG
	connect(
		cropTimelapse, &QAction::triggered, this,
		&MainWindow::requestTimelapseDialog);
#endif
	connect(
		cropUseSelection, &QAction::triggered, this,
		&MainWindow::selectionToCrop);
	connect(
		cropUseLayerBounds, &QAction::triggered, this,
		&MainWindow::layerBoundsToCrop);
	connect(
		cropUsePrevious, &QAction::triggered, this,
		&MainWindow::previousToCrop);
	connect(cropCopy, &QAction::triggered, this, &MainWindow::copyCrop);
	connect(cropPaste, &QAction::triggered, this, &MainWindow::pasteCrop);

	connect(smallerbrush, &QAction::triggered, this, [this]() {
		m_dockToolSettings->stepAdjustCurrent1(false);
	});
	connect(biggerbrush, &QAction::triggered, this, [this]() {
		m_dockToolSettings->stepAdjustCurrent1(true);
	});
	connect(stepdown2, &QAction::triggered, this, [this]() {
		m_dockToolSettings->stepAdjustCurrent2(false);
	});
	connect(stepup2, &QAction::triggered, this, [this]() {
		m_dockToolSettings->stepAdjustCurrent2(true);
	});
	connect(stepdown3, &QAction::triggered, this, [this]() {
		m_dockToolSettings->stepAdjustCurrent3(false);
	});
	connect(stepup3, &QAction::triggered, this, [this]() {
		m_dockToolSettings->stepAdjustCurrent3(true);
	});
	connect(
		reloadPreset, &QAction::triggered, m_dockToolSettings->brushSettings(),
		&tools::BrushSettings::resetPreset);
	connect(
		reloadPresetSlots, &QAction::triggered,
		m_dockToolSettings->brushSettings(),
		&tools::BrushSettings::resetPresetsInAllSlots);
	connect(
		reloadAllPresets, &QAction::triggered, m_dockBrushPalette,
		&docks::BrushPalette::resetAllPresets);
	connect(
		freehandRightClickNone, &QAction::triggered, m_dockBrushPalette,
		&docks::BrushPalette::resetAllPresets);

	toolshortcuts->addAction(currentEraseMode);
	toolshortcuts->addAction(currentRecolorMode);
	toolshortcuts->addAction(changeForegroundColor);
	toolshortcuts->addAction(changeBackgroundColor);
	toolshortcuts->addAction(swapcolors);
	toolshortcuts->addAction(resetcolors);
	toolshortcuts->addAction(smallerbrush);
	toolshortcuts->addAction(biggerbrush);
	toolshortcuts->addAction(stepdown2);
	toolshortcuts->addAction(stepup2);
	toolshortcuts->addAction(stepdown3);
	toolshortcuts->addAction(stepup3);
	toolshortcuts->addAction(reloadPreset);
	toolshortcuts->addAction(reloadPresetSlots);
	toolshortcuts->addAction(reloadAllPresets);
	toolshortcuts->addAction(nextPreset);
	toolshortcuts->addAction(previousPreset);
	toolshortcuts->addAction(nextTag);
	toolshortcuts->addAction(previousTag);
	toolshortcuts->addAction(nextSlot);
	toolshortcuts->addAction(previousSlot);

	m_toolBarDraw = new QToolBar(tr("Drawing tools"));
	m_toolBarDraw->setObjectName("drawtoolsbar");
	toggletoolbarmenu->addAction(m_toolBarDraw->toggleViewAction());
	toggletoolbarmenu->addSeparator();
	toggletoolbarmenu->addAction(toolbarconfig);

	for(const canvas::blendmode::Named &named :
		canvas::blendmode::shortcutModeNames()) {
		QString name = QStringLiteral("toggletoolblend%1").arg(int(named.mode));
		QString text = tr("Tool blend mode: %1").arg(named.name);
		QAction *action =
			makeAction(qUtf8Printable(name), text).noDefaultShortcut();
		connect(
			action, &QAction::triggered, m_dockToolSettings,
			std::bind(
				&docks::ToolSettings::toggleBlendMode, m_dockToolSettings,
				int(named.mode)));
	}

	m_dockToolSettings->brushSettings()->setActions(
		reloadPreset, reloadPresetSlots, reloadAllPresets, nextSlot,
		previousSlot, layerAutomaticAlphaPreserve, maskselection,
		layerSetFillSource, freehandRightClickActionGroup);
	m_dockToolSettings->selectionSettings()->setActions(
		starttransform, startliquify, cropUseSelection);
	m_dockToolSettings->cropSettings()->setActions(
		{cancelAction, cropSelect, cropCanvas, cropLayers, cropExport,
		 cropFlipbook,
#ifdef DRAWPILE_TIMELAPSE_DIALOG
		 cropTimelapse,
#endif
		 cropColor, cropUseSelection, cropUseLayerBounds, cropUsePrevious,
		 cropCopy, cropPaste, cropDefaultsGroup, cropGuidesGroup});
	m_dockToolSettings->lassoFillSettings()->setActions(
		layerAutomaticAlphaPreserve, maskselection);
	m_dockToolSettings->gradientSettings()->setActions(
		layerAutomaticAlphaPreserve);
	m_dockToolSettings->liquifySettings()->setActions(liquifyOperations, stamp);
	m_dockToolSettings->zoomSettings()->setActions(
		zoomin, zoomorig, zoomfit, zoomout);
	m_dockToolSettings->rotationSettings()->setActions(
		rotateccw, rotateorig, rotatecw);
	m_dockBrushPalette->setActions(
		nextPreset, previousPreset, nextTag, previousTag);
	// clang-format off

	resetDefaultToolbars();

	//
	// Window menu (Mac only)
	//
#ifdef Q_OS_MACOS
	menuBar()->addMenu(MacMenu::instance()->windowMenu());
#endif

	//
	// Help menu
	//
	// clang-format on
	QAction *homepage = makeAction("dphomepage", tr("&Homepage"))
							.icon("globe")
							.statusTip(cmake_config::website())
							.noDefaultShortcut();
	QAction *donate =
		makeAction(
			"dpdonate", QCoreApplication::translate("donations", "Donate"))
			.icon("love")
			.statusTip(
				QCoreApplication::translate(
					"donations", "Open Drawpile's donate page in your browser"))
			.noDefaultShortcut();
	// clang-format off
	QAction *tablettester = makeAction("tablettester", tr("Tablet Tester")).icon("input-tablet").noDefaultShortcut();
	QAction *touchtester = makeAction("touchtester", tr("Touch Tester")).icon("input-touchscreen").noDefaultShortcut();
	QAction *showlogfile = makeAction("showlogfile", tr("Log File")).noDefaultShortcut();
	// clang-format on
	QAction *about =
		makeAction("dpabout", tr("&About Drawpile")).noDefaultShortcut();
	QAction *aboutqt =
		makeAction("aboutqt", tr("About &Qt")).noDefaultShortcut();
#ifdef Q_OS_MACOS
	QAction *macabout = makeAction("macdpabout", tr("&About Drawpile"))
							.menuRole(QAction::AboutRole);
	QAction *macaboutqt = makeAction("macaboutqt", tr("About &Qt"))
							  .menuRole(QAction::AboutQtRole);
	// clang-format off
#endif
#ifndef __EMSCRIPTEN__
	QAction *versioncheck = makeAction("versioncheck", tr("Check For Updates")).noDefaultShortcut();
#endif


	connect(homepage, &QAction::triggered, this, &MainWindow::homepage);
	connect(donate, &QAction::triggered, this, &MainWindow::donate);
	connect(about, &QAction::triggered, this, &MainWindow::about);
	connect(aboutqt, &QAction::triggered, this, &QApplication::aboutQt);
#ifdef Q_OS_MACOS
	connect(macabout, &QAction::triggered, this, &MainWindow::about);
	connect(macaboutqt, &QAction::triggered, this, &QApplication::aboutQt);
#endif

#ifndef __EMSCRIPTEN__
	connect(
		versioncheck, &QAction::triggered, this, &MainWindow::checkForUpdates);
#endif

	// clang-format on
	connect(
		tablettester, &QAction::triggered, this,
		std::bind(&MainWindow::showTabletTestDialog, this, this));
	connect(
		touchtester, &QAction::triggered, this,
		std::bind(&MainWindow::showTouchTestDialog, this, this));
	// clang-format off

	connect(showlogfile, &QAction::triggered, this, [this] {
		QString logFilePath = utils::logFilePath();
		QFile logFile{logFilePath};
		if(!logFile.exists()) {
			utils::showWarning(
				this, tr("Missing Log File"),
				tr("Log file doesn't exist, do you need to enable logging in the preferences?"));
			return;
		}

#if defined(Q_OS_ANDROID) || defined(__EMSCRIPTEN__)
		if(logFile.open(QIODevice::ReadOnly)) {
			QString defaultName =
				QStringLiteral("drawpile-log-%1-%2.txt")
					.arg(cmake_config::version())
					.arg(QDateTime::currentDateTime().toString("yyyyMMddHHMMSS"));
			QString error;
			if(!FileWrangler(this).saveLogFile(
					defaultName, logFile.readAll(), &error)) {
				utils::showWarning(
					this, tr("Error Saving Log File"),
					tr("Could not write log file: %1").arg(error));
			}
		} else {
			utils::showWarning(
				this, tr("Error Saving Log File"),
				tr("Could not read log file: %1").arg(logFile.errorString()));
		}
#else
		QDesktopServices::openUrl(QUrl::fromLocalFile(utils::logFilePath()));
#endif
	});

	QMenu *helpmenu = menuBar()->addMenu(tr("Help"));
	helpmenu->addAction(homepage);
	helpmenu->addAction(donate);
	helpmenu->addAction(tablettester);
	helpmenu->addAction(touchtester);
	helpmenu->addAction(showlogfile);
	helpmenu->addSeparator();
	helpmenu->addAction(about);
	helpmenu->addAction(aboutqt);
#ifdef Q_OS_MACOS
	helpmenu->addAction(macabout);
	helpmenu->addAction(macaboutqt);
#endif
	helpmenu->addSeparator();
#ifndef __EMSCRIPTEN__
	helpmenu->addAction(versioncheck);
#endif

	// clang-format on

	QAction *menuFileAction =
		makeAction("menu-file", tr("File menu")).shortcut("Alt+F");
	QAction *menuEditAction =
		makeAction("menu-edit", tr("Edit menu")).shortcut("Alt+E");
	QAction *menuViewAction =
		makeAction("menu-view", tr("View menu")).shortcut("Alt+V");
	QAction *menuLayerAction =
		makeAction("menu-layer", tr("Layer menu")).shortcut("Alt+L");
	QAction *menuSelectionAction =
		makeAction("menu-selection", tr("Selection menu")).shortcut("Alt+N");
	QAction *menuAnimationAction =
		makeAction("menu-animation", tr("Animation menu")).shortcut("Alt+A");
	QAction *menuSessionAction =
		makeAction("menu-session", tr("Session menu")).shortcut("Alt+S");
	QAction *menuToolsAction =
		makeAction("menu-tools", tr("Tools menu")).shortcut("Alt+T");
	QAction *menuHelpAction =
		makeAction("menu-help", tr("Help menu")).shortcut("Alt+H");

	QPair<QAction *, QMenu *> menuPairs[] = {
		{menuFileAction, filemenu},		   {menuEditAction, editmenu},
		{menuViewAction, viewmenu},		   {menuLayerAction, layerMenu},
		{menuSelectionAction, selectMenu}, {menuAnimationAction, animationMenu},
		{menuSessionAction, sessionmenu},  {menuToolsAction, toolsmenu},
		{menuHelpAction, helpmenu},
	};

	for(const QPair<QAction *, QMenu *> &p : menuPairs) {
		QAction *action = p.first;
		QMenu *menu = p.second;
		// Hooks to disable menu actions the user doesn't have permission for
		// when the menus are shown and then reenable them afterwards so that
		// shortcuts still attempt to activate them and trigger a permission
		// denied message.
		connect(menu, &QMenu::aboutToShow, this, &MainWindow::aboutToShowMenu);
		connect(menu, &QMenu::aboutToHide, this, &MainWindow::aboutToHideMenu);
		// Menu action shortcuts, effectively emulating Alt+Mnemonic behavior,
		// but letting the user configure shortcuts for them.
		connect(
			action, &QAction::triggered, this,
			[this, menuAction = menu->menuAction()] {
				menuBar()->setActiveAction(menuAction);
			});
	}

	if(!m_singleSession) {
		commonMenu->addAction(newdocument);
		commonMenu->addAction(open);
		commonMenu->addSeparator();
	}
#ifdef __EMSCRIPTEN__
	commonMenu->addAction(download);
	commonMenu->addAction(downloadsel);
#else
	commonMenu->addAction(save);
	commonMenu->addAction(exportDocument);
	commonMenu->addAction(savesel);
#endif
	commonMenu->addAction(exportAnimation);
#ifdef DRAWPILE_TIMELAPSE_DIALOG
	commonMenu->addAction(makeTimelapse);
#endif
	commonMenu->addSeparator();
	commonMenu->addMenu(filemenu);
	commonMenu->addMenu(editmenu);
	commonMenu->addMenu(viewmenu);
	commonMenu->addMenu(layerMenu);
	commonMenu->addMenu(selectMenu);
	commonMenu->addMenu(animationMenu);
	commonMenu->addMenu(sessionmenu);
	commonMenu->addMenu(toolsmenu);
	commonMenu->addMenu(helpmenu);

	// Brush slot shortcuts
	m_brushSlots = new QActionGroup(this);
	for(int i = 0; i < 10; ++i) {
		QAction *q = new QAction(tr("Brush slot #%1").arg(i + 1), this);
		q->setAutoRepeat(false);
		q->setObjectName(QStringLiteral("quicktoolslot-%1").arg(i));
		q->setShortcut(QKeySequence(QString::number((i + 1) % 10)));
		q->setProperty("toolslotidx", i);
		CustomShortcutModel::registerCustomizableAction(
			q->objectName(), q->text(), q->icon(), q->shortcut(),
			QKeySequence());
		m_brushSlots->addAction(q);
		addAction(q);
		// Swapping with the eraser slot doesn't make sense.
		if(i != 9) {
			QAction *s =
				new QAction(tr("Swap With Brush Slot #%1").arg(i + 1), this);
			s->setAutoRepeat(false);
			s->setObjectName(QStringLiteral("swapslot%1").arg(i));
			CustomShortcutModel::registerCustomizableAction(
				s->objectName(), s->text(), s->icon(), QKeySequence(),
				QKeySequence());
			addAction(s);
			connect(s, &QAction::triggered, this, [this, i] {
				m_dockToolSettings->brushSettings()->swapWithSlot(i);
			});
		}
	}
	connect(m_brushSlots, &QActionGroup::triggered, this, [this](QAction *a) {
		m_dockToolSettings->setToolSlot(a->property("toolslotidx").toInt());
		m_toolChangeTime.start();
	});
	// clang-format off

	// Color swatch shortcuts
	for(int i = 0; i < docks::ToolSettings::LASTUSED_COLOR_COUNT; ++i) {
		QAction *swatchAction = makeAction(
			qUtf8Printable(QStringLiteral("swatchcolor%1").arg(i)),
			tr("Swatch Color %1").arg(i + 1)).noDefaultShortcut();
		connect(swatchAction, &QAction::triggered, m_dockToolSettings, [=] {
			m_dockToolSettings->setLastUsedColor(i);
		});
	}

	// Add temporary tool change shortcut detector
	for(QAction *act : m_drawingtools->actions())
		act->installEventFilter(m_tempToolSwitchShortcut);

	for(QAction *act : m_brushSlots->actions())
		act->installEventFilter(m_tempToolSwitchShortcut);

	QAction *focusCanvas = makeAction("focuscanvas", tr("Focus canvas")).shortcut(CTRL_KEY | Qt::Key_Tab);
	// clang-format on
	connect(focusCanvas, &QAction::triggered, this, [this] {
		m_canvasView->viewWidget()->setFocus();
	});

	// Lock status actions
	QMenu *layerViewNoticeMenu = new QMenu(this);
	layerViewNoticeMenu->addAction(m_layerViewNormal);
	layerViewNoticeMenu->addAction(m_layerViewCurrentLayer);
	layerViewNoticeMenu->addAction(m_layerViewCurrentGroup);
	layerViewNoticeMenu->addAction(m_layerViewCurrentFrame);
	layerViewNoticeMenu->addSeparator();
	QAction *disableViewModeNotices = layerViewNoticeMenu->addAction(
		QIcon::fromTheme("drawpile_close"), tr("Disable view mode notices"));
	connect(disableViewModeNotices, &QAction::triggered, this, [this, cfg] {
		cfg->setShowViewModeNotices(false);
		m_canvasView->showPopupNotice(
			tr("Layer view mode notices disabled.\n"
			   "You can re-enable them via the View menu or preferences."));
	});
	m_viewLock->exitLayerViewModeAction()->setMenu(layerViewNoticeMenu);
	m_viewLock->exitGroupViewModeAction()->setMenu(layerViewNoticeMenu);
	m_viewLock->exitFrameViewModeAction()->setMenu(layerViewNoticeMenu);
	connect(
		m_viewLock->exitLayerViewModeAction(), &QAction::triggered, this,
		&MainWindow::setNormalLayerViewMode);
	connect(
		m_viewLock->exitGroupViewModeAction(), &QAction::triggered, this,
		&MainWindow::setNormalLayerViewMode);
	connect(
		m_viewLock->exitFrameViewModeAction(), &QAction::triggered, this,
		&MainWindow::setNormalLayerViewMode);
	connect(
		m_viewLock->unlockCanvasAction(), &QAction::triggered, this,
		[locksession] {
			if(locksession->isChecked()) {
				locksession->trigger();
			}
		});
	connect(
		m_viewLock->resetCanvasAction(), &QAction::triggered, resetsession,
		&QAction::trigger);
	connect(
		m_viewLock->selectAllAction(), &QAction::triggered, selectall,
		&QAction::trigger);
	connect(
		m_viewLock->selectLayerBoundsAction(), &QAction::triggered,
		selectlayerbounds, &QAction::trigger);
	connect(
		m_viewLock->disableAntiOverflowAction(), &QAction::triggered,
		m_dockToolSettings->brushSettings(),
		&tools::BrushSettings::disableAntiOverflow);
	connect(
		m_viewLock->setFillSourceAction(), &QAction::triggered,
		layerSetFillSource, &QAction::trigger);
	connect(
		m_viewLock->clearFillSourceAction(), &QAction::triggered,
		layerClearFillSource, &QAction::trigger);
	connect(
		m_viewLock->uncensorLayersAction(), &QAction::triggered, this,
		[layerUncensor] {
			if(!layerUncensor->isChecked() &&
			   !parentalcontrols::isLayerUncensoringBlocked()) {
				layerUncensor->trigger();
			}
		});

	const QList<QAction *> globalDockActions = {
		sideTabDocks, hideDocks, arrangeDocks, nullptr, layoutsAction};
	for(docks::DockBase *dw : findChildren<docks::DockBase *>(
			QString(), Qt::FindDirectChildrenOnly)) {
		if(docks::TitleWidget *titlebar =
			   qobject_cast<docks::TitleWidget *>(dw->actualTitleBarWidget())) {
			titlebar->addGlobalDockActions(globalDockActions);
		}
	}

	for(QObject *child : findChildren<QObject *>()) {
		if(qobject_cast<QAction *>(child)) {
			child->installEventFilter(this);
		}
	}

	if(m_singleSession) {
		QActionGroup *singleGroup = new QActionGroup(this);
		singleGroup->setExclusive(false);
		singleGroup->setEnabled(false);
		singleGroup->setVisible(false);
		singleGroup->addAction(newdocument);
		singleGroup->addAction(open);
		singleGroup->addAction(start);
#ifndef __EMSCRIPTEN__
		singleGroup->addAction(importAnimationFrames);
#endif
		singleGroup->addAction(importAnimationLayers);
		singleGroup->addAction(host);
		singleGroup->addAction(browse);
	}

	m_statusAutoRecordButton->setStatusTip(autoRecordSettings->text());
	updateSmallScreenToolBarVisibility();
	updateInterfaceModeActions();
}

void MainWindow::setupBrushShortcuts()
{
	brushes::BrushPresetModel *brushPresetModel =
		dpApp().brushPresets()->presetModel();
	brushPresetModel->getShortcutActions(
		std::bind(&MainWindow::addBrushShortcut, this, _1, _2, _3));
	connect(
		brushPresetModel, &brushes::BrushPresetModel::shortcutActionAdded, this,
		&MainWindow::addBrushShortcut);
	connect(
		brushPresetModel, &brushes::BrushPresetModel::shortcutActionChanged,
		this, &MainWindow::changeBrushShortcut);
	connect(
		brushPresetModel, &brushes::BrushPresetModel::shortcutActionRemoved,
		this, &MainWindow::removeBrushShortcut);
}

void MainWindow::setupHud()
{
	using drawingboard::ActionBarItem;
	HudHandler *hud = m_canvasView->hud();
	CFG_BIND_SET(
		dpAppConfig(), ActionBarLocation, hud,
		HudHandler::setActionBarLocation);

	QAction *locationMenuAction = new QAction(tr("Bar Location"), this);
	locationMenuAction->setMenu(m_actionBarLocationMenu);

	QAction *disableAction = new QAction(
		QIcon::fromTheme(QStringLiteral("drawpile_close")),
		tr("Disable This Bar"), this);
	connect(
		disableAction, &QAction::triggered, this,
		&MainWindow::disableActionBar);

	ActionBarItem *selectionActionBar = hud->selectionActionBar();
	selectionActionBar->setButtons({
		ActionBarItem::Button(getAction(QStringLiteral("selectnone"))),
		ActionBarItem::Button(
			//: Refers to inverting the selection.
			getAction(QStringLiteral("selectinvert")), tr("Invert")),
		ActionBarItem::Button(
			//: Refers to expanding or shrinking the selection.
			getAction(QStringLiteral("selectalter")), tr("Expand/Shrink")),
		ActionBarItem::Button(getAction(QStringLiteral("starttransform"))),
		ActionBarItem::Button(getAction(QStringLiteral("startliquify"))),
	});
	selectionActionBar->setOverflowMenuActions({
#ifdef __EMSCRIPTEN__
		getAction(QStringLiteral("downloadselection")),
#else
		getAction(QStringLiteral("saveselection")),
#endif
#ifdef DRAWPILE_TIMELAPSE_DIALOG
		getAction(QStringLiteral("maketimelapse")),
#endif
		nullptr,
		getAction(QStringLiteral("selectall")),
		getAction(QStringLiteral("selectlayerbounds")),
		getAction(QStringLiteral("selectlayercontents")),
		nullptr,
		getAction(QStringLiteral("cleararea")),
		getAction(QStringLiteral("fillfgarea")),
		getAction(QStringLiteral("recolorarea")),
		getAction(QStringLiteral("selectcrop")),
		nullptr,
		getAction(QStringLiteral("showselectionmask")),
		getAction(QStringLiteral("editselection")),
		getAction(QStringLiteral("maskselection")),
		nullptr,
		locationMenuAction,
		disableAction,
	});

	ActionBarItem *transformActionBar = hud->transformActionBar();
	transformActionBar->setButtons({
		ActionBarItem::Button(
			getAction("finishstroke"), tr("Apply"),
			QIcon::fromTheme(QStringLiteral("checkbox"))),
		ActionBarItem::Button(
			//: Refers to mirroring a transform horizontally.
			getAction(QStringLiteral("transformmirror")), tr("Mirror")),
		ActionBarItem::Button(
			//: Refers to mirroring a transform vertically (flip upside-down.)
			getAction(QStringLiteral("transformflip")), tr("Flip")),
		ActionBarItem::Button(
			//: Refers to rotating a transform 90 degrees counter-clockwise.
			getAction(QStringLiteral("transformrotateccw")), tr("Rotate -90°")),
		ActionBarItem::Button(
			//: Refers to rotating a transform 90 degrees clockwise.
			getAction(QStringLiteral("transformrotatecw")), tr("Rotate +90°")),
	});
	transformActionBar->setOverflowMenuActions({
		getAction(QStringLiteral("cancelaction")),
		getAction(QStringLiteral("selectnone")),
		getAction(QStringLiteral("transformshrinktoview")),
		nullptr,
		m_dockToolSettings->transformSettings()->showPivotAction(),
		m_dockToolSettings->transformSettings()->resetPivotAction(),
		nullptr,
		getAction(QStringLiteral("stamp")),
		getAction(QStringLiteral("copylayer")),
		getAction(QStringLiteral("cutlayer")),
		nullptr,
		locationMenuAction,
		disableAction,
	});

	ActionBarItem *liquifyActionBar = hud->liquifyActionBar();
	liquifyActionBar->setButtons({
		ActionBarItem::Button(
			getAction(QStringLiteral("finishstroke")), tr("Apply"),
			QIcon::fromTheme(QStringLiteral("checkbox"))),
		ActionBarItem::Button(
			getAction(QStringLiteral("liquifymove")), tr("Move", "liquify"),
			QIcon::fromTheme(QStringLiteral("drawpile_liquify_move"))),
		ActionBarItem::Button(
			getAction(QStringLiteral("liquifyrotateleft")),
			tr("Rotate left", "liquify"),
			QIcon::fromTheme(QStringLiteral("drawpile_liquify_rotate_left"))),
		ActionBarItem::Button(
			getAction(QStringLiteral("liquifyrotateright")),
			tr("Rotate right", "liquify"),
			QIcon::fromTheme(QStringLiteral("drawpile_liquify_rotate_right"))),
		ActionBarItem::Button(
			getAction(QStringLiteral("liquifyexpand")), tr("Expand", "liquify"),
			QIcon::fromTheme(QStringLiteral("drawpile_liquify_expand"))),
		ActionBarItem::Button(
			getAction(QStringLiteral("liquifyshrink")), tr("Shrink", "liquify"),
			QIcon::fromTheme(QStringLiteral("drawpile_liquify_shrink"))),
		ActionBarItem::Button(
			getAction(QStringLiteral("liquifysmoothe")),
			tr("Smoothe", "liquify"),
			QIcon::fromTheme(QStringLiteral("drawpile_liquify_smoothe"))),
		ActionBarItem::Button(
			getAction(QStringLiteral("liquifyerase")), tr("Erase", "liquify"),
			QIcon::fromTheme(QStringLiteral("drawpile_liquify_erase"))),
	});
	liquifyActionBar->setOverflowMenuActions({
		getAction(QStringLiteral("liquifyoffset")),
		nullptr,
		getAction(QStringLiteral("cancelaction")),
		getAction(QStringLiteral("selectnone")),
		nullptr,
		getAction(QStringLiteral("stamp")),
		getAction(QStringLiteral("copylayer")),
		getAction(QStringLiteral("cutlayer")),
		nullptr,
		locationMenuAction,
		disableAction,
	});

	ActionBarItem *cropActionBar = hud->cropActionBar();
	cropActionBar->setButtons({
		ActionBarItem::Button(
			getAction(QStringLiteral("cropselect")), tr("Select", "crop"),
			QIcon::fromTheme(QStringLiteral("select-rectangular"))),
		ActionBarItem::Button(
			getAction(QStringLiteral("cropcanvas")), tr("Crop canvas…", "crop"),
			QIcon::fromTheme(QStringLiteral("drawpile_crop"))),
		ActionBarItem::Button(
			getAction(QStringLiteral("croplayers")), tr("Crop layers", "crop"),
			QIcon::fromTheme(QStringLiteral("layer-visible-on"))),
		ActionBarItem::Button(
			getAction(QStringLiteral("cropexport")),
			tr("Export image…", "crop"),
			QIcon::fromTheme(QStringLiteral("document-save"))),
		ActionBarItem::Button(
			getAction(QStringLiteral("cropflipbook")),
			tr("Play animation…", "crop"),
			QIcon::fromTheme(QStringLiteral("media-playback-start"))),
	});
	cropActionBar->setOverflowMenuActions({
		getAction(QStringLiteral("cancelaction")),
		nullptr,
		getAction(QStringLiteral("copylayer")),
		getAction(QStringLiteral("cutlayer")),
		getAction(QStringLiteral("cleararea")),
#ifdef DRAWPILE_TIMELAPSE_DIALOG
		nullptr,
		getAction(QStringLiteral("croptimelapse")),
#endif
		nullptr,
		locationMenuAction,
		disableAction,
	});

	connect(
		hud, &HudHandler::hudActionActivated, this,
		&MainWindow::handleHudAction);
}

void MainWindow::setActionBarSetting(int actionBar)
{
	// The setting is an integer for the sake of ease of later extension.
	setActionBarEnabled(actionBar > 0, false);
}

void MainWindow::disableActionBar()
{
	setActionBarEnabled(false, true);
	m_canvasView->showPopupNotice(
		tr("Selection action bar disabled.\n"
		   "You can re-enable it via the View menu."));
}

void MainWindow::setActionBarEnabled(bool enabled, bool updateSetting)
{
	if(m_actionBarEnabled != enabled) {
		m_actionBarEnabled = enabled;
		updateSelectTransformActions();
		QAction *showactionbar = getAction(QStringLiteral("showactionbar"));
		QSignalBlocker blocker(showactionbar);
		showactionbar->setChecked(enabled);
		if(updateSetting) {
			dpAppConfig()->setActionBar(enabled ? 1 : 0);
		}
	}
}

void MainWindow::setActionBarLocation(int location)
{
	QList<QAction *> actions = m_actionBarLocationMenu->actions();
	actions[qBound(0, location, actions.size() - 1)]->setChecked(true);
}

void MainWindow::onActionBarLocationActionTriggered(QAction *action)
{
	int location = m_actionBarLocationMenu->actions().indexOf(action);
	if(location != -1) {
		dpAppConfig()->setActionBarLocation(location);
	}
}

void MainWindow::setFreehandRightClickAction(int freehandRightClickAction)
{
	QAction *action;
	switch(freehandRightClickAction) {
	case int(tools::FreehandRightClickAction::Background):
		action = getAction(QStringLiteral("freehand-right-click-background"));
		break;
	case int(tools::FreehandRightClickAction::Erase):
		action = getAction(QStringLiteral("freehand-right-click-erase"));
		break;
	default:
		action = getAction(QStringLiteral("freehand-right-click-none"));
		break;
	}
	action->setChecked(true);
}

void MainWindow::onFreehandRightClickActionTriggered(QAction *action)
{
	int freehandRightClickAction;
	if(action == getAction(QStringLiteral("freehand-right-click-background"))) {
		freehandRightClickAction =
			int(tools::FreehandRightClickAction::Background);
	} else if(
		action == getAction(QStringLiteral("freehand-right-click-erase"))) {
		freehandRightClickAction = int(tools::FreehandRightClickAction::Erase);
	} else {
		freehandRightClickAction = int(tools::FreehandRightClickAction::None);
	}
	dpAppConfig()->setFreehandRightClickAction(freehandRightClickAction);
}

void MainWindow::updateInterfaceModeActions()
{
	m_desktopModeActions->setEnabled(!m_smallScreenMode);
	m_desktopModeActions->setVisible(!m_smallScreenMode);
	m_smallScreenModeActions->setEnabled(m_smallScreenMode);
	m_smallScreenModeActions->setVisible(m_smallScreenMode);
	bool haveSmallScreenEditActions = !m_smallScreenEditActions.isEmpty();
	if(m_smallScreenMode && !haveSmallScreenEditActions) {
		m_smallScreenEditActions.append(m_toolBarEdit->addSeparator());
		QAction *viewflip = getAction("viewflip");
		m_toolBarEdit->addAction(viewflip);
		m_smallScreenEditActions.append(viewflip);
		QAction *viewmirror = getAction("viewmirror");
		m_toolBarEdit->addAction(viewmirror);
		m_smallScreenEditActions.append(viewmirror);
		m_smallScreenEditActions.append(m_toolBarEdit->addSeparator());
		QAction *zoomorig = getAction("zoomone");
		m_toolBarEdit->addAction(zoomorig);
		m_smallScreenEditActions.append(zoomorig);
		QAction *rotateorig = getAction("rotatezero");
		m_toolBarEdit->addAction(rotateorig);
		m_smallScreenEditActions.append(rotateorig);
	} else if(!m_smallScreenMode && haveSmallScreenEditActions) {
		for(QAction *action : m_smallScreenEditActions) {
			m_toolBarEdit->removeAction(action);
			if(action->isSeparator()) {
				delete action;
			}
		}
		m_smallScreenEditActions.clear();
	}

	QList<QToolBar *> toolbars =
		findChildren<QToolBar *>(QString(), Qt::FindDirectChildrenOnly);
	for(QToolBar *toolbar : toolbars) {
		toolbar->toggleViewAction()->setEnabled(!m_smallScreenMode);
	}
}
// clang-format off

void MainWindow::reenableUpdates()
{
	setUpdatesEnabled(true);
	// Qt will inherit the update enabled state when restoring floating widgets,
	// but won't when re-enabling them on the parent. Gotta do it ourselves.
	for(QWidget *widget : findChildren<QWidget *>(QString(), Qt::FindDirectChildrenOnly)) {
		if(!widget->updatesEnabled()) {
			widget->setUpdatesEnabled(true);
		}
	}
}

// clang-format on
void MainWindow::keepCanvasPosition(const std::function<void()> &block)
{
	QWidget *canvasWidget = m_canvasView->viewWidget();
	QPoint centralPosBefore = centralWidget()->pos();
	QSize canvasSizeBefore = canvasWidget->size();
	QPointF offsetBefore = m_canvasView->viewTransformOffset();
	QPoint referencePosition =
		m_dockReference ? m_dockReference->scrollPosition() : QPoint();
	block();
	if(m_dockReference) {
		m_dockReference->setScrollPosition(referencePosition);
	}
	QPoint centralPosDelta = centralWidget()->pos() - centralPosBefore;
	QSize canvasSizeDelta = canvasWidget->size() - canvasSizeBefore;
	QPointF offsetDelta = m_canvasView->viewTransformOffset() - offsetBefore;
	emit viewShifted(
		centralPosDelta.x() + canvasSizeDelta.width() / 2.0 - offsetDelta.x(),
		centralPosDelta.y() + canvasSizeDelta.height() / 2.0 - offsetDelta.y());
}

void MainWindow::createDocks()
{
	Q_ASSERT(m_doc);
	Q_ASSERT(m_canvasView);

	setDockNestingEnabled(true);

	// Create tool settings
	m_dockToolSettings = new docks::ToolSettings(m_doc->toolCtrl(), this);
	m_dockToolSettings->setObjectName("ToolSettings");
	m_dockToolSettings->setAllowedAreas(Qt::AllDockWidgetAreas);

	// Create brush palette
	m_dockBrushPalette = new docks::BrushPalette(this);
	m_dockBrushPalette->setObjectName("BrushPalette");
	m_dockBrushPalette->setAllowedAreas(Qt::AllDockWidgetAreas);

	m_dockBrushPalette->connectBrushSettings(
		m_dockToolSettings->brushSettings());

	// Create color docks
	//: "Wheel" refers to the color wheel.
	m_dockColorSpinner = new docks::ColorSpinnerDock(this);
	m_dockColorSpinner->setObjectName("colorspinnerdock");
	m_dockColorSpinner->setAllowedAreas(Qt::AllDockWidgetAreas);

	m_dockColorPalette = new docks::ColorPaletteDock(this);
	m_dockColorPalette->setObjectName("colorpalettedock");
	m_dockColorPalette->setAllowedAreas(Qt::AllDockWidgetAreas);

	m_dockColorSliders = new docks::ColorSliderDock(this);
	m_dockColorSliders->setObjectName("colorsliderdock");
	m_dockColorSliders->setAllowedAreas(Qt::AllDockWidgetAreas);

	m_dockColorCircle = new docks::ColorCircleDock(this);
	m_dockColorCircle->setObjectName("colorcircledock");
	m_dockColorCircle->setAllowedAreas(Qt::AllDockWidgetAreas);

	// Create layer list
	m_dockLayers = new docks::LayerList(this);
	m_dockLayers->setObjectName("LayerList");
	m_dockLayers->setAllowedAreas(Qt::AllDockWidgetAreas);

	// Create navigator
	m_dockNavigator = new docks::Navigator(this);
	m_dockNavigator->setObjectName("navigatordock");
	m_dockNavigator->setAllowedAreas(Qt::AllDockWidgetAreas);

	// Create timeline
	m_dockTimeline = new docks::Timeline(this);
	m_dockTimeline->setObjectName("Timeline");
	m_dockTimeline->setAllowedAreas(Qt::AllDockWidgetAreas);

	// Create onion skin settings
	m_dockOnionSkins = new docks::OnionSkinsDock(this);
	m_dockOnionSkins->setObjectName("onionskins");
	m_dockOnionSkins->setAllowedAreas(Qt::AllDockWidgetAreas);

	m_dockReference = new docks::ReferenceDock(this);
	m_dockReference->setObjectName("referencedock");
	m_dockReference->setAllowedAreas(Qt::AllDockWidgetAreas);
}

void MainWindow::resetDefaultDocks()
{
	bool leftyMode = m_smallScreenMode && m_leftyMode;
	Qt::DockWidgetArea leftArea =
		leftyMode ? Qt::RightDockWidgetArea : Qt::LeftDockWidgetArea;
	Qt::DockWidgetArea rightArea =
		leftyMode ? Qt::LeftDockWidgetArea : Qt::RightDockWidgetArea;
	addDockWidget(leftArea, m_dockToolSettings);
	m_dockToolSettings->show();
	addDockWidget(leftArea, m_dockBrushPalette);
	m_dockBrushPalette->show();
	addDockWidget(rightArea, m_dockColorSpinner);
	m_dockColorSpinner->show();
	addDockWidget(rightArea, m_dockColorPalette);
	m_dockColorPalette->show();
	addDockWidget(rightArea, m_dockColorSliders);
	m_dockColorSliders->show();
	addDockWidget(rightArea, m_dockColorCircle);
	m_dockColorCircle->show();
	addDockWidget(rightArea, m_dockReference);
	m_dockReference->show();
	tabifyDockWidget(m_dockReference, m_dockColorCircle);
	tabifyDockWidget(m_dockColorCircle, m_dockColorPalette);
	tabifyDockWidget(m_dockColorPalette, m_dockColorSliders);
	tabifyDockWidget(m_dockColorSliders, m_dockColorSpinner);
	addDockWidget(rightArea, m_dockLayers);
	m_dockLayers->show();
	addDockWidget(rightArea, m_dockNavigator);
	m_dockNavigator->hide(); // hidden by default
	addDockWidget(Qt::TopDockWidgetArea, m_dockTimeline);
	m_dockTimeline->show();
	addDockWidget(Qt::TopDockWidgetArea, m_dockOnionSkins);
	m_dockOnionSkins->show();
	if(m_smallScreenMode) {
		tabifyDockWidget(m_dockTimeline, m_dockOnionSkins);
	}
}

void MainWindow::resetDefaultToolbars()
{
	if(m_smallScreenMode) {
		addToolBar(Qt::BottomToolBarArea, m_toolBarEdit);
		addToolBar(Qt::BottomToolBarArea, m_toolBarFile);
		addToolBar(
			m_leftyMode ? Qt::RightToolBarArea : Qt::LeftToolBarArea,
			m_toolBarDraw);
		if(!m_smallScreenLeftSpacer) {
			m_smallScreenLeftSpacer = new QWidget;
			m_smallScreenLeftSpacer->setFixedWidth(16);
			m_toolBarEdit->insertWidget(
				m_toolBarEdit->actions().constFirst(), m_smallScreenLeftSpacer);
		}
		if(!m_smallScreenRightSpacer) {
			m_smallScreenRightSpacer = new QWidget;
			m_smallScreenRightSpacer->setFixedWidth(16);
			m_toolBarEdit->addWidget(m_smallScreenRightSpacer);
		}
	} else {
		addToolBar(Qt::TopToolBarArea, m_toolBarFile);
		addToolBar(Qt::TopToolBarArea, m_toolBarEdit);
		addToolBar(Qt::TopToolBarArea, m_toolBarDraw);
		delete m_smallScreenLeftSpacer;
		m_smallScreenLeftSpacer = nullptr;
		delete m_smallScreenRightSpacer;
		m_smallScreenRightSpacer = nullptr;
	}
	m_toolBarFile->show();
	m_toolBarEdit->show();
	m_toolBarDraw->show();
}

void MainWindow::restoreDefaultStateWith(
	const QList<QDockWidget *> &dockWidgets)
{
	Q_ASSERT(m_restoringDockState);
	setFreezeDocks(false);
	for(QDockWidget *dw : dockWidgets) {
		dw->setFloating(false);
		dw->show();
		removeDockWidget(dw);
	}
	removeToolBar(m_toolBarFile);
	removeToolBar(m_toolBarEdit);
	removeToolBar(m_toolBarDraw);
	resetDefaultDocks();
	resetDefaultToolbars();
	initDefaultDocks();
	setFreezeDocks(getAction("freezedocks")->isChecked());
}

bool MainWindow::isInitialSmallScreenMode()
{
	config::Config *cfg = dpAppConfig();
	switch(cfg->getInterfaceMode()) {
	case int(view::InterfaceMode::Desktop):
		return false;
	case int(view::InterfaceMode::SmallScreen):
		return true;
	default:
		break;
	}

	bool useScreenSize;
#ifdef SINGLE_MAIN_WINDOW
	useScreenSize = true;
#else
	useScreenSize = cfg->getLastWindowMaximized();
#endif

	QSize s;
	if(useScreenSize) {
		QScreen *screen = QGuiApplication::primaryScreen();
		if(screen) {
			s = screen->availableSize();
		}
	} else {
		s = cfg->getLastWindowSize();
	}
	return utils::isSmallScreenModeSize(s);
}

void MainWindow::setLeftyMode(bool leftyMode)
{
	if(m_leftyMode != leftyMode) {
		m_leftyMode = leftyMode;
		if(m_smallScreenMode) {
			setUpdatesEnabled(false);
			resetDefaultDocks();
			resetDefaultToolbars();
			initDefaultDocks();
			for(QDockWidget *dw : findChildren<QDockWidget *>(
					QString(), Qt::FindDirectChildrenOnly)) {
				dw->hide();
			}
			updateSmallScreenToolBarVisibility();
			m_canvasView->setShowToggleItems(true, leftyMode);
			reenableUpdates();
		}
	}
}

void MainWindow::updateInterfaceMode()
{
	if(!m_updatingInterfaceMode &&
	   !findChild<dialogs::LayoutsDialog *>(
		   "layoutsdialog", Qt::FindDirectChildrenOnly)) {
		QScopedValueRollback<bool> rollback(m_updatingInterfaceMode, true);
		bool smallScreenMode = shouldUseSmallScreenMode();
		if(smallScreenMode && !m_smallScreenMode) {
			switchInterfaceMode(true);
		} else if(!smallScreenMode && m_smallScreenMode) {
			switchInterfaceMode(false);
		}
	}
}

bool MainWindow::shouldUseSmallScreenMode()
{
	switch(dpAppConfig()->getInterfaceMode()) {
	case int(view::InterfaceMode::Desktop):
		return false;
	case int(view::InterfaceMode::SmallScreen):
		return true;
	default:
		return utils::isSmallScreenModeSize(size());
	}
}

void MainWindow::switchInterfaceMode(bool smallScreenMode)
{
	setUpdatesEnabled(false);
	finishArrangingDocks();
	saveSplitterState();
	saveWindowState();
	m_smallScreenMode = smallScreenMode;

	QList<QDockWidget *> dockWidgets =
		findChildren<QDockWidget *>(QString(), Qt::FindDirectChildrenOnly);
	if(smallScreenMode) {
		if(m_hiddenDockState.isEmpty()) {
			m_desktopModeState = saveState();
		} else {
			m_desktopModeState.clear();
			m_desktopModeState.swap(m_hiddenDockState);
		}

		setFreezeDocks(false);
		for(QDockWidget *dw : dockWidgets) {
			dw->setFloating(false);
			dw->show();
			removeDockWidget(dw);
		}
		removeToolBar(m_toolBarFile);
		removeToolBar(m_toolBarEdit);
		m_splitter->setHandleWidth(0);
		m_chatbox->setSmallScreenMode(true);
		m_chatbox->hide();
		m_toolBarDraw->show();
		m_viewStatusBar->show();
		m_viewstatus->setHidden(true);
		setFreezeDocks(true);
		updateSideTabDocks();

		resetDefaultDocks();
		resetDefaultToolbars();
		initDefaultDocks();
		for(QDockWidget *dw : dockWidgets) {
			dw->hide();
		}
	} else {
		m_splitter->setHandleWidth(m_splitterOriginalHandleWidth);
		m_chatbox->show();
		m_chatbox->setSmallScreenMode(false);
		m_viewstatus->setHidden(false);
		m_viewStatusBar->show();
		updateSideTabDocks();

		QByteArray stateToRestore;
		stateToRestore.swap(m_desktopModeState);
		if(stateToRestore.isEmpty()) {
			stateToRestore = dpAppConfig()->getLastWindowState();
		}

		QScopedValueRollback<bool> rollback(m_restoringDockState, true);
		if(stateToRestore.isEmpty()) {
			restoreDefaultStateWith(dockWidgets);
		} else {
			restoreState(stateToRestore);
			setFreezeDocks(getAction("freezedocks")->isChecked());
		}
	}

	m_canvasView->setShowToggleItems(smallScreenMode, m_leftyMode);
	updateSmallScreenToolBarVisibility();
	updateInterfaceModeActions();
	reenableUpdates();

	if(smallScreenMode) {
		// Show the layers panel so the user can tell how large the UI is.
		Q_EMIT smallScreenPreviewRequested();
	} else {
		// Hide chat if not connected, since otherwise toggling to small-screen
		// mode and back makes it pop up.
		if(!m_chatbox->isCollapsed() && !m_doc->client()->isConnected()) {
			getAction("togglechat")->trigger();
		}
		updateIntendedDockState();
	}

	emit smallScreenModeChanged(smallScreenMode);
}

void MainWindow::updateSmallScreenToolBarVisibility()
{
	if(m_smallScreenMode) {
		bool sideAlwaysVisible =
			getAction("smallscreensidetoolbar")->isChecked();
		bool bottomAlwaysVisible =
			getAction("smallscreenbottomtoolbar")->isChecked();

		bool anyWidgetVisible = false;
		if(!sideAlwaysVisible || !bottomAlwaysVisible) {
			QWidget *widgets[] = {
				m_dockToolSettings, m_dockBrushPalette, m_dockTimeline,
				m_dockOnionSkins,	m_dockNavigator,	m_dockColorSpinner,
				m_dockColorSliders, m_dockColorPalette, m_dockColorCircle,
				m_dockReference,	m_dockLayers,		m_chatbox,
			};
			for(QWidget *widget : widgets) {
				if(widget->isVisible()) {
					anyWidgetVisible = true;
					break;
				}
			}
		}

		m_toolBarFile->setVisible(bottomAlwaysVisible || anyWidgetVisible);
		m_toolBarEdit->setVisible(bottomAlwaysVisible || anyWidgetVisible);
		m_toolBarDraw->setVisible(sideAlwaysVisible || anyWidgetVisible);
	}
}

bool MainWindow::shouldShowDialogMaximized() const
{
#ifdef SINGLE_MAIN_WINDOW
	return m_smallScreenMode;
#else
	return m_smallScreenMode && isMaximized();
#endif
}

bool MainWindow::isAnyDockVisible() const
{
	for(QDockWidget *dw :
		findChildren<QDockWidget *>(QString(), Qt::FindDirectChildrenOnly)) {
		if(dw->isVisible()) {
			return true;
		}
	}
	return false;
}

void MainWindow::sendNoneToggleAction()
{
	sendToggleAction(int(HudAction::Type::None));
}

void MainWindow::sendToggleAction(int type)
{
	HudAction action;
	action.type = HudAction::Type(type);
	handleToggleAction(action);
}

void MainWindow::startIntendedDockStateDebounce()
{
	if(!m_updatingDockState && !m_smallScreenMode &&
	   m_hiddenDockState.isEmpty()) {
		m_updateIntendedDockStateDebounce.start();
	} else {
		m_updateIntendedDockStateDebounce.stop();
	}
}

void MainWindow::updateIntendedDockState()
{
	updateIntendedDockStateWith(false);
}

void MainWindow::updateIntendedDockStateWith(bool force)
{
	m_updateIntendedDockStateDebounce.stop();
	if(!m_updatingDockState && !m_smallScreenMode &&
	   m_hiddenDockState.isEmpty() &&
	   (force || canRememberDockStateFromWindow())) {
		m_intendedDockState = saveState();
	}
}

bool MainWindow::canRememberDockStateFromWindow() const
{
	// We only really want to save intended dock states from maximized windows.
	// On Linux, depending on your window manager, you may not have the concept
	// of a maximized window, so we just always remember the dock state. On
	// Android and in the browser, the window is always full screen anyway,
	// although the former might currently be in the process of scaling the UI,
	// during which we don't want to go around saving intermediate states.
#if defined(Q_OS_WIN) || defined(Q_OS_MACOS)
	return isMaximized() || isFullScreen();
#else
	return !DrawpileApp::isAndroidScalingDialogShown();
#endif
}

void MainWindow::restoreIntendedDockState()
{
	bool androidScalingJustChanged = dpApp().takeAndroidScalingJustChanged();
	QScopedValueRollback<bool> updateRollback(m_updatingDockState, true);
	m_restoreIntendedDockStateDebounce.stop();
	if(!m_restoringDockState && !m_smallScreenMode &&
	   m_hiddenDockState.isEmpty()) {
		if(!m_intendedDockState.isEmpty()) {
			QScopedValueRollback<bool> restoreRollback(
				m_restoringDockState, true);
			restoreState(m_intendedDockState);
		} else if(androidScalingJustChanged) {
			QScopedValueRollback<bool> restoreRollback(
				m_restoringDockState, true);
			restoreState(dialogs::LayoutsDialog::defaultState());
			refitWindow();
		}
	}
}

void MainWindow::startRefitWindowDebounce()
{
#ifdef SINGLE_MAIN_WINDOW
	if(!m_refitting) {
		m_refitWindowDebounce.start();
	}
#endif
}

void MainWindow::refitWindow()
{
#ifdef SINGLE_MAIN_WINDOW
	if(!m_refitting) {
		QScopedValueRollback<bool> rollback(m_refitting, true);
		m_refitWindowDebounce.stop();
		QCoreApplication::processEvents();
		resize(compat::widgetScreen(*this)->availableSize());
	}
#endif
}

void MainWindow::deactivateAllDocks()
{
	for(const docks::DockBase *dw : findChildren<const docks::DockBase *>(
			QString(), Qt::FindDirectChildrenOnly)) {
		QAction *action = dw->toggleViewAction();
		if(action->isChecked()) {
			action->trigger();
		}
	}
}

void MainWindow::prepareDockTabUpdate()
{
	if(!m_dockTabUpdatePending) {
		m_dockTabUpdatePending = true;
		emit dockTabUpdateRequested();
	}
}

void MainWindow::updateDockTabs()
{
	m_dockTabUpdatePending = false;
	forceUpdateDockTabs();
	// For some reason starting with Qt 6.11, setting dock tabs became
	// unreliable, they keep getting reverted to being blank instead. Forcing
	// them back to having icons a little later works though, it has something
	// to do with the tabs getting laid out again I guess.
	QTimer::singleShot(
		100, Qt::CoarseTimer, this, &MainWindow::forceUpdateDockTabs);
}

void MainWindow::forceUpdateDockTabs()
{
	bool showIcons =
		m_smallScreenMode || getAction("docktabicons")->isChecked();

	QHash<quintptr, docks::DockBase *> docksByTabId;
	for(docks::DockBase *dw : findChildren<docks::DockBase *>(
			QString(), Qt::FindDirectChildrenOnly)) {
		dw->setShowIcons(showIcons);
		if(!dw->isFloating()) {
			docksByTabId.insert(
				quintptr(qobject_cast<const QDockWidget *>(dw)), dw);
		}
	}

	for(QTabBar *tabBar :
		findChildren<QTabBar *>(QString(), Qt::FindDirectChildrenOnly)) {
		int count = tabBar->count();
		for(int i = 0; i < count; ++i) {
			quintptr value = tabBar->tabData(i).value<quintptr>();
			QHash<quintptr, docks::DockBase *>::iterator it =
				docksByTabId.find(value);
			if(it != docksByTabId.end()) {
				tabBar->setTabIcon(
					i, showIcons ? it.value()->tabIcon() : QIcon());
				docksByTabId.erase(it);
			}
		}
	}
}

#ifndef __EMSCRIPTEN__
bool MainWindow::saveAsType(int saveImageType, bool force)
{
	QString result = FileWrangler(this).saveImageAs(
		m_doc, false, DP_SaveImageType(saveImageType), force);
	if(result.isEmpty()) {
		return false;
	} else {
		addRecentFile(result, int(utils::Recents::Source::SaveAs));
		return true;
	}
}

void MainWindow::setPreferredSaveFormat(const QString &format)
{
	bool defaultIsOra = format == QStringLiteral("ora");
	getAction(QStringLiteral("savedocumentasdpcs"))->setVisible(defaultIsOra);
	getAction(QStringLiteral("savedocumentasora"))->setVisible(!defaultIsOra);
}
#endif

void MainWindow::setDonationLinkEnabled(bool enabled)
{
	QAction *action = searchAction(QStringLiteral("dpdonate"));
	if(action) {
		action->setEnabled(enabled);
		action->setVisible(enabled);
	}
}

QString MainWindow::makeContributionInfoText()
{
	if(!dpAppConfig()->getDonationLinksEnabled()) {
		return QString();
	}

	QColor color = palette().windowText().color();
	color.setAlphaF(0.7);
	QString attrs =
		QStringLiteral(" style=\"color:%1;\"").arg(color.name(QColor::HexArgb));

	QString donationText = utils::toHtmlWithLink(
		//: The [] will be turned into a clickable link! Keep them in
		//: translation. You can copy the heart ♥ into your text if it doesn't
		//: look weird for your language.
		QCoreApplication::translate(
			"donations", "[♥ Donate to Drawpile] to help keep development "
						 "going and the servers running."),
		utils::getDonationLink(), attrs);

	QString helpText = utils::toHtmlWithLink(
		//: The [] will be turned into a clickable link to Drawpile's help page!
		//: Keep them in your translation.
		tr("To report a bug or suggest a feature, [take a look here]."),
		utils::getHelpLink(), attrs);

	return QStringLiteral("<p%1>%2</p><p%1>%3<br></p>")
		.arg(attrs, donationText, helpText);
}

#ifdef DP_HAVE_ACTIVITYBROADCAST
void MainWindow::showActivityBroadcastDialog()
{
	QString objectName = QStringLiteral("activitybroadcastdialog");
	dialogs::ActivityBroadcastDialog *dlg =
		findChild<dialogs::ActivityBroadcastDialog *>(
			objectName, Qt::FindDirectChildrenOnly);
	if(dlg) {
		dlg->activateWindow();
		dlg->raise();
	} else {
		dlg = new dialogs::ActivityBroadcastDialog(this);
		dlg->setObjectName(objectName);
		dlg->setAttribute(Qt::WA_DeleteOnClose);

		connect(
			dlg, &dialogs::ActivityBroadcastDialog::activityBroadcastStarted,
			this, [this, dlg] {
				io::ActivityBroadcast *activityBroadcast =
					dlg->activityBroadcast();
				activityBroadcast->setParent(this);
				activityBroadcast->setObjectName(
					QStringLiteral("activitybroadcast"));

				tools::ToolController *toolCtrl = m_doc->toolCtrl();
				connect(
					toolCtrl, &tools::ToolController::activeBrushChanged,
					activityBroadcast, &io::ActivityBroadcast::sendActiveBrush);
				connect(
					toolCtrl, &tools::ToolController::activeToolChanged,
					activityBroadcast, &io::ActivityBroadcast::sendActiveTool);
				connect(
					toolCtrl, &tools::ToolController::foregroundColorChanged,
					activityBroadcast,
					&io::ActivityBroadcast::sendForegroundColor);
				m_canvasView->connectActivityBroadcast(activityBroadcast);

				activityBroadcast->sendActiveBrush(toolCtrl->activeBrush());
				activityBroadcast->sendActiveTool(int(toolCtrl->activeTool()));
				activityBroadcast->sendForegroundColor(
					toolCtrl->foregroundColor());
			});

		io::ActivityBroadcast *activityBroadcast =
			findChild<io::ActivityBroadcast *>(
				QStringLiteral("activitybroadcast"),
				Qt::FindDirectChildrenOnly);
		if(activityBroadcast) {
			dlg->setActivityBroadcast(activityBroadcast);
		}

		utils::showWindow(dlg);
	}
}
#endif

QString MainWindow::extractLoadPath(
	const QString &path, const QTemporaryFile *tempFile, QString *outBasename)
{
	QString loadPath = tempFile ? tempFile->fileName() : path;
	if(path.startsWith(QStringLiteral("file://"), Qt::CaseInsensitive)) {
		QUrl url = QUrl::fromUserInput(loadPath);
		if(url.isValid() && url.isLocalFile()) {
			loadPath = url.toLocalFile();
		}
	}

	if(outBasename) {
		*outBasename = io::PathInfo(path).basename();
	}
	return loadPath;
}
