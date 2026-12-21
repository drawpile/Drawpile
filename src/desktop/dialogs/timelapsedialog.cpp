// SPDX-License-Identifier: GPL-3.0-or-later
extern "C" {
#include <dpengine/image.h>
#include <dpmsg/messages.h>
}
#include "desktop/dialogs/colordialog.h"
#include "desktop/dialogs/timelapsedialog.h"
#include "desktop/filewrangler.h"
#include "desktop/main.h"
#include "desktop/utils/widgetutils.h"
#include "desktop/widgets/groupedtoolbutton.h"
#include "desktop/widgets/kis_slider_spin_box.h"
#include "desktop/widgets/noscroll.h"
#include "desktop/widgets/timelapsepreview.h"
#include "libclient/canvas/paintengine.h"
#include "libclient/config/config.h"
#include "libclient/drawdance/documentmetadata.h"
#include "libclient/drawdance/image.h"
#include "libclient/export/timelapsesaverrunnable.h"
#include "libclient/export/videoformat.h"
#include "libshared/util/paths.h"
#include <QAction>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialogButtonBox>
#include <QFile>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStackedWidget>
#include <QThreadPool>
#include <QVBoxLayout>
#include <QtColorWidgets/ColorPreview>
#include <cmath>
#include <functional>
#ifdef DRAWPILE_FFMPEG_DIALOG
#	include "desktop/dialogs/ffmpegdialog.h"
#endif

namespace dialogs {

TimelapseDialog::TimelapseDialog(
	canvas::PaintEngine *paintEngine, const QRect &crop, bool inFrameView,
	double flipbookSpeedPercent, int flipbookFrameRangeFirst,
	int flipbookFrameRangeLast, QWidget *parent)
	: QDialog(parent)
	, m_canvasState(paintEngine->viewCanvasState())
	, m_vmf(paintEngine->viewModeFilter(m_vmb, m_canvasState))
	, m_crop(crop)
	, m_inFrameView(inFrameView)
{
	setWindowTitle(tr("Timelapse"));
	utils::makeModal(this);
	resize(600, 600);

	QVBoxLayout *layout = new QVBoxLayout;
	setLayout(layout);

	QSplitter *splitter = new QSplitter(Qt::Vertical);
	layout->addWidget(splitter, 1);

	m_timelapsePreview = new widgets::TimelapsePreview;
	m_timelapsePreview->setMinimumHeight(100);
	splitter->addWidget(m_timelapsePreview);

	m_scroll = new QScrollArea;
	m_scroll->setContentsMargins(0, 0, 0, 0);
	utils::KineticScroller *kineticScroller = utils::bindKineticScrollingWith(
		m_scroll, Qt::ScrollBarAsNeeded, Qt::ScrollBarAlwaysOn);
	splitter->addWidget(m_scroll);

	QWidget *scrollWidget = new QWidget;
	m_scroll->setWidget(scrollWidget);
	m_scroll->setWidgetResizable(true);

	QVBoxLayout *scrollLayout = new QVBoxLayout(scrollWidget);
	scrollLayout->setSpacing(0);

	m_settingsPage = new QWidget;
	m_progressPage = new QWidget;
	m_finishPage = new QWidget;
	m_settingsPage->hide();
	m_progressPage->hide();
	m_finishPage->hide();
	m_settingsPage->setContentsMargins(0, 0, 0, 0);
	m_progressPage->setContentsMargins(0, 0, 0, 0);
	m_finishPage->setContentsMargins(0, 0, 0, 0);
	scrollLayout->addWidget(m_settingsPage);
	scrollLayout->addWidget(m_progressPage);
	scrollLayout->addWidget(m_finishPage);
	scrollLayout->addStretch();

	QVBoxLayout *settingsLayout = new QVBoxLayout(m_settingsPage);
	settingsLayout->setContentsMargins(0, 0, 0, 0);

	QFormLayout *settingsForm = new QFormLayout;
	settingsForm->setContentsMargins(0, 0, 0, 0);
	settingsLayout->addLayout(settingsForm);

	struct LogoLocationDefinition {
		widgets::GroupedToolButton::GroupPosition groupPosition;
		QString iconName;
		QString toolTip;
		LogoLocation location;
	};

	LogoLocationDefinition logoLocationDefinitions[] = {
		{
			widgets::GroupedToolButton::GroupLeft,
			QStringLiteral("drawpile_close"),
			tr("None"),
			LogoLocation::None,
		},
		{
			widgets::GroupedToolButton::GroupCenter,
			QStringLiteral("drawpile_topleft"),
			tr("Top-left"),
			LogoLocation::TopLeft,
		},
		{
			widgets::GroupedToolButton::GroupCenter,
			QStringLiteral("drawpile_topright"),
			tr("Top-right"),
			LogoLocation::TopRight,
		},
		{
			widgets::GroupedToolButton::GroupCenter,
			QStringLiteral("drawpile_bottomleft"),
			tr("Bottom-left"),
			LogoLocation::BottomLeft,
		},
		{
			widgets::GroupedToolButton::GroupRight,
			QStringLiteral("drawpile_bottomright"),
			tr("Bottom-right"),
			LogoLocation::BottomRight,
		},
	};

	QHBoxLayout *logoLayout = new QHBoxLayout;
	logoLayout->setSpacing(0);
	settingsForm->addRow(tr("Logo:"), logoLayout);
	m_logoLocationGroup = new QButtonGroup(this);

	for(const LogoLocationDefinition &def : logoLocationDefinitions) {
		widgets::GroupedToolButton *btn =
			new widgets::GroupedToolButton(def.groupPosition);
		btn->setToolButtonStyle(Qt::ToolButtonIconOnly);
		btn->setCheckable(true);
		btn->setToolTip(def.toolTip);
		btn->setIcon(QIcon::fromTheme(def.iconName));
		m_logoLocationGroup->addButton(btn, int(def.location));
		logoLayout->addWidget(btn);
	}

	m_logoLocationGroup->button(int(LogoLocation::Default))->setChecked(true);
	connect(
		m_logoLocationGroup,
		QOverload<QAbstractButton *>::of(&QButtonGroup::buttonClicked), this,
		&TimelapseDialog::updateLogoRect);

	bool anyFormatFfmpegSupported;
	QVector<VideoFormatOption> formatOptions = getVideoFormatOptions(
		VideoFormatApplication::Timelapse, &anyFormatFfmpegSupported);
	m_formatCombo = new widgets::NoScrollComboBox;
	settingsForm->addRow(tr("Format:"), m_formatCombo);

	for(const VideoFormatOption &vfo : formatOptions) {
		if(vfo.nonFfmpegSupported) {
			m_formatCombo->addItem(vfo.title, int(vfo.format));
		}
	}

	if(anyFormatFfmpegSupported) {
		bool needSeparator = true;
		for(const VideoFormatOption &vfo : formatOptions) {
			if(vfo.isOnlyFfmpegSupported()) {
				if(needSeparator) {
					needSeparator = false;
					int separatorIndex = m_formatCombo->count();
					if(separatorIndex != 0) {
						m_formatCombo->insertSeparator(separatorIndex);
					}
				}

				m_formatCombo->addItem(vfo.title, int(vfo.format));
			}
		}

		m_ffmpegFormatNote = new utils::FormNote(
			tr("This format requires FFmpeg, click here to set it up."), false,
			QIcon::fromTheme(QStringLiteral("dialog-warning")), true);
		m_ffmpegFormatNote->hide();
		settingsForm->addRow(nullptr, m_ffmpegFormatNote);
		connect(
			m_ffmpegFormatNote, &utils::FormNote::linkClicked, this,
			&TimelapseDialog::showFfmpegSettings);
	}

	connect(
		m_formatCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
		this, &TimelapseDialog::updateFormat);

	m_durationSpeedLabelStack = new QStackedWidget();
	m_durationSpeedContentStack = new QStackedWidget();
	settingsForm->addRow(
		m_durationSpeedLabelStack, m_durationSpeedContentStack);

	QWidget *durationWidget = new QWidget;
	durationWidget->setContentsMargins(0, 0, 0, 0);
	m_durationSpeedLabelStack->addWidget(new QLabel(tr("Duration:")));
	m_durationSpeedContentStack->addWidget(durationWidget);

	QHBoxLayout *durationLayout = new QHBoxLayout(durationWidget);
	durationLayout->setContentsMargins(0, 0, 0, 0);

	m_minutesSpinner = new widgets::NoScrollKisSliderSpinBox;
	m_minutesSpinner->setIndeterminate(true);
	m_minutesSpinner->setRange(0, 600);
	durationLayout->addWidget(m_minutesSpinner, 1);
	kineticScroller->disableKineticScrollingOnWidget(m_minutesSpinner);
	connect(
		m_minutesSpinner, QOverload<int>::of(&KisSliderSpinBox::valueChanged),
		this, &TimelapseDialog::updateMinutesText);
	updateMinutesText(m_minutesSpinner->value());

	m_secondsSpinner = new widgets::NoScrollKisSliderSpinBox;
	m_secondsSpinner->setIndeterminate(true);
	m_secondsSpinner->setRange(0, 59);
	durationLayout->addWidget(m_secondsSpinner, 1);
	kineticScroller->disableKineticScrollingOnWidget(m_secondsSpinner);
	connect(
		m_secondsSpinner, QOverload<int>::of(&KisSliderSpinBox::valueChanged),
		this, &TimelapseDialog::updateSecondsText);
	updateSecondsText(m_secondsSpinner->value());

	widgets::GroupedToolButton *durationButton =
		new widgets::GroupedToolButton(widgets::GroupedToolButton::NotGrouped);
	durationButton->setToolButtonStyle(Qt::ToolButtonIconOnly);
	durationButton->setIcon(
		QIcon::fromTheme(QStringLiteral("application-menu")));
	durationButton->setPopupMode(QToolButton::InstantPopup);
	durationLayout->addWidget(durationButton);

	QMenu *durationMenu = new QMenu;
	durationButton->setMenu(durationMenu);

	QAction *speedSwitchAction = durationMenu->addAction(tr("Switch to speed"));
	connect(
		speedSwitchAction, &QAction::triggered, this,
		&TimelapseDialog::switchToSpeed);

	durationMenu->addSection(tr("Duration presets:"));

	for(int seconds : {30, 45, 60, 90, 120, 150, 180, 300, 600}) {
		QAction *action = durationMenu->addAction(utils::formatTime(seconds));
		connect(
			action, &QAction::triggered, this,
			std::bind(&TimelapseDialog::setDurationSeconds, this, seconds));
	}

	QWidget *speedWidget = new QWidget;
	durationWidget->setContentsMargins(0, 0, 0, 0);
	m_durationSpeedLabelStack->addWidget(new QLabel(tr("Speed:")));
	m_durationSpeedContentStack->addWidget(speedWidget);

	QHBoxLayout *speedLayout = new QHBoxLayout(speedWidget);
	speedLayout->setContentsMargins(0, 0, 0, 0);

	m_speedSpinner = new widgets::NoScrollKisSliderSpinBox;
	m_speedSpinner->setRange(1, 999999);
	m_speedSpinner->setExponentRatio(3.0);
	m_speedSpinner->setSuffix(QStringLiteral("%"));
	speedLayout->addWidget(m_speedSpinner, 1);
	kineticScroller->disableKineticScrollingOnWidget(m_speedSpinner);

	widgets::GroupedToolButton *speedButton =
		new widgets::GroupedToolButton(widgets::GroupedToolButton::NotGrouped);
	speedButton->setToolButtonStyle(Qt::ToolButtonIconOnly);
	speedButton->setIcon(QIcon::fromTheme(QStringLiteral("application-menu")));
	speedButton->setPopupMode(QToolButton::InstantPopup);
	speedLayout->addWidget(speedButton);

	QMenu *speedMenu = new QMenu;
	speedButton->setMenu(speedMenu);

	QAction *durationSwitchAction =
		speedMenu->addAction(tr("Switch to duration"));
	connect(
		durationSwitchAction, &QAction::triggered, this,
		&TimelapseDialog::switchToDuration);

	speedMenu->addSection(tr("Speed presets:"));

	for(int speed : {1, 10, 100, 1000}) {
		QAction *action =
			speedMenu->addAction(QStringLiteral("%1x").arg(speed));
		connect(
			action, &QAction::triggered, m_speedSpinner,
			std::bind(
				&KisSliderSpinBox::setValue, m_speedSpinner, speed * 100));
	}

	m_widthSpinner = new widgets::NoScrollKisSliderSpinBox;
	m_heightSpinner = new widgets::NoScrollKisSliderSpinBox;
	m_widthSpinner->setIndeterminate(true);
	m_heightSpinner->setIndeterminate(true);
	m_widthSpinner->setRange(1, 9999);
	m_heightSpinner->setRange(1, 9999);

	QHBoxLayout *resolutionLayout = new QHBoxLayout;
	resolutionLayout->setContentsMargins(0, 0, 0, 0);
	resolutionLayout->setSpacing(8);
	resolutionLayout->addWidget(m_widthSpinner, 1);
	resolutionLayout->addWidget(new QLabel(QStringLiteral("x")));
	resolutionLayout->addWidget(m_heightSpinner, 1);
	resolutionLayout->addWidget(new QLabel(tr("pixels")));
	settingsForm->addRow(tr("Resolution:"), resolutionLayout);

	kineticScroller->disableKineticScrollingOnWidget(m_widthSpinner);
	kineticScroller->disableKineticScrollingOnWidget(m_heightSpinner);

	m_keepAspectCheckBox = new QCheckBox(tr("Keep aspect ratio"));
	m_keepAspectCheckBox->setChecked(true);
	settingsForm->addRow(nullptr, m_keepAspectCheckBox);

	bool haveCrop = !m_crop.isEmpty();
	m_cropCheckBox = new QCheckBox(tr("Crop to selection area"));
	m_cropCheckBox->setEnabled(haveCrop);
	m_cropCheckBox->setChecked(haveCrop);
	settingsForm->addRow(nullptr, m_cropCheckBox);
	if(haveCrop) {
		connect(
			m_cropCheckBox, &QCheckBox::clicked, this,
			&TimelapseDialog::setUseCrop);
	}

	m_dimensionsNote = utils::formNote(
		tr("Video with dimensions larger than 1920 pixels is not widely "
		   "supported. Many devices and platforms won't play them properly, "
		   "degrade their quality or refuse to recognize them altogether."),
		QSizePolicy::Label, QIcon::fromTheme("dialog-warning"));
	m_dimensionsNote->hide();
	settingsForm->addRow(nullptr, m_dimensionsNote);

	connect(
		m_widthSpinner, QOverload<int>::of(&KisSliderSpinBox::valueChanged),
		this, &TimelapseDialog::updateWidth);
	connect(
		m_heightSpinner, QOverload<int>::of(&KisSliderSpinBox::valueChanged),
		this, &TimelapseDialog::updateHeight);
	connect(
		m_keepAspectCheckBox, &QCheckBox::clicked, this,
		&TimelapseDialog::updateAspectRatio);

	if(m_canvasState.hasAnimation()) {
		drawdance::DocumentMetadata documentMetadata =
			m_canvasState.documentMetadata();
		documentMetadata.effectiveFrameRange(
			m_frameRangeFirst, m_frameRangeLast);
		m_animationFramerate = documentMetadata.effectiveFramerate();

		m_animationResultCheckBox =
			new QCheckBox(tr("Play animation as result"));
		m_animationResultCheckBox->setChecked(inFrameView);
		settingsForm->addRow(nullptr, m_animationResultCheckBox);
		connect(
			m_animationResultCheckBox, &QCheckBox::clicked, this,
			&TimelapseDialog::updateAnimation);

		// Only offer the flipbook parameters if they are valid and different
		// from the canvas parameters.
		int frameCount = m_canvasState.frameCount();
		bool flipbookParametersValid =
			flipbookSpeedPercent > 0.0 && flipbookFrameRangeFirst >= 0 &&
			flipbookFrameRangeLast >= 0 &&
			flipbookFrameRangeFirst <= flipbookFrameRangeLast &&
			flipbookFrameRangeLast < frameCount;

		if(flipbookParametersValid) {
			m_flipbookFrameRangeFirst = flipbookFrameRangeFirst;
			m_flipbookFrameRangeLast = flipbookFrameRangeLast;
			m_flipbookFramerate =
				m_animationFramerate * (flipbookSpeedPercent / 100.0);

			bool flipbookParametersDifferent =
				m_flipbookFrameRangeFirst != m_frameRangeFirst ||
				m_flipbookFrameRangeLast != m_frameRangeLast ||
				std::abs(m_flipbookFramerate - m_animationFramerate) >= 0.01;

			if(flipbookParametersDifferent) {
				m_animationFlipbookCheckBox =
					new QCheckBox(tr("Use flipbook range and speed"));
				m_animationFlipbookCheckBox->hide();
				settingsForm->addRow(nullptr, m_animationFlipbookCheckBox);
			}
		}
	}

	if(anyFormatFfmpegSupported) {
		QHBoxLayout *ffmpegButtonLayout = new QHBoxLayout;
		ffmpegButtonLayout->setContentsMargins(0, 0, 0, 0);
		settingsLayout->addLayout(ffmpegButtonLayout);

		m_ffmpegButton = new QPushButton(
			QIcon::fromTheme(QStringLiteral("kdenlive-show-video")), QString());
		utils::setWidgetRetainSizeWhenHidden(m_ffmpegButton, true);
		m_ffmpegButton->setFlat(true);
		m_ffmpegButton->hide();
		ffmpegButtonLayout->addWidget(m_ffmpegButton);
		connect(
			m_ffmpegButton, &QPushButton::clicked, this,
			&TimelapseDialog::showFfmpegSettings);

		ffmpegButtonLayout->addStretch();
	} else {
		utils::addFormSpacer(settingsLayout);
	}

	QHBoxLayout *advancedButtonLayout = new QHBoxLayout;
	advancedButtonLayout->setContentsMargins(0, 0, 0, 0);
	settingsLayout->addLayout(advancedButtonLayout);

	m_advancedButton = new QPushButton(tr("Advanced settings"));
	m_advancedButton->setFlat(true);
	advancedButtonLayout->addWidget(m_advancedButton);
	connect(
		m_advancedButton, &QPushButton::clicked, this,
		&TimelapseDialog::toggleAdvanced);

	advancedButtonLayout->addStretch();

	m_advancedWidget = new QWidget;
	m_advancedWidget->setContentsMargins(0, 0, 0, 0);
	m_advancedWidget->setEnabled(false);
	m_advancedWidget->setVisible(false);
	settingsLayout->addWidget(m_advancedWidget);

	QFormLayout *advancedForm = new QFormLayout(m_advancedWidget);
	advancedForm->setContentsMargins(0, 0, 0, 0);

	m_encoderCombo = new widgets::NoScrollComboBox;
	advancedForm->addRow(tr("Encoder:"), m_encoderCombo);
	connect(
		m_encoderCombo, QOverload<int>::of(&QComboBox::currentIndexChanged),
		this, &TimelapseDialog::updateEncoder);

	if(anyFormatFfmpegSupported) {
		m_ffmpegEncoderNote = new utils::FormNote(
			tr("This encoder requires FFmpeg, click here to set it up."), false,
			QIcon::fromTheme(QStringLiteral("dialog-warning")), true);
		m_ffmpegEncoderNote->hide();
		advancedForm->addRow(nullptr, m_ffmpegEncoderNote);
		connect(
			m_ffmpegEncoderNote, &utils::FormNote::linkClicked, this,
			&TimelapseDialog::showFfmpegSettings);
	}

	QPair<QString, int> interpolationPairs[] = {
		//: Image scaling option that picks an algorithm automatically.
		{tr("Automatic", "interpolation"),
		 int(DP_IMAGE_SCALE_INTERPOLATION_GUESS)},
		//: The name of an image scaling algorithm, lanczos scaling.
		{tr("Lanczos", "interpolation"),
		 int(DP_IMAGE_SCALE_INTERPOLATION_LANCZOS)},
		//: The name of an image scaling algorithm, bicubic scaling.
		{tr("Bicubic", "interpolation"),
		 int(DP_IMAGE_SCALE_INTERPOLATION_BICUBIC)},
		{QCoreApplication::translate("tools::TransformSettings", "Bilinear"),
		 int(DP_IMAGE_SCALE_INTERPOLATION_BILINEAR)},
		{QCoreApplication::translate("tools::TransformSettings", "Binary"),
		 int(DP_MSG_TRANSFORM_REGION_MODE_BINARY)},
		{QCoreApplication::translate(
			 "tools::TransformSettings", "CleanEdge Pixel Art"),
		 int(DP_MSG_TRANSFORM_REGION_MODE_CLEAN_EDGE)},
		{QCoreApplication::translate("tools::TransformSettings", "Nearest"),
		 int(DP_IMAGE_SCALE_INTERPOLATION_NEAREST)},
	};

	m_interpolationCombo = new widgets::NoScrollComboBox;
	for(const QPair<QString, int> &p : interpolationPairs) {
		int interpolation = p.second;
		if(DP_image_scale_interpolation_supported(interpolation)) {
			m_interpolationCombo->addItem(p.first, interpolation);
		}
	}
	advancedForm->addRow(tr("Interpolation:"), m_interpolationCombo);

	m_ownCheckBox = new QCheckBox(tr("Only time own drawing"));
	advancedForm->addRow(tr("Timing:"), m_ownCheckBox);

	m_backgroundPreview = new color_widgets::ColorPreview;
	m_backgroundPreview->setDisplayMode(
		color_widgets::ColorPreview::DisplayMode::AllAlpha);
	m_backgroundPreview->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
	m_backgroundPreview->setCursor(Qt::PointingHandCursor);
	m_backgroundPreview->setColor(Qt::transparent);
	advancedForm->addRow(
		QCoreApplication::translate(
			"dialogs::startdialog::Create", "Background:"),
		m_backgroundPreview);
	connect(
		m_backgroundPreview, &color_widgets::ColorPreview::clicked, this,
		&TimelapseDialog::pickBackgroundColor);
	connect(
		m_backgroundPreview, &color_widgets::ColorPreview::colorChanged, this,
		&TimelapseDialog::updatePreviewCanvas);

	m_backdropPreview = new color_widgets::ColorPreview;
	m_backdropPreview->setDisplayMode(
		color_widgets::ColorPreview::DisplayMode::AllAlpha);
	m_backdropPreview->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
	m_backdropPreview->setCursor(Qt::PointingHandCursor);
	advancedForm->addRow(tr("Backdrop:"), m_backdropPreview);
	connect(
		m_backdropPreview, &color_widgets::ColorPreview::clicked, this,
		&TimelapseDialog::pickBackdropColor);

	m_logoScaleSlider = new widgets::NoScrollKisDoubleSliderSpinBox;
	m_logoScaleSlider->setRange(0.01, 0.5, 3);
	m_logoScaleSlider->setSingleStep(0.01);
	advancedForm->addRow(tr("Logo scale:"), m_logoScaleSlider);
	kineticScroller->disableKineticScrollingOnWidget(m_logoScaleSlider);
	connect(
		m_logoScaleSlider,
		QOverload<double>::of(&KisDoubleSliderSpinBox::valueChanged), this,
		&TimelapseDialog::updateLogoRect);

	m_logoOffsetXSlider = new widgets::NoScrollKisDoubleSliderSpinBox;
	m_logoOffsetYSlider = new widgets::NoScrollKisDoubleSliderSpinBox;
	m_logoOffsetXSlider->setRange(0.0, 50.0, 3);
	m_logoOffsetYSlider->setRange(0.0, 50.0, 3);
	m_logoOffsetXSlider->setSingleStep(0.01);
	m_logoOffsetYSlider->setSingleStep(0.01);

	QHBoxLayout *logoOffsetLayout = new QHBoxLayout;
	logoOffsetLayout->setSpacing(8);
	logoOffsetLayout->addWidget(m_logoOffsetXSlider, 1);
	logoOffsetLayout->addWidget(new QLabel(QStringLiteral("x")));
	logoOffsetLayout->addWidget(m_logoOffsetYSlider, 1);
	kineticScroller->disableKineticScrollingOnWidget(m_logoOffsetXSlider);
	kineticScroller->disableKineticScrollingOnWidget(m_logoOffsetYSlider);
	connect(
		m_timelapsePreview, &widgets::TimelapsePreview::logoMoved, this,
		&TimelapseDialog::updateLogoOffsetsFromPreview);

	advancedForm->addRow(tr("Logo padding:"), logoOffsetLayout);
	connect(
		m_logoOffsetXSlider,
		QOverload<double>::of(&KisDoubleSliderSpinBox::valueChanged), this,
		&TimelapseDialog::updateLogoRect);
	connect(
		m_logoOffsetYSlider,
		QOverload<double>::of(&KisDoubleSliderSpinBox::valueChanged), this,
		&TimelapseDialog::updateLogoRect);

	m_logoOpacitySlider = new widgets::NoScrollKisSliderSpinBox;
	m_logoOpacitySlider->setRange(1, 100);
	m_logoOpacitySlider->setSuffix(tr("%"));
	advancedForm->addRow(tr("Logo opacity:"), m_logoOpacitySlider);
	kineticScroller->disableKineticScrollingOnWidget(m_logoOpacitySlider);
	connect(
		m_logoOpacitySlider,
		QOverload<int>::of(&KisSliderSpinBox::valueChanged), this,
		&TimelapseDialog::updateLogoOpacity);

	QString lingerBeforeTitle = tr("Preview result:");
	m_lingerBeforeSlider = new widgets::NoScrollKisDoubleSliderSpinBox;
	m_lingerBeforeSlider->setRange(0.0, 60.0, 2);
	m_lingerBeforeSlider->setSingleStep(0.1);
	m_lingerBeforeSlider->setSuffix(tr(" seconds"));

	if(m_animationResultCheckBox) {
		m_lingerAnimationBeforeSlider = new widgets::NoScrollKisSliderSpinBox;
		m_lingerAnimationBeforeSlider->setRange(0, 99);
		m_lingerAnimationBeforeSlider->hide();
		bindAnimationLoopSlider(m_lingerAnimationBeforeSlider);
		kineticScroller->disableKineticScrollingOnWidget(
			m_lingerAnimationBeforeSlider);

		QHBoxLayout *lingerBeforeLayout = new QHBoxLayout;
		lingerBeforeLayout->setContentsMargins(0, 0, 0, 0);
		lingerBeforeLayout->setSpacing(0);
		lingerBeforeLayout->addWidget(m_lingerBeforeSlider);
		lingerBeforeLayout->addWidget(m_lingerAnimationBeforeSlider);
		advancedForm->addRow(lingerBeforeTitle, lingerBeforeLayout);
	} else {
		advancedForm->addRow(lingerBeforeTitle, m_lingerBeforeSlider);
	}

	kineticScroller->disableKineticScrollingOnWidget(m_lingerBeforeSlider);

	QHBoxLayout *flashLayout = new QHBoxLayout;
	flashLayout->setContentsMargins(0, 0, 0, 0);
	advancedForm->addRow(tr("Flash:"), flashLayout);

	m_flashPreview = new color_widgets::ColorPreview;
	m_flashPreview->setDisplayMode(
		color_widgets::ColorPreview::DisplayMode::AllAlpha);
	m_flashPreview->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
	m_flashPreview->setCursor(Qt::PointingHandCursor);
	flashLayout->addWidget(m_flashPreview);
	connect(
		m_flashPreview, &color_widgets::ColorPreview::clicked, this,
		&TimelapseDialog::pickFlashColor);

	m_flashSlider = new widgets::NoScrollKisDoubleSliderSpinBox;
	m_flashSlider->setRange(0.0, 60.0, 2);
	m_flashSlider->setSingleStep(0.1);
	m_flashSlider->setSuffix(tr(" seconds"));
	flashLayout->addWidget(m_flashSlider);
	kineticScroller->disableKineticScrollingOnWidget(m_flashSlider);

	QString lingerAfterTitle = tr("Linger result:");
	m_lingerAfterSlider = new widgets::NoScrollKisDoubleSliderSpinBox;
	m_lingerAfterSlider->setRange(0.0, 60.0, 2);
	m_lingerAfterSlider->setSingleStep(0.1);
	m_lingerAfterSlider->setSuffix(tr(" seconds"));
	kineticScroller->disableKineticScrollingOnWidget(m_lingerAfterSlider);

	if(m_animationResultCheckBox) {
		m_lingerAnimationAfterSlider = new widgets::NoScrollKisSliderSpinBox;
		m_lingerAnimationAfterSlider->setRange(0, 99);
		m_lingerAnimationAfterSlider->hide();
		bindAnimationLoopSlider(m_lingerAnimationAfterSlider);
		kineticScroller->disableKineticScrollingOnWidget(
			m_lingerAnimationAfterSlider);

		QHBoxLayout *lingerAfterLayout = new QHBoxLayout;
		lingerAfterLayout->setContentsMargins(0, 0, 0, 0);
		lingerAfterLayout->setSpacing(0);
		lingerAfterLayout->addWidget(m_lingerAfterSlider);
		lingerAfterLayout->addWidget(m_lingerAnimationAfterSlider);
		advancedForm->addRow(lingerAfterTitle, lingerAfterLayout);
	} else {
		advancedForm->addRow(lingerAfterTitle, m_lingerAfterSlider);
	}

	m_maxDeltaSlider = new widgets::NoScrollKisDoubleSliderSpinBox;
	m_maxDeltaSlider->setRange(0.01, 10.0, 2);
	m_maxDeltaSlider->setSingleStep(0.1);
	m_maxDeltaSlider->setSuffix(tr(" seconds"));
	m_maxDeltaSlider->setExponentRatio(3.0);
	advancedForm->addRow(tr("Interval limit:"), m_maxDeltaSlider);
	kineticScroller->disableKineticScrollingOnWidget(m_maxDeltaSlider);

	m_maxQueueEntriesSlider = new widgets::NoScrollKisSliderSpinBox;
	m_maxQueueEntriesSlider->setRange(1, 100);
	advancedForm->addRow(tr("Queue size:"), m_maxQueueEntriesSlider);
	kineticScroller->disableKineticScrollingOnWidget(m_maxQueueEntriesSlider);

	m_framerateSlider = new widgets::NoScrollKisDoubleSliderSpinBox;
	m_framerateSlider->setRange(1.0, 300.0, 2);
	m_framerateSlider->setExponentRatio(3.0);
	//: Frames per second.
	m_framerateSlider->setSuffix(tr(" FPS"));
	advancedForm->addRow(tr("Framerate:"), m_framerateSlider);
	kineticScroller->disableKineticScrollingOnWidget(m_framerateSlider);

	m_framerateNote = utils::formNote(
		tr("Video with framerates above 30 FPS is not widely "
		   "supported. Many devices and platforms won't play them properly, "
		   "degrade their quality or refuse to recognize them altogether."),
		QSizePolicy::Label, QIcon::fromTheme("dialog-warning"));
	m_framerateNote->setContentsVisible(false);
	advancedForm->addRow(nullptr, m_framerateNote);

	connect(
		m_framerateSlider,
		QOverload<double>::of(&KisDoubleSliderSpinBox::valueChanged), this,
		&TimelapseDialog::updateFramerateNote);

	settingsLayout->addStretch();

	QVBoxLayout *progressLayout = new QVBoxLayout(m_progressPage);
	progressLayout->setContentsMargins(0, 0, 0, 0);
	progressLayout->addStretch();

	m_progressLabel = new QLabel;
	m_progressLabel->setAlignment(Qt::AlignCenter);
	m_progressLabel->setWordWrap(true);
	progressLayout->addWidget(m_progressLabel);

	m_progressBar = new QProgressBar;
	progressLayout->addWidget(m_progressBar);

	m_timingLabel = new QLabel;
	m_timingLabel->setAlignment(Qt::AlignCenter);
	m_timingLabel->setWordWrap(true);
	progressLayout->addWidget(m_timingLabel);

	progressLayout->addStretch();

	QVBoxLayout *finishLayout = new QVBoxLayout(m_finishPage);
	finishLayout->setContentsMargins(0, 0, 0, 0);
	finishLayout->addStretch();

	m_finishLabel = new QLabel;
	m_finishLabel->setAlignment(Qt::AlignCenter);
	m_finishLabel->setWordWrap(true);
	finishLayout->addWidget(m_finishLabel);

	finishLayout->addStretch();

	m_buttons = new QDialogButtonBox();
	layout->addWidget(m_buttons);

	splitter->setCollapsible(0, true);
	splitter->setCollapsible(1, false);
	splitter->setStretchFactor(0, 0);
	splitter->setStretchFactor(1, 1);
	if(splitter->handleWidth() < 12) {
		splitter->setHandleWidth(12);
	}
	splitter->setSizes({280, 2000});

	updatePreviewCanvas();
	showSettingsPage();
	setDefaultResolutions();
	updateCurrentResolution();
	updateAnimation();
	loadSettings();
	updateFormat();
	updateFfmpegFormatIcons();
}

TimelapseDialog::~TimelapseDialog()
{
	if(!m_tempPath.isEmpty()) {
		QFile::remove(m_tempPath);
	}
}

void TimelapseDialog::setTempPath(const QString &tempPath)
{
	if(m_tempPath.isEmpty()) {
		m_tempPath = tempPath;
		updateExportButton();
	} else {
		qWarning(
			"Timelapse path is already set to '%s', not setting it to '%s'",
			qUtf8Printable(m_tempPath), qUtf8Printable(tempPath));
		if(!tempPath.isEmpty()) {
			QFile::remove(tempPath);
		}
	}
}

void TimelapseDialog::accept()
{
	if(!m_saver) {
		if(isCurrentEncoderFfmpeg() && m_ffmpegPath.isEmpty()) {
			QMessageBox *box = utils::showQuestion(
				this, tr("FFmpeg"),
				tr("The selected encoder requires FFmpeg. Do you want to set "
				   "it up now?"));
			connect(
				box, &QMessageBox::accepted, this,
				&TimelapseDialog::showFfmpegSettings);
			return;
		}

		saveSettings();

		int format = m_formatCombo->currentData().toInt();
		QString outputPath = choosePath(format);
		if(!outputPath.isEmpty()) {
			bool lingerAnimation = m_animationResultCheckBox &&
								   m_animationResultCheckBox->isChecked();
			double flashSeconds = m_flashSlider->value();

			bool usingDuration =
				m_durationSpeedContentStack->currentIndex() != SPEED_PAGE_INDEX;
			double playbackSecondsOrSpeed;
			if(usingDuration) {
				playbackSecondsOrSpeed = getDurationSeconds() - flashSeconds;
			} else {
				playbackSecondsOrSpeed =
					double(m_speedSpinner->value()) / -100.0;
			}

			double lingerBeforeSeconds, lingerAfterSeconds;
			int lingerBeforeLoops, lingerAfterLoops;
			int frameRangeFirst, frameRangeLast;
			double animationFramerate;
			if(lingerAnimation) {
				lingerBeforeSeconds = 0.0;
				lingerAfterSeconds = 0.0;
				lingerBeforeLoops = m_lingerAnimationBeforeSlider->value();
				lingerAfterLoops = m_lingerAnimationAfterSlider->value();

				if(m_animationFlipbookCheckBox &&
				   m_animationFlipbookCheckBox->isChecked()) {
					frameRangeFirst = m_flipbookFrameRangeFirst;
					frameRangeLast = m_flipbookFrameRangeLast;
					animationFramerate = m_flipbookFramerate;
				} else {
					frameRangeFirst = m_frameRangeFirst;
					frameRangeLast = m_frameRangeLast;
					animationFramerate = m_animationFramerate;
				}

				if(usingDuration) {
					int frames = frameRangeLast - frameRangeFirst + 1;
					playbackSecondsOrSpeed -=
						double(lingerBeforeLoops * frames) / animationFramerate;
					playbackSecondsOrSpeed -=
						double(lingerAfterLoops * frames) / animationFramerate;
				}
			} else {
				lingerBeforeSeconds = m_lingerBeforeSlider->value();
				lingerAfterSeconds = m_lingerAfterSlider->value();
				lingerBeforeLoops = 0;
				lingerAfterLoops = 0;
				frameRangeFirst = -1;
				frameRangeLast = -2;
				animationFramerate = 0.0;
				if(usingDuration) {
					playbackSecondsOrSpeed -= lingerBeforeSeconds;
					playbackSecondsOrSpeed -= lingerAfterSeconds;
				}
			}

			if(usingDuration && playbackSecondsOrSpeed < 1.0) {
				playbackSecondsOrSpeed = 1.0;
			}

			const config::Config *cfg = dpAppConfig();
			m_saver = new TimelapseSaverRunnable(
				m_canvasState, &m_vmf, m_ffmpegPath, outputPath, m_tempPath,
				currentEncoderKey(), format, m_widthSpinner->value(),
				m_heightSpinner->value(),
				m_interpolationCombo->currentData().toInt(),
				m_cropCheckBox->isChecked() ? m_crop : QRect(),
				getOverrideBackgroundColor(), m_backdropPreview->color(),
				cfg->getCheckerColor1(), cfg->getCheckerColor2(),
				m_flashPreview->color(), getLogoRect(),
				double(m_logoOpacitySlider->value()) / 100.0, getLogoImage(),
				m_framerateSlider->value(), lingerBeforeSeconds,
				playbackSecondsOrSpeed, flashSeconds, lingerAfterSeconds,
				m_maxDeltaSlider->value(), m_maxQueueEntriesSlider->value(),
				m_ownCheckBox->isChecked(), lingerBeforeLoops, lingerAfterLoops,
				frameRangeFirst, frameRangeLast, animationFramerate);
			m_saver->setAutoDelete(false);

			connect(
				m_saver, &TimelapseSaverRunnable::stepChanged, this,
				&TimelapseDialog::updateProgressLabel, Qt::QueuedConnection);
			connect(
				m_saver, &TimelapseSaverRunnable::progress, this,
				&TimelapseDialog::setProgress, Qt::QueuedConnection);
			connect(
				m_saver, &TimelapseSaverRunnable::frameProgress,
				m_timelapsePreview,
				&widgets::TimelapsePreview::setRenderedFrame,
				Qt::QueuedConnection);
			connect(
				m_saver, &TimelapseSaverRunnable::saveComplete, this,
				&TimelapseDialog::handleSaveComplete, Qt::QueuedConnection);
			connect(
				m_saver, &TimelapseSaverRunnable::saveCancelled, this,
				&TimelapseDialog::handleSaveCancelled, Qt::QueuedConnection);
			connect(
				m_saver, &TimelapseSaverRunnable::saveFailed, this,
				&TimelapseDialog::handleSaveFailed, Qt::QueuedConnection);

			if(usingDuration) {
				m_timingLabel->setText(QString());
			} else {
				connect(
					m_saver, &TimelapseSaverRunnable::durationCalculated, this,
					&TimelapseDialog::updateTimingLabel, Qt::QueuedConnection);
				m_timingLabel->setText(tr("Calculating video duration…"));
			}

			m_cancelling = false;
			m_progressLabel->setText(tr("Starting export…"));
			m_progressBar->reset();
			m_progressBar->setRange(0, 0);
			m_timelapsePreview->setAcceptRender(true);
			showProgressPage();

			QThreadPool::globalInstance()->start(m_saver);
		}
	}
}

void TimelapseDialog::reject()
{
	if(m_saver) {
		m_cancelling = true;
		m_progressLabel->setText(tr("Cancelling…"));
		m_saver->cancelExport();
	} else {
		saveSettings();
		QDialog::reject();
	}
}

void TimelapseDialog::setDefaultResolutions()
{
	m_fullResolution = calculateResolution(m_canvasState.size());
	if(m_crop.isEmpty()) {
		m_cropResolution = m_fullResolution;
	} else {
		m_cropResolution = calculateResolution(m_crop.size());
	}
}

QSize TimelapseDialog::calculateResolution(const QSize &inputSize)
{
	QSize size = drawdance::thumbnailDimensions(
		inputSize, QSize(
					   qMin(inputSize.width(), DEFAULT_MAX_WIDTH),
					   qMin(inputSize.height(), DEFAULT_MAX_HEIGHT)));
	if(size.isEmpty()) {
		return QSize(DEFAULT_FALLBACK_WIDTH, DEFAULT_FALLBACK_HEIGHT);
	} else {
		return size;
	}
}

void TimelapseDialog::updateCurrentResolution()
{
	QSize currentSize;
	if(m_cropCheckBox->isChecked()) {
		currentSize = m_cropResolution;
	} else {
		currentSize = m_fullResolution;
	}

	QSignalBlocker widthBlocker(m_widthSpinner);
	QSignalBlocker heightBlocker(m_heightSpinner);
	m_widthSpinner->setValue(currentSize.width());
	m_heightSpinner->setValue(currentSize.height());
	updateAspectRatio(m_keepAspectCheckBox->isChecked());
	updatePreviewCrop();
	updatePreviewSize();
	updateDimensionsNote();
}

void TimelapseDialog::updateAnimation()
{
	if(m_animationResultCheckBox) {
		utils::ScopedUpdateDisabler disabler(this);
		if(m_animationResultCheckBox->isChecked()) {
			m_lingerBeforeSlider->hide();
			m_lingerAfterSlider->hide();
			if(m_animationFlipbookCheckBox) {
				m_animationFlipbookCheckBox->show();
			}
			m_lingerAnimationBeforeSlider->show();
			m_lingerAnimationAfterSlider->show();
		} else {
			if(m_animationFlipbookCheckBox) {
				m_animationFlipbookCheckBox->hide();
			}
			m_lingerAnimationBeforeSlider->hide();
			m_lingerAnimationAfterSlider->hide();
			m_lingerAfterSlider->show();
			m_lingerBeforeSlider->show();
		}
	}
}

void TimelapseDialog::setUseCrop(bool checked)
{
	QSize sizeToSave(m_widthSpinner->value(), m_heightSpinner->value());
	QSize sizeToSet;
	if(checked) {
		m_fullResolution = sizeToSave;
		sizeToSet = m_cropResolution;
	} else {
		m_cropResolution = sizeToSave;
		sizeToSet = m_fullResolution;
	}

	QSignalBlocker widthBlocker(m_widthSpinner);
	QSignalBlocker heightBlocker(m_heightSpinner);
	m_widthSpinner->setValue(sizeToSet.width());
	m_heightSpinner->setValue(sizeToSet.height());
	updateAspectRatio(m_keepAspectCheckBox->isChecked());
	updatePreviewCrop();
	updateLogoRect();
	updatePreviewSize();
	updateDimensionsNote();
}

void TimelapseDialog::resetToDefaultSettings()
{
	m_preferredEncoders.clear();
	m_keepAspectCheckBox->setChecked(true);
	m_cropCheckBox->setChecked(!m_crop.isEmpty());
	setDefaultResolutions();
	updateCurrentResolution();
	resetDefaultExportFormat();
	setDurationSeconds(config::Config::defaultTimelapseDurationSeconds());
	m_speedSpinner->setValue(config::Config::defaultTimelapseSpeedPercent());
	if(!checkLogoLocation(config::Config::defaultTimelapseLogoLocation())) {
		checkLogoLocation(int(LogoLocation::Default));
	}
	if(!selectInterpolation(config::Config::defaultTimelapseInterpolation())) {
		m_interpolationCombo->setCurrentIndex(0);
	}
	m_ownCheckBox->setChecked(config::Config::defaultTimelapseTimeOwnOnly());
	m_backgroundPreview->setColor(Qt::transparent);
	m_backdropPreview->setColor(
		config::Config::defaultTimelapseBackdropColor());
	QSignalBlocker logoScaleBlocker(m_logoScaleSlider);
	m_logoScaleSlider->setValue(config::Config::defaultTimelapseLogoScale());
	QSignalBlocker logoOffsetXBlocker(m_logoOffsetXSlider);
	QSignalBlocker logoOffsetYBlocker(m_logoOffsetYSlider);
	m_logoOffsetXSlider->setValue(
		config::Config::defaultTimelapseLogoOffsetX() * 100.0);
	m_logoOffsetYSlider->setValue(
		config::Config::defaultTimelapseLogoOffsetY() * 100.0);
	QSignalBlocker logoOpacityBlocker(m_logoOpacitySlider);
	m_logoOpacitySlider->setValue(
		config::Config::defaultTimelapseLogoOpacity());
	m_lingerBeforeSlider->setValue(
		config::Config::defaultTimelapseLingerBeforeSeconds());
	m_flashPreview->setColor(config::Config::defaultTimelapseFlashColor());
	m_flashSlider->setValue(config::Config::defaultTimelapseFlashSeconds());
	m_lingerAfterSlider->setValue(
		config::Config::defaultTimelapseLingerAfterSeconds());
	m_maxDeltaSlider->setValue(
		config::Config::defaultTimelapseMaxDeltaSeconds());
	m_maxQueueEntriesSlider->setValue(
		config::Config::defaultTimelapseMaxQueueEntries());
	QSignalBlocker framerateBlocker(m_framerateSlider);
	m_framerateSlider->setValue(config::Config::defaultTimelapseFramerate());

	if(m_animationResultCheckBox) {
		m_animationResultCheckBox->setChecked(m_inFrameView);
		if(m_animationFlipbookCheckBox) {
			m_animationFlipbookCheckBox->setChecked(false);
		}
		m_lingerAnimationBeforeSlider->setValue(
			config::Config::defaultTimelapseLingerBeforeLoops());
		m_lingerAnimationAfterSlider->setValue(
			config::Config::defaultTimelapseLingerAfterLoops());
		updateAnimation();
	}

	switchDurationSpeed(config::Config::defaultTimelapseDurationSpeedMode());
	updateLogoRect();
	updateLogoOpacity(m_logoOpacitySlider->value());
	updateFramerateNote();
	updateEncoder();
}

void TimelapseDialog::resetDefaultExportFormat()
{
	int formats[] = {
		int(VideoFormat::Mp4H264),
		int(VideoFormat::Mp4Av1),
		int(VideoFormat::Mp4Vp9),
		int(VideoFormat::WebmVp8),
	};
	// Pick a format that doesn't require ffmpeg if possible.
	for(int format : formats) {
		if(isVideoFormatSupportedNonFfmpeg(VideoFormat(format)) &&
		   selectExportFormat(format)) {
			return;
		}
	}
	// Otherwise fall back to whatever we are able to use.
	for(int format : formats) {
		if(selectExportFormat(format)) {
			return;
		}
	}
}

void TimelapseDialog::loadSettings()
{
	config::Config *cfg = dpAppConfig();
	m_preferredEncoders = cfg->getTimelapsePreferredEncoders();
	m_ffmpegPath = cfg->getFfmpegPath();
	if(!selectExportFormat(cfg->getTimelapseExportFormat())) {
		resetDefaultExportFormat();
	}
	setDurationSeconds(cfg->getTimelapseDurationSeconds());
	m_speedSpinner->setValue(cfg->getTimelapseSpeedPercent());
	if(!checkLogoLocation(cfg->getTimelapseLogoLocation())) {
		checkLogoLocation(int(LogoLocation::Default));
	}
	updateAdvanced(cfg->getTimelapseShowAdvanced());
	if(!selectInterpolation(cfg->getTimelapseInterpolation())) {
		m_interpolationCombo->setCurrentIndex(0);
	}
	m_ownCheckBox->setChecked(cfg->getTimelapseTimeOwnOnly());
	m_backdropPreview->setColor(cfg->getTimelapseBackdropColor());
	QSignalBlocker logoScaleBlocker(m_logoScaleSlider);
	m_logoScaleSlider->setValue(cfg->getTimelapseLogoScale());
	QSignalBlocker logoOffsetXBlocker(m_logoOffsetXSlider);
	QSignalBlocker logoOffsetYBlocker(m_logoOffsetYSlider);
	m_logoOffsetXSlider->setValue(cfg->getTimelapseLogoOffsetX() * 100.0);
	m_logoOffsetYSlider->setValue(cfg->getTimelapseLogoOffsetY() * 100.0);
	QSignalBlocker logoOpacityBlocker(m_logoOpacitySlider);
	m_logoOpacitySlider->setValue(cfg->getTimelapseLogoOpacity());
	m_lingerBeforeSlider->setValue(cfg->getTimelapseLingerBeforeSeconds());
	m_flashPreview->setColor(cfg->getTimelapseFlashColor());
	m_flashSlider->setValue(cfg->getTimelapseFlashSeconds());
	m_lingerAfterSlider->setValue(cfg->getTimelapseLingerAfterSeconds());
	m_maxDeltaSlider->setValue(cfg->getTimelapseMaxDeltaSeconds());
	m_maxQueueEntriesSlider->setValue(cfg->getTimelapseMaxQueueEntries());
	QSignalBlocker framerateBlocker(m_framerateSlider);
	m_framerateSlider->setValue(cfg->getTimelapseFramerate());

	if(m_animationResultCheckBox) {
		m_animationResultCheckBox->setChecked(m_inFrameView);
		m_lingerAnimationBeforeSlider->setValue(
			cfg->getTimelapseLingerBeforeLoops());
		m_lingerAnimationAfterSlider->setValue(
			cfg->getTimelapseLingerAfterLoops());
		updateAnimation();
	}

	switchDurationSpeed(cfg->getTimelapseDurationSpeedMode());
	updateLogoRect();
	updateLogoOpacity(m_logoOpacitySlider->value());
	updateFramerateNote();
}

void TimelapseDialog::saveSettings()
{
	config::Config *cfg = dpAppConfig();
	cfg->setTimelapsePreferredEncoders(m_preferredEncoders);
	cfg->setTimelapseExportFormat(m_formatCombo->currentData().toInt());
	cfg->setTimelapseDurationSeconds(getDurationSeconds());
	cfg->setTimelapseSpeedPercent(m_speedSpinner->value());
	cfg->setTimelapseDurationSpeedMode(
		m_durationSpeedContentStack->currentIndex());
	cfg->setTimelapseLogoLocation(m_logoLocationGroup->checkedId());
	cfg->setTimelapseShowAdvanced(m_advancedWidget->isEnabled());
	cfg->setTimelapseInterpolation(m_interpolationCombo->currentData().toInt());
	cfg->setTimelapseTimeOwnOnly(m_ownCheckBox->isChecked());
	cfg->setTimelapseBackdropColor(m_backdropPreview->color());
	cfg->setTimelapseLogoScale(m_logoScaleSlider->value());
	cfg->setTimelapseLogoOffsetX(m_logoOffsetXSlider->value() / 100.0);
	cfg->setTimelapseLogoOffsetY(m_logoOffsetYSlider->value() / 100.0);
	cfg->setTimelapseLogoOpacity(m_logoOpacitySlider->value());
	cfg->setTimelapseLingerBeforeSeconds(m_lingerBeforeSlider->value());
	cfg->setTimelapseFlashColor(m_flashPreview->color());
	cfg->setTimelapseFlashSeconds(m_flashSlider->value());
	cfg->setTimelapseLingerAfterSeconds(m_lingerAfterSlider->value());
	cfg->setTimelapseMaxDeltaSeconds(m_maxDeltaSlider->value());
	cfg->setTimelapseMaxQueueEntries(m_maxQueueEntriesSlider->value());
	cfg->setTimelapseFramerate(m_framerateSlider->value());
	if(m_animationResultCheckBox) {
		cfg->setTimelapseLingerBeforeLoops(
			m_lingerAnimationBeforeSlider->value());
		cfg->setTimelapseLingerAfterLoops(
			m_lingerAnimationAfterSlider->value());
	}
}

bool TimelapseDialog::selectExportFormat(int format)
{
	int count = m_formatCombo->count();
	for(int i = 0; i < count; ++i) {
		if(m_formatCombo->itemData(i).toInt() == format) {
			m_formatCombo->setCurrentIndex(i);
			return true;
		}
	}
	return false;
}

bool TimelapseDialog::checkLogoLocation(int location)
{
	QAbstractButton *btn = m_logoLocationGroup->button(location);
	if(btn) {
		btn->setChecked(true);
		return true;
	} else {
		return false;
	}
}

bool TimelapseDialog::selectInterpolation(int interpolation)
{
	int count = m_interpolationCombo->count();
	for(int i = 0; i < count; ++i) {
		if(m_interpolationCombo->itemData(i).toInt() == interpolation) {
			m_interpolationCombo->setCurrentIndex(i);
			return true;
		}
	}
	return false;
}

void TimelapseDialog::updateMinutesText(int minutes)
{
	m_minutesSpinner->setOverrideText(utils::formatMinutes(minutes));
}

void TimelapseDialog::updateSecondsText(int seconds)
{
	m_secondsSpinner->setOverrideText(utils::formatSeconds(seconds));
}

int TimelapseDialog::getDurationSeconds() const
{
	return qMax(
		1, (m_minutesSpinner->value() * 60) + m_secondsSpinner->value());
}

void TimelapseDialog::setDurationSeconds(int seconds)
{
	m_minutesSpinner->setValue(seconds / 60);
	m_secondsSpinner->setValue(seconds % 60);
}

void TimelapseDialog::switchToSpeed()
{
	switchDurationSpeed(SPEED_PAGE_INDEX);
}

void TimelapseDialog::switchToDuration()
{
	switchDurationSpeed(DURATION_PAGE_INDEX);
}

void TimelapseDialog::switchDurationSpeed(int page)
{
	int effectivePage = qBound(
		0, page,
		qMin(
			m_durationSpeedLabelStack->count(),
			m_durationSpeedContentStack->count()));
	m_durationSpeedLabelStack->setCurrentIndex(effectivePage);
	m_durationSpeedContentStack->setCurrentIndex(effectivePage);
}

void TimelapseDialog::updateFormat()
{
	int format = m_formatCombo->currentData().toInt();
	QVector<VideoEncoderOption> options =
		getVideoEncoderOptions(VideoFormat(format));

	QSignalBlocker blocker(m_encoderCombo);
	m_encoderCombo->clear();

	int count = options.size();
	if(count == 0) {
		m_encoderCombo->addItem(tr("Internal"));
		m_encoderCombo->setEnabled(false);
	} else {
		int automaticIndex = getAutomaticVideoEncoderOptionIndex(
			options, !m_ffmpegPath.isEmpty());
		const VideoEncoderOption &automaticOption = options[automaticIndex];
		m_encoderCombo->addItem(
			tr("Automatic (%1)").arg(automaticOption.title),
			QVariant(automaticOption.key));

		QString preferredKey =
			m_preferredEncoders.value(QString::number(format)).toString();
		int preferredIndex = 0;
		for(int i = 0; i < count; ++i) {
			const VideoEncoderOption &option = options[i];
			m_encoderCombo->addItem(option.title, QVariant(option.key));
			if(option.key == preferredKey) {
				preferredIndex = i + 1;
			}
		}

		m_encoderCombo->setCurrentIndex(preferredIndex);
		m_encoderCombo->setEnabled(true);
	}

	updateFfmpeg();
}

void TimelapseDialog::updateEncoder()
{
	if(m_encoderCombo->count() != 0) {
		QString key = QString::number(m_formatCombo->currentData().toInt());
		// The first item is the "Automatic" entry.
		if(m_encoderCombo->currentIndex() == 0) {
			m_preferredEncoders.remove(key);
		} else {
			QString preferredKey = m_encoderCombo->currentData().toString();
			m_preferredEncoders.insert(key, preferredKey);
		}
	}
	updateFfmpeg();
}

void TimelapseDialog::updateFfmpeg()
{
	if(m_ffmpegFormatNote) {
		m_ffmpegFormatNote->setVisible(
			m_ffmpegPath.isEmpty() && isAllEncodersFfmpeg());
	}

	if(m_ffmpegEncoderNote) {
		m_ffmpegEncoderNote->setVisible(
			m_ffmpegPath.isEmpty() && isCurrentEncoderFfmpeg());
	}

	if(m_ffmpegButton) {
		m_ffmpegButton->setVisible(isAnyEncoderFfmpeg());
		if(m_ffmpegPath.isEmpty()) {
			m_ffmpegButton->setText(tr("Set up FFmpeg"));
		} else {
			m_ffmpegButton->setText(tr("FFmpeg settings"));
		}
	}
}

bool TimelapseDialog::isAllEncodersFfmpeg() const
{
	int count = m_encoderCombo->count();
	if(count == 0) {
		return false;
	} else {
		for(int i = 0; i < count; ++i) {
			if(!m_encoderCombo->itemData(i).toString().startsWith(
				   QStringLiteral("ffmpeg:"))) {
				return false;
			}
		}
		return true;
	}
}

bool TimelapseDialog::isAnyEncoderFfmpeg() const
{
	int count = m_encoderCombo->count();
	for(int i = 0; i < count; ++i) {
		if(m_encoderCombo->itemData(i).toString().startsWith(
			   QStringLiteral("ffmpeg:"))) {
			return true;
		}
	}
	return false;
}

bool TimelapseDialog::isCurrentEncoderFfmpeg() const
{
	return currentEncoderKey().startsWith(QStringLiteral("ffmpeg:"));
}

QString TimelapseDialog::currentEncoderKey() const
{
	if(m_encoderCombo->count() == 0) {
		return QString();
	} else {
		return m_encoderCombo->currentData().toString();
	}
}

void TimelapseDialog::updateWidth(int value)
{
	if(m_aspectRatio > 0.0) {
		QSignalBlocker blocker(m_heightSpinner);
		m_heightSpinner->setValue(qRound(qreal(value) / m_aspectRatio));
	}
	updatePreviewSize();
	updateLogoRect();
	updateDimensionsNote();
}

void TimelapseDialog::updateHeight(int value)
{
	if(m_aspectRatio > 0.0) {
		QSignalBlocker blocker(m_widthSpinner);
		m_widthSpinner->setValue(qRound(qreal(value) * m_aspectRatio));
	}
	updatePreviewSize();
	updateLogoRect();
	updateDimensionsNote();
}

void TimelapseDialog::updateAspectRatio(bool checked)
{
	if(checked) {
		int width = m_widthSpinner->value();
		int height = m_heightSpinner->value();
		if(width > 0 && height > 0) {
			m_aspectRatio = qreal(width) / qreal(height);
		} else {
			m_aspectRatio = 0.0;
		}
	} else {
		m_aspectRatio = 0.0;
	}
}

void TimelapseDialog::updateLogoRect()
{
	m_timelapsePreview->setLogoRect(getLogoRect());
}

void TimelapseDialog::updateLogoOpacity(int opacity)
{
	m_timelapsePreview->setLogoOpacity(double(opacity) / 100.0);
}

void TimelapseDialog::updateLogoOffsetsFromPreview(const QRect &r)
{
	QRect outputRect = QRect(QPoint(0, 0), getOutputSize());
	if(!outputRect.isEmpty()) {
		int leftDistance = qMax(0, r.left() - outputRect.left());
		int rightDistance = qMax(0, outputRect.right() - r.right());
		int topDistance = qMax(0, r.top() - outputRect.top());
		int bottomDistance = qMax(0, outputRect.bottom() - r.bottom());

		LogoLocation location;
		if(leftDistance <= rightDistance) {
			if(topDistance <= bottomDistance) {
				location = LogoLocation::TopLeft;
			} else {
				location = LogoLocation::BottomLeft;
			}
		} else {
			if(topDistance <= bottomDistance) {
				location = LogoLocation::TopRight;
			} else {
				location = LogoLocation::BottomRight;
			}
		}

		QAbstractButton *button = m_logoLocationGroup->button(int(location));
		if(button) {
			button->setChecked(true);
		}

		QSignalBlocker offsetXBlocker(m_logoOffsetXSlider);
		m_logoOffsetXSlider->setValue(
			qMin(leftDistance, rightDistance) / qreal(outputRect.width()) *
			100.0);

		QSignalBlocker offsetYBlocker(m_logoOffsetYSlider);
		m_logoOffsetYSlider->setValue(
			qMin(topDistance, bottomDistance) / qreal(outputRect.height()) *
			100.0);
	}
	updateLogoRect();
}

void TimelapseDialog::updatePreviewSize()
{
	m_timelapsePreview->setOutputSize(getOutputSize());
}

void TimelapseDialog::updatePreviewCrop()
{
	m_timelapsePreview->setCropRect(
		m_cropCheckBox->isChecked() ? m_crop : QRect());
}

void TimelapseDialog::updatePreviewCanvas()
{
	m_timelapsePreview->setCanvas(
		m_canvasState, &m_vmf, getOverrideBackgroundColor());
}

void TimelapseDialog::updateDimensionsNote()
{
	m_dimensionsNote->setVisible(
		m_widthSpinner->value() > 1920 || m_heightSpinner->value() > 1920);
}

void TimelapseDialog::toggleAdvanced()
{
	updateAdvanced(!m_advancedWidget->isEnabled());
}

void TimelapseDialog::updateAdvanced(bool enabled)
{
	QSignalBlocker blocker(m_advancedButton);

	QString iconName;
	if(enabled) {
		iconName = QStringLiteral("arrow-down");
	} else if(isRightToLeft()) {
		iconName = QStringLiteral("arrow-left");
	} else {
		iconName = QStringLiteral("arrow-right");
	}

	m_advancedButton->setIcon(QIcon::fromTheme(iconName));
	m_advancedWidget->setEnabled(enabled);
	m_advancedWidget->setVisible(enabled);
}

void TimelapseDialog::updateFramerateNote()
{
	m_framerateNote->setContentsVisible(m_framerateSlider->value() > 30);
}

void TimelapseDialog::bindAnimationLoopSlider(KisSliderSpinBox *slider)
{
	connect(
		slider, QOverload<int>::of(&KisSliderSpinBox::valueChanged), this,
		[this, slider](int value) {
			updateAnimationLoopText(slider, value);
		});
	updateAnimationLoopText(slider, slider->value());
}

void TimelapseDialog::updateAnimationLoopText(
	KisSliderSpinBox *slider, int value)
{
	utils::encapsulateSpinBoxPrefixSuffix(
		slider, tr("%1 loop(s)", nullptr, value));
}

QSize TimelapseDialog::getOutputSize() const
{
	return QSize(m_widthSpinner->value(), m_heightSpinner->value());
}

QRect TimelapseDialog::getLogoRect()
{
	int location = m_logoLocationGroup->checkedId();
	if(location != int(LogoLocation::None)) {
		const QImage &img = getLogoImage();
		QSize outputSize = getOutputSize();
		QSize logoSize = img.size().scaled(
			(QSizeF(outputSize) * m_logoScaleSlider->value()).toSize(),
			Qt::KeepAspectRatio);

		if(!logoSize.isEmpty()) {
			QRect outputRect(QPoint(0, 0), outputSize);
			QRect logoRect(QPoint(0, 0), logoSize);
			qreal logoOffsetRatioX = m_logoOffsetXSlider->value() / 100.0;
			qreal logoOffsetRatioY = m_logoOffsetYSlider->value() / 100.0;
			int offsetX = qRound(outputSize.width() * logoOffsetRatioX);
			int offsetY = qRound(outputSize.height() * logoOffsetRatioY);

			switch(location) {
			case int(LogoLocation::TopLeft):
				logoRect.moveTopLeft(QPoint(offsetX, offsetY));
				break;
			case int(LogoLocation::TopRight):
				logoRect.moveTopRight(
					QPoint(outputRect.right() - offsetX, offsetY));
				break;
			case int(LogoLocation::BottomLeft):
				logoRect.moveBottomLeft(
					QPoint(offsetX, outputRect.bottom() - offsetY));
				break;
			default:
				logoRect.moveBottomRight(QPoint(
					outputRect.right() - offsetX,
					outputRect.bottom() - offsetY));
				break;
			}

			return logoRect;
		}
	}
	return QRect();
}

const QImage &TimelapseDialog::getLogoImage()
{
	if(m_logoImage.isNull() || m_logoImage.size().isEmpty()) {
		QString logoName = QStringLiteral("logo1.png");
		QString logoPath = utils::paths::locateDataFile(logoName);
		if(logoPath.isEmpty()) {
			qWarning("Logo data file '%s' not found", qUtf8Printable(logoName));
		} else if(!m_logoImage.load(logoPath)) {
			qWarning("Failed to load logo from '%s'", qUtf8Printable(logoPath));
		}

		if(m_logoImage.isNull() || m_logoImage.size().isEmpty()) {
			m_logoImage = QImage(392, 110, QImage::Format_ARGB32_Premultiplied);
			m_logoImage.fill(Qt::red);
		}

		m_timelapsePreview->setLogoImage(m_logoImage);
	}
	return m_logoImage;
}

QColor TimelapseDialog::getOverrideBackgroundColor() const
{
	QColor color = m_backgroundPreview->color();
	if(color.isValid() && color.alpha() != 0) {
		return color;
	} else {
		return QColor();
	}
}

void TimelapseDialog::showFfmpegSettings()
{
#ifdef DRAWPILE_FFMPEG_DIALOG
	QString objectName = QStringLiteral("ffmpegdialog");
	FfmpegDialog *dlg =
		findChild<FfmpegDialog *>(objectName, Qt::FindDirectChildrenOnly);
	if(dlg) {
		dlg->activateWindow();
		dlg->raise();
	} else {
		dlg = new FfmpegDialog(this);
		dlg->setAttribute(Qt::WA_DeleteOnClose);
		dlg->setObjectName(objectName);
		connect(
			dlg, &FfmpegDialog::ffmpegPathAccepted, this,
			&TimelapseDialog::setFfmpegPath);
		dlg->show();
	}
#else
	utils::showFfmpegUnsupportedError(this);
#endif
}

void TimelapseDialog::setFfmpegPath(const QString &ffmpegPath)
{
	if(ffmpegPath != m_ffmpegPath) {
		m_ffmpegPath = ffmpegPath;
		updateFormat();
		updateFfmpegFormatIcons();
	}
}

void TimelapseDialog::updateFfmpegFormatIcons()
{
	QIcon icon;
	if(m_ffmpegPath.isEmpty()) {
		icon = QIcon::fromTheme(QStringLiteral("dialog-warning"));
	}

	int count = m_formatCombo->count();
	for(int i = 0; i < count; ++i) {
		int format = m_formatCombo->itemData(i).toInt();
		if(!isVideoFormatSupportedNonFfmpeg(VideoFormat(format))) {
			m_formatCombo->setItemIcon(i, icon);
		}
	}
}

void TimelapseDialog::pickBackgroundColor()
{
	QColor currentColor;
	QColor previewColor = m_backgroundPreview->color();
	if(!previewColor.isValid() || previewColor.alpha() == 0) {
		currentColor = m_canvasState.backgroundTile().singleColor(QColor());
	}
	pickColor(
		QStringLiteral("backgroundcolordialog"), tr("Choose Background Color"),
		m_backgroundPreview, Qt::transparent, currentColor);
}

void TimelapseDialog::pickBackdropColor()
{
	pickColor(
		QStringLiteral("backdropcolordialog"), tr("Choose Backdrop Color"),
		m_backdropPreview, config::Config::defaultTimelapseBackdropColor());
}

void TimelapseDialog::pickFlashColor()
{
	pickColor(
		QStringLiteral("flashcolordialog"), tr("Choose Flash Color"),
		m_flashPreview, config::Config::defaultTimelapseFlashColor());
}

void TimelapseDialog::pickColor(
	const QString &objectName, const QString &title,
	color_widgets::ColorPreview *preview, const QColor &resetColor,
	const QColor &currentColor)
{
	color_widgets::ColorDialog *dlg = findChild<color_widgets::ColorDialog *>(
		objectName, Qt::FindDirectChildrenOnly);
	if(dlg) {
		dlg->activateWindow();
		dlg->raise();
	} else {
		dlg = dialogs::newDeleteOnCloseColorDialog(
			currentColor.isValid() ? currentColor : preview->color(), this);
		dlg->setObjectName(objectName);
		dlg->setWindowTitle(title);
		utils::makeModal(dlg);
		dialogs::setColorDialogResetColor(dlg, resetColor);
		connect(
			dlg, &color_widgets::ColorDialog::colorSelected, preview,
			&color_widgets::ColorPreview::setColor);
		dlg->show();
	}
}

void TimelapseDialog::confirmReset()
{
	QMessageBox *box = utils::showQuestion(
		this, tr("Reset"),
		tr("Are you sure you want to reset all timelapse settings to their "
		   "default values?"));
	connect(
		box, &QMessageBox::accepted, this,
		&TimelapseDialog::resetToDefaultSettings);
}

QString TimelapseDialog::choosePath(int format)
{
	switch(VideoFormat(format)) {
	case VideoFormat::Mp4Vp9:
	case VideoFormat::Mp4H264:
	case VideoFormat::Mp4Av1:
		return FileWrangler(this).getSaveAnimationMp4Path();
	case VideoFormat::WebmVp8:
		return FileWrangler(this).getSaveAnimationWebmPath();
	case VideoFormat::Frames:
	case VideoFormat::Zip:
	case VideoFormat::Webp:
	case VideoFormat::Gif:
	case VideoFormat::Apng:
	case VideoFormat::SpriteSheet:
		break;
	}
	qWarning("choosePath: unhandled format %d", format);
	return QString();
}

void TimelapseDialog::showSettingsPage()
{
	utils::ScopedUpdateDisabler disabler(this);
	m_buttons->clear();
	m_progressPage->hide();
	m_finishPage->hide();
	m_settingsPage->show();

	QPushButton *okButton = m_buttons->addButton(QDialogButtonBox::Ok);
	connect(okButton, &QPushButton::clicked, this, &TimelapseDialog::accept);

	QPushButton *cancelButton = m_buttons->addButton(QDialogButtonBox::Cancel);
	connect(
		cancelButton, &QPushButton::clicked, this, &TimelapseDialog::reject);

	QPushButton *resetButton = m_buttons->addButton(QDialogButtonBox::Reset);
	connect(
		resetButton, &QPushButton::clicked, this,
		&TimelapseDialog::confirmReset);

	updateExportButton();
}

void TimelapseDialog::showProgressPage()
{
	utils::ScopedUpdateDisabler disabler(this);
	m_buttons->clear();
	m_settingsPage->hide();
	m_finishPage->hide();
	m_progressPage->show();

	QPushButton *cancelButton = m_buttons->addButton(QDialogButtonBox::Cancel);
	connect(
		cancelButton, &QPushButton::clicked, this, &TimelapseDialog::reject);
}

void TimelapseDialog::showFinishPage()
{
	utils::ScopedUpdateDisabler disabler(this);
	m_buttons->clear();
	m_settingsPage->hide();
	m_progressPage->hide();
	m_finishPage->show();

	QPushButton *closeButton = m_buttons->addButton(QDialogButtonBox::Close);
	connect(closeButton, &QPushButton::clicked, this, &TimelapseDialog::reject);

	QPushButton *retryButton = m_buttons->addButton(QDialogButtonBox::Retry);
	retryButton->setText(tr("Back"));
	connect(
		retryButton, &QPushButton::clicked, this,
		&TimelapseDialog::showSettingsPage);
}

void TimelapseDialog::updateExportButton()
{
	QPushButton *okButton = m_buttons->button(QDialogButtonBox::Ok);
	if(okButton) {
		bool saveInProgress = m_tempPath.isEmpty();
		okButton->setText(saveInProgress ? tr("Saving…") : tr("Export"));
		okButton->setDisabled(saveInProgress);
	}
}

void TimelapseDialog::updateProgressLabel(const QString &message)
{
	if(!m_cancelling) {
		m_progressLabel->setText(message);
	}
}

void TimelapseDialog::updateTimingLabel(double totalSeconds)
{
	if(!m_cancelling) {
		m_timingLabel->setText(
			//: %1 is a time, something like "1 minute, 30 seconds"
			tr("Video duration: %1")
				.arg(utils::formatTime(qRound64(totalSeconds))));
	}
}

void TimelapseDialog::setProgress(int percent)
{
	if(m_progressBar->maximum() == 0) {
		m_progressBar->setRange(0, 100);
		m_progressBar->resetFormat();
	}
	m_progressBar->setValue(percent);
}

void TimelapseDialog::handleSaveComplete(qint64 msecs)
{
	if(m_saver) {
		m_timelapsePreview->setAcceptRender(false);
		m_saver->deleteLater();
		m_saver = nullptr;
		m_finishLabel->setText(
			//: %1 is a time, like "1 minute, 20 seconds".
			tr("Timelapse exported in %1.")
				.arg(utils::formatTime(qRound(qreal(msecs) / 1000.0))));
		showFinishPage();
	}
}

void TimelapseDialog::handleSaveCancelled()
{
	if(m_saver) {
		m_timelapsePreview->setAcceptRender(false);
		m_saver->deleteLater();
		m_saver = nullptr;
		showSettingsPage();
	}
}

void TimelapseDialog::handleSaveFailed(const QString &errorMessage)
{

	if(m_saver) {
		m_timelapsePreview->setAcceptRender(false);
		m_saver->deleteLater();
		m_saver = nullptr;
		utils::showWarning(
			this, tr("Export Error"), tr("Failed to export timelapse."),
			errorMessage);
		showSettingsPage();
	}
}

}
