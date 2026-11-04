// SPDX-License-Identifier: GPL-3.0-or-later
#include "desktop/toolwidgets/transformsettings.h"
#include "desktop/main.h"
#include "desktop/utils/blendmodes.h"
#include "desktop/utils/widgetutils.h"
#include "desktop/view/canvaswrapper.h"
#include "desktop/widgets/groupedtoolbutton.h"
#include "desktop/widgets/kis_slider_spin_box.h"
#include "libclient/canvas/canvasmodel.h"
#include "libclient/canvas/transformmodel.h"
#include "libclient/config/config.h"
#include "libclient/tools/toolcontroller.h"
#include "libclient/tools/toolproperties.h"
#include "libclient/tools/transform.h"
#include "libclient/utils/icons.h"
#include "libclient/utils/strings.h"
#include <QAction>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpacerItem>
#include <QStandardItemModel>
#include <QStyle>
#include <QTabWidget>
#include <QWidget>

namespace tools {

namespace props {
static const ToolProperties::Value<bool> accuratepreview{
	QStringLiteral("accuratepreview"), true},
	pivotshown{QStringLiteral("pivotshown"), true},
	keepaspect{QStringLiteral("keepaspect"), true};
}

TransformSettings::TransformSettings(ToolController *ctrl, QObject *parent)
	: ToolSettings(ctrl, parent)
{
	connect(
		ctrl, &ToolController::modelChanged, this,
		&TransformSettings::setModel);
	connect(
		ctrl, &ToolController::transformToolStateChanged, this,
		&TransformSettings::updateHandles);
	connect(
		this, &TransformSettings::blendModeChanged, this,
		&TransformSettings::pushSettings);
}

void TransformSettings::setActions(
	QAction *mirror, QAction *flip, QAction *rotatecw, QAction *rotateccw,
	QAction *shrinktoview, QAction *stamp)
{
	m_mirrorButton->setDefaultAction(mirror);
	m_flipButton->setDefaultAction(flip);
	m_rotateCwButton->setDefaultAction(rotatecw);
	m_rotateCcwButton->setDefaultAction(rotateccw);
	m_shrinkToViewButton->setDefaultAction(shrinktoview);
	connect(mirror, &QAction::triggered, this, &TransformSettings::mirror);
	connect(flip, &QAction::triggered, this, &TransformSettings::flip);
	connect(rotatecw, &QAction::triggered, this, &TransformSettings::rotateCw);
	connect(
		rotateccw, &QAction::triggered, this, &TransformSettings::rotateCcw);
	connect(
		shrinktoview, &QAction::triggered, this,
		&TransformSettings::shrinkToView);

	m_headerMenu->addSeparator();
	m_headerMenu->addAction(stamp);
}

void TransformSettings::setCompatibilityMode(bool compatibilityMode)
{
	m_blendModeManager->setCompatibilityMode(compatibilityMode);
}

ToolProperties TransformSettings::saveToolSettings()
{
	ToolProperties cfg(toolType());
	cfg.setValue(props::accuratepreview, m_previewGroup->checkedId() != 0);
	cfg.setValue(props::pivotshown, m_showPivotAction->isChecked());
	cfg.setValue(props::keepaspect, m_keepAspectBox->isChecked());
	return cfg;
}

void TransformSettings::restoreToolSettings(const ToolProperties &cfg)
{
	utils::setButtonCheckedSignalsBlocked(
		m_previewGroup->button(cfg.value(props::accuratepreview) ? 1 : 0),
		true);
	m_showPivotAction->setChecked(cfg.value(props::pivotshown));
	m_keepAspectBox->setChecked(cfg.value(props::keepaspect));
}

void TransformSettings::pushSettings()
{
	controller()->setTransformParams({
		qreal(m_binaryThresholdSlider->value()) / 100.0,
		qreal(m_cleanEdgeLineWidthSlider->value()),
		m_interpolationCombo->currentData().toInt(),
		m_previewGroup->checkedId() != 0,
	});

	TransformTool *tt = tool();
	if(tt->mode() != tools::TransformTool::Mode::Move) {
		tt->setMode(tools::TransformTool::Mode(m_handlesGroup->checkedId()));
	}
	tt->setPivotShown(m_showPivotAction->isChecked());
}

void TransformSettings::toggleEraserMode()
{
	if(m_blendModeCombo->isEnabled()) {
		m_blendModeManager->toggleEraserMode();
	}
}

void TransformSettings::toggleAlphaPreserve()
{
	if(m_blendModeCombo->isEnabled()) {
		m_blendModeManager->toggleAlphaPreserve();
	}
}

void TransformSettings::toggleBlendMode(int blendMode)
{
	if(m_blendModeCombo->isEnabled()) {
		m_blendModeManager->toggleBlendMode(blendMode);
	}
}

void TransformSettings::quickAdjust2(qreal adjustment, bool wheel)
{
	quickAdjustOn(m_opacitySlider, adjustment, wheel, m_quickAdjust2);
}

void TransformSettings::stepAdjust2(bool increase)
{
	if(m_opacitySlider->isEnabled()) {
		m_opacitySlider->setValue(
			m_opacitySlider->value() + (increase ? 1 : -1));
	}
}

QWidget *TransformSettings::createUiWidget(QWidget *parent)
{
	m_headerWidget = new QWidget(parent);
	QHBoxLayout *headerLayout = new QHBoxLayout(m_headerWidget);
	headerLayout->setContentsMargins(0, 0, 0, 0);
	headerLayout->setSpacing(0);

	widgets::GroupedToolButton *headerMenuButton =
		new widgets::GroupedToolButton(widgets::GroupedToolButton::NotGrouped);
	headerLayout->addWidget(headerMenuButton);
	headerMenuButton->setIcon(
		QIcon::fromTheme(QStringLiteral("application-menu")));
	headerMenuButton->setPopupMode(QToolButton::InstantPopup);

	m_headerMenu = new QMenu(headerMenuButton);
	headerMenuButton->setMenu(m_headerMenu);

	m_showPivotAction = m_headerMenu->addAction(tr("Show pivot"));
	m_showPivotAction->setToolTip(
		tr("Display the pivot point when transforming"));
	m_showPivotAction->setStatusTip(m_showPivotAction->toolTip());
	m_showPivotAction->setCheckable(true);
	connect(
		m_showPivotAction, &QAction::triggered, this,
		&TransformSettings::pushSettings);

	m_resetPivotAction = m_headerMenu->addAction(tr("Reset pivot to center"));
	m_resetPivotAction->setToolTip(tr("Return the pivot point to the center"));
	m_resetPivotAction->setStatusTip(m_resetPivotAction->toolTip());
	connect(
		m_resetPivotAction, &QAction::triggered, this,
		&TransformSettings::resetPivot);

	headerLayout->addStretch(1);

	m_mirrorButton =
		new widgets::GroupedToolButton(widgets::GroupedToolButton::GroupLeft);
	headerLayout->addWidget(m_mirrorButton, 2);

	m_flipButton =
		new widgets::GroupedToolButton(widgets::GroupedToolButton::GroupCenter);
	headerLayout->addWidget(m_flipButton, 2);

	m_rotateCwButton =
		new widgets::GroupedToolButton(widgets::GroupedToolButton::GroupCenter);
	headerLayout->addWidget(m_rotateCwButton, 2);

	m_rotateCcwButton =
		new widgets::GroupedToolButton(widgets::GroupedToolButton::GroupCenter);
	headerLayout->addWidget(m_rotateCcwButton, 2);

	m_shrinkToViewButton =
		new widgets::GroupedToolButton(widgets::GroupedToolButton::GroupRight);
	headerLayout->addWidget(m_shrinkToViewButton, 2);

	headerLayout->addStretch(1);

	QWidget *widget = new QWidget(parent);
	QVBoxLayout *widgetLayout = new QVBoxLayout(widget);
	widgetLayout->setContentsMargins(3, 3, 3, 3);
	widgetLayout->setSpacing(3);

	m_tabs = new QTabWidget;
	m_tabs->setDocumentMode(true);
	widgetLayout->addWidget(m_tabs);

	m_settingsPage = new QWidget;
	m_settingsPage->setContentsMargins(0, 0, 0, 0);
	m_tabs->addTab(m_settingsPage, tr("Settings"));

	QFormLayout *form = new QFormLayout(m_settingsPage);
	form->setContentsMargins(0, 8, 0, 0);
	form->setSpacing(3);

	m_fastButton =
		new widgets::GroupedToolButton(widgets::GroupedToolButton::GroupLeft);
	m_fastButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
	m_fastButton->setText(tr("Fast"));
	m_fastButton->setStatusTip(
		tr("Quick preview not taking into account "
		   "layering, opacity or anything else"));
	m_fastButton->setToolTip(m_fastButton->statusTip());
	m_fastButton->setCheckable(true);

	m_accurateButton =
		new widgets::GroupedToolButton(widgets::GroupedToolButton::GroupRight);
	m_accurateButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
	m_accurateButton->setText(tr("Accurate"));
	m_accurateButton->setStatusTip(
		tr("Preview the transform exactly how will look when applied"));
	m_accurateButton->setToolTip(m_accurateButton->statusTip());
	m_accurateButton->setCheckable(true);
	m_accurateButton->setChecked(true);

	m_pseudoFastButton =
		new widgets::GroupedToolButton(widgets::GroupedToolButton::NotGrouped);
	m_pseudoFastButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
	m_pseudoFastButton->setText(m_fastButton->text());
	m_pseudoFastButton->setStatusTip(
		tr("Too many layers selected for accurate preview, only fast preview "
		   "is available."));
	m_pseudoFastButton->setToolTip(m_pseudoFastButton->statusTip());
	m_pseudoFastButton->setCheckable(true);
	m_pseudoFastButton->setChecked(true);
	m_pseudoFastButton->setEnabled(false);
	m_pseudoFastButton->hide();

	QHBoxLayout *previewLayout = new QHBoxLayout;
	previewLayout->setContentsMargins(0, 0, 0, 0);
	previewLayout->setSpacing(0);
	previewLayout->addWidget(m_fastButton);
	previewLayout->addWidget(m_accurateButton);
	previewLayout->addWidget(m_pseudoFastButton);
	QLabel *previewLabel = new QLabel(tr("Preview:"));
	form->addRow(previewLabel, previewLayout);

	m_previewGroup = new QButtonGroup(this);
	m_previewGroup->addButton(m_fastButton, 0);
	m_previewGroup->addButton(m_accurateButton, 1);
	connect(
		m_previewGroup,
		QOverload<QAbstractButton *>::of(&QButtonGroup::buttonClicked), this,
		&TransformSettings::pushSettings);

	m_showHandlesButton =
		new widgets::GroupedToolButton(widgets::GroupedToolButton::NotGrouped);
	m_showHandlesButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
	m_showHandlesButton->setText(tr("Show"));
	m_showHandlesButton->setStatusTip(
		tr("Show transform handles instead of just moving"));
	m_showHandlesButton->setToolTip(m_showHandlesButton->statusTip());
	m_showHandlesButton->hide();
	connect(
		m_showHandlesButton, &widgets::GroupedToolButton::clicked, this,
		&TransformSettings::showHandles);

	m_scaleButton =
		new widgets::GroupedToolButton(widgets::GroupedToolButton::GroupLeft);
	m_scaleButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
	m_scaleButton->setText(tr("Scale"));
	m_scaleButton->setStatusTip(
		tr("Shows scaling handles on corners and edges"));
	m_scaleButton->setToolTip(m_scaleButton->statusTip());
	m_scaleButton->setCheckable(true);
	m_scaleButton->setChecked(true);

	m_distortButton =
		new widgets::GroupedToolButton(widgets::GroupedToolButton::GroupRight);
	m_distortButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
	m_distortButton->setText(tr("Distort"));
	m_distortButton->setStatusTip(
		tr("Shows distortion handles on corners and edges"));
	m_distortButton->setToolTip(m_distortButton->statusTip());
	m_distortButton->setCheckable(true);

	QHBoxLayout *handlesLayout = new QHBoxLayout;
	handlesLayout->setContentsMargins(0, 0, 0, 0);
	handlesLayout->setSpacing(0);
	handlesLayout->addWidget(m_showHandlesButton);
	handlesLayout->addWidget(m_scaleButton);
	handlesLayout->addWidget(m_distortButton);
	//: Refers to the handles on the corners and edges of a transform. Which are
	//: either arrows to scale the transformation or squares to distort it.
	form->addRow(tr("Handles:"), handlesLayout);

	m_handlesGroup = new QButtonGroup(this);
	m_handlesGroup->addButton(
		m_scaleButton, int(tools::TransformTool::Mode::Scale));
	m_handlesGroup->addButton(
		m_distortButton, int(tools::TransformTool::Mode::Distort));
	connect(
		m_handlesGroup,
		QOverload<QAbstractButton *>::of(&QButtonGroup::buttonClicked), this,
		&TransformSettings::pushSettings);

	QHBoxLayout *modeLayout = new QHBoxLayout;
	modeLayout->setContentsMargins(0, 0, 0, 0);
	modeLayout->setSpacing(0);
	form->addRow(tr("Mode:"), modeLayout);
	m_alphaPreserveButton =
		new widgets::GroupedToolButton(widgets::GroupedToolButton::NotGrouped);
	QIcon alphaLockedUnlockedIcon;
	alphaLockedUnlockedIcon.addFile(
		QStringLiteral("theme:drawpile_alpha_unlocked.svg"), QSize(),
		QIcon::Normal, QIcon::Off);
	alphaLockedUnlockedIcon.addFile(
		QStringLiteral("theme:drawpile_alpha_locked.svg"), QSize(),
		QIcon::Normal, QIcon::On);
	m_alphaPreserveButton->setIcon(alphaLockedUnlockedIcon);
	m_alphaPreserveButton->setToolTip(
		QCoreApplication::translate("BrushDock", "Preserve alpha"));
	m_alphaPreserveButton->setStatusTip(m_alphaPreserveButton->toolTip());
	m_alphaPreserveButton->setCheckable(true);
	modeLayout->addWidget(m_alphaPreserveButton);

	m_blendModeCombo = new QComboBox;
	QSizePolicy blendModeSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
	blendModeSizePolicy.setHorizontalStretch(1);
	blendModeSizePolicy.setVerticalStretch(0);
	blendModeSizePolicy.setHeightForWidth(
		m_blendModeCombo->sizePolicy().hasHeightForWidth());
	m_blendModeCombo->setSizePolicy(blendModeSizePolicy);
	m_blendModeCombo->setMinimumSize(QSize(24, 0));
	modeLayout->addWidget(m_blendModeCombo);

	QSpacerItem *modeSpacer = new QSpacerItem(
		6, 0, QSizePolicy::Policy::Maximum, QSizePolicy::Policy::Minimum);
	modeLayout->addSpacerItem(modeSpacer);

	m_constrainButton =
		new widgets::GroupedToolButton(widgets::GroupedToolButton::GroupLeft);
	m_constrainButton->setToolButtonStyle(Qt::ToolButtonIconOnly);
	m_constrainButton->setIcon(QIcon::fromTheme("zoom-original"));
	m_constrainButton->setToolTip(tr("Constrain"));
	m_constrainButton->setStatusTip(m_constrainButton->toolTip());
	m_constrainButton->setCheckable(true);
	modeLayout->addWidget(m_constrainButton);
	connect(
		m_constrainButton, &widgets::GroupedToolButton::clicked, this,
		&TransformSettings::updateConstrain);

	m_centerButton =
		new widgets::GroupedToolButton(widgets::GroupedToolButton::GroupRight);
	m_centerButton->setToolButtonStyle(Qt::ToolButtonIconOnly);
	m_centerButton->setIcon(QIcon::fromTheme("drawpile_center"));
	m_centerButton->setToolTip(tr("Center"));
	m_centerButton->setStatusTip(m_centerButton->toolTip());
	m_centerButton->setCheckable(true);
	modeLayout->addWidget(m_centerButton);
	connect(
		m_centerButton, &widgets::GroupedToolButton::clicked, this,
		&TransformSettings::updateCenter);

	m_interpolationCombo = new QComboBox;
	m_interpolationCombo->addItem(
		//: The name of an image scaling algorithm, nearest-neighbor.
		tr("Nearest"), int(DP_MSG_TRANSFORM_REGION_MODE_NEAREST));
	m_interpolationCombo->addItem(
		//: The name of an image scaling algorithm, bilinear scaling.
		tr("Binary"), int(DP_MSG_TRANSFORM_REGION_MODE_BINARY));
	m_interpolationCombo->addItem(
		//: The name of an image scaling algorithm, for pixel art artwork.
		//: CleanEdge is a name, consider leaving that in English.
		tr("CleanEdge Pixel Art"),
		int(DP_MSG_TRANSFORM_REGION_MODE_CLEAN_EDGE));
	m_interpolationCombo->addItem(
		tr("Bilinear"), int(DP_MSG_TRANSFORM_REGION_MODE_BILINEAR));
	m_interpolationCombo->setCurrentIndex(m_interpolationCombo->count() - 1);
	//: Refers to the transform interpolation, but "interpolation" is
	//: uncomfortably long in English, it causes a lot of blank space and the
	//: tool settings to get wider. Try to take that into account if possible.
	form->addRow(tr("Sampling:"), m_interpolationCombo);
	connect(
		m_interpolationCombo,
		QOverload<int>::of(&QComboBox::currentIndexChanged), this,
		&TransformSettings::pushSettings);
	connect(
		m_interpolationCombo,
		QOverload<int>::of(&QComboBox::currentIndexChanged), this,
		&TransformSettings::updateInterpolationSettings);

	m_binaryThresholdSlider = new KisSliderSpinBox;
	m_binaryThresholdSlider->setRange(0, 100);
	m_binaryThresholdSlider->setValue(33);
	m_binaryThresholdSlider->setPrefix(tr("Threshold: "));
	m_binaryThresholdSlider->setSuffix(strings::percent());
	m_binaryThresholdSlider->hide();
	form->addRow(m_binaryThresholdSlider);
	connect(
		m_binaryThresholdSlider,
		QOverload<int>::of(&KisSliderSpinBox::valueChanged), this,
		&TransformSettings::pushSettings);

	m_cleanEdgeLineWidthSlider = new KisDoubleSliderSpinBox;
	m_cleanEdgeLineWidthSlider->setRange(0.0, 2.0, 2);
	m_cleanEdgeLineWidthSlider->setValue(1.0);
	m_cleanEdgeLineWidthSlider->setPrefix(tr("Line width: "));
	m_cleanEdgeLineWidthSlider->setSuffix(strings::px());
	m_cleanEdgeLineWidthSlider->hide();
	form->addRow(m_cleanEdgeLineWidthSlider);
	connect(
		m_cleanEdgeLineWidthSlider,
		QOverload<double>::of(&KisDoubleSliderSpinBox::valueChanged), this,
		&TransformSettings::pushSettings);

	m_opacitySlider = new KisSliderSpinBox;
	m_opacitySlider->setRange(1, 100);
	m_opacitySlider->setPrefix(tr("Opacity: "));
	m_opacitySlider->setSuffix(strings::percent());
	m_opacitySlider->setValue(100);
	form->addRow(m_opacitySlider);
	connect(
		m_opacitySlider, QOverload<int>::of(&KisSliderSpinBox::valueChanged),
		this, &TransformSettings::updateOpacity);

	m_adjustPage = new QWidget;
	m_adjustPage->setContentsMargins(0, 0, 0, 0);
	//: This is referring to editable transform values like a field to change
	//: the position, rotation and scaling. It is NOT referring to lightness.
	m_tabs->addTab(m_adjustPage, tr("Values"));

	QFormLayout *adjustLayout = new QFormLayout(m_adjustPage);
	adjustLayout->setContentsMargins(0, 8, 0, 0);
	adjustLayout->setSpacing(3);

	m_rotationSlider = new KisSliderSpinBox;
	m_rotationSlider->setRange(-180, 180);
	m_rotationSlider->setPrefix(tr("Rotation: "));
	m_rotationSlider->setSuffix(strings::degrees());
	m_rotationSlider->setWrapping(true);
	adjustLayout->addRow(m_rotationSlider);
	connect(
		m_rotationSlider, QOverload<int>::of(&KisSliderSpinBox::valueChanged),
		this, &TransformSettings::updateRotation);

	QHBoxLayout *positionLayout = new QHBoxLayout;
	positionLayout->setContentsMargins(0, 0, 0, 0);
	positionLayout->setSpacing(3);
	adjustLayout->addRow(tr("Position:"), positionLayout);

	m_xPosSpinner = new KisSliderSpinBox;
	m_xPosSpinner->setIndeterminate(true);
	m_xPosSpinner->setRange(0, 0);
	positionLayout->addWidget(m_xPosSpinner);
	connect(
		m_xPosSpinner, QOverload<int>::of(&KisSliderSpinBox::valueChanged),
		this, &TransformSettings::updatePosX);

	m_yPosSpinner = new KisSliderSpinBox;
	m_yPosSpinner->setIndeterminate(true);
	m_yPosSpinner->setRange(0, 0);
	positionLayout->addWidget(m_yPosSpinner);
	connect(
		m_yPosSpinner, QOverload<int>::of(&KisSliderSpinBox::valueChanged),
		this, &TransformSettings::updatePosY);

	QHBoxLayout *pivotLayout = new QHBoxLayout;
	pivotLayout->setContentsMargins(0, 0, 0, 0);
	pivotLayout->setSpacing(3);
	adjustLayout->addRow(tr("Pivot:"), pivotLayout);

	m_xPivotSpinner = new KisSliderSpinBox;
	m_xPivotSpinner->setIndeterminate(true);
	m_xPivotSpinner->setRange(-9999.0, 9999.0, 1);
	m_xPivotSpinner->setSuffix(strings::percent());
	pivotLayout->addWidget(m_xPivotSpinner);
	connect(
		m_xPivotSpinner, QOverload<int>::of(&KisSliderSpinBox::valueChanged),
		this, &TransformSettings::updatePivotX);

	m_yPivotSpinner = new KisSliderSpinBox;
	m_yPivotSpinner->setIndeterminate(true);
	m_yPivotSpinner->setRange(-9999.0, 9999.0, 1);
	m_yPivotSpinner->setSuffix(strings::percent());
	pivotLayout->addWidget(m_yPivotSpinner);
	connect(
		m_yPivotSpinner, QOverload<int>::of(&KisSliderSpinBox::valueChanged),
		this, &TransformSettings::updatePivotY);

	QHBoxLayout *scaleLayout = new QHBoxLayout;
	scaleLayout->setContentsMargins(0, 0, 0, 0);
	scaleLayout->setSpacing(3);
	adjustLayout->addRow(tr("Scale:"), scaleLayout);

	m_xScaleSpinner = new KisSliderSpinBox;
	m_xScaleSpinner->setIndeterminate(true);
	m_xScaleSpinner->setRange(1, 99999);
	m_xScaleSpinner->setSuffix(strings::percent());
	scaleLayout->addWidget(m_xScaleSpinner);
	connect(
		m_xScaleSpinner, QOverload<int>::of(&KisSliderSpinBox::valueChanged),
		this, &TransformSettings::updateScaleX);

	m_yScaleSpinner = new KisSliderSpinBox;
	m_yScaleSpinner->setIndeterminate(true);
	m_yScaleSpinner->setRange(1, 99999);
	m_yScaleSpinner->setSuffix(strings::percent());
	scaleLayout->addWidget(m_yScaleSpinner);
	connect(
		m_yScaleSpinner, QOverload<int>::of(&KisSliderSpinBox::valueChanged),
		this, &TransformSettings::updateScaleY);

	m_keepAspectBox = new QCheckBox(tr("Keep aspect ratio"));
	adjustLayout->addRow(m_keepAspectBox);
	connect(
		m_keepAspectBox, &QCheckBox::clicked, this,
		&TransformSettings::updateKeepAspect);

	m_applyButton = new QPushButton(
		widget->style()->standardIcon(QStyle::SP_DialogApplyButton),
		tr("Apply"));
	m_applyButton->setStatusTip(tr("Apply the transformation"));
	m_applyButton->setToolTip(m_applyButton->statusTip());
	m_applyButton->setEnabled(false);
	connect(
		m_applyButton, &QPushButton::clicked, controller(),
		&ToolController::finishMultipartDrawing);

	m_cancelButton = new QPushButton(
		widget->style()->standardIcon(QStyle::SP_DialogCancelButton),
		tr("Cancel"));
	m_cancelButton->setStatusTip(tr("Cancel the transformation"));
	m_cancelButton->setToolTip(m_cancelButton->statusTip());
	m_cancelButton->setEnabled(false);
	connect(
		m_cancelButton, &QPushButton::clicked, controller(),
		&ToolController::cancelMultipartDrawing);

	QHBoxLayout *applyCancelLayout = new QHBoxLayout;
	applyCancelLayout->setContentsMargins(0, 0, 0, 0);
	applyCancelLayout->addWidget(m_applyButton);
	applyCancelLayout->addWidget(m_cancelButton);
	widgetLayout->addLayout(applyCancelLayout);

	widgetLayout->addStretch(1);
	m_tabs->tabBar()->setExpanding(true);

	m_blendModeManager = BlendModeManager::initFill(
		m_blendModeCombo, m_alphaPreserveButton, this);
	CFG_BIND_SET(
		dpAppConfig(), AutomaticAlphaPreserve, m_blendModeManager,
		BlendModeManager::setAutomaticAlphaPerserve);
	connect(
		m_blendModeManager, &BlendModeManager::blendModeChanged, this,
		&TransformSettings::blendModeChanged);

	connect(
		&dpApp(), &DrawpileApp::iconThemeChanged, this,
		&TransformSettings::refreshIcons);
	refreshIcons();

	return widget;
}

void TransformSettings::refreshIcons()
{
	m_alphaPreserveButton->setIcon(utils::Icons::alphaLock());
}

void TransformSettings::mirror()
{
	tool()->mirror();
}

void TransformSettings::flip()
{
	tool()->flip();
}

void TransformSettings::rotateCw()
{
	tool()->rotateCw();
}

void TransformSettings::rotateCcw()
{
	tool()->rotateCcw();
}

void TransformSettings::shrinkToView()
{
	Q_ASSERT(m_canvasView);
	if(m_canvasView) {
		tool()->shrinkToView(m_canvasView->screenRect());
	}
}

void TransformSettings::stamp()
{
	tool()->stamp();
}

void TransformSettings::setModel(canvas::CanvasModel *canvas)
{
	if(canvas) {
		canvas::TransformModel *transform = canvas->transform();
		connect(
			transform, &canvas::TransformModel::transformChanged, this,
			&TransformSettings::updateEnabled, Qt::QueuedConnection);
		connect(
			this, &TransformSettings::blendModeChanged, transform,
			&canvas::TransformModel::setBlendMode);
		connect(
			this, &TransformSettings::opacityChanged, transform,
			&canvas::TransformModel::setOpacity);
	}
	updateEnabledFrom(canvas, false);
}

void TransformSettings::updateEnabled(unsigned int arrangeFlags)
{
	updateEnabledFrom(controller()->model(), arrangeFlags);
}

void TransformSettings::updateEnabledFrom(
	canvas::CanvasModel *canvas, unsigned int arrangeFlags)
{
	if(m_applyButton) {
		canvas::TransformModel *transform =
			canvas ? canvas->transform() : nullptr;

		bool haveTransform = transform && transform->isTransformActive();
		bool canApplyTransform = haveTransform && transform->isDstQuadValid();
		m_scaleButton->setEnabled(haveTransform);
		m_distortButton->setEnabled(haveTransform);
		m_blendModeCombo->setEnabled(haveTransform);
		m_alphaPreserveButton->setEnabled(haveTransform);
		m_constrainButton->setEnabled(haveTransform);
		m_centerButton->setEnabled(haveTransform);
		m_opacitySlider->setEnabled(haveTransform);
		m_applyButton->setEnabled(canApplyTransform);
		m_cancelButton->setEnabled(haveTransform);
		m_resetPivotAction->setEnabled(
			haveTransform && !transform->dstQuad().isCenterPivot());

		bool canChangePreview =
			!haveTransform || transform->canPreviewAccurate();
		if(canChangePreview != m_accurateButton->isEnabled()) {
			// Hide the controls first to prevent the dock being forced wider.
			m_accurateButton->hide();
			m_fastButton->hide();
			m_pseudoFastButton->hide();
			m_accurateButton->setEnabled(canChangePreview);
			m_accurateButton->setVisible(canChangePreview);
			m_fastButton->setEnabled(canChangePreview);
			m_fastButton->setVisible(canChangePreview);
			m_pseudoFastButton->setVisible(!canChangePreview);
		}

		TransformQuad::ArrangeParams ap;
		if(transform) {
			ap = transform->getArrangeParams();
			QSignalBlocker blendModeManagerBlocker(m_blendModeManager);
			m_blendModeManager->selectBlendMode(transform->blendMode());
			QSignalBlocker opacitySliderBlocker(m_opacitySlider);
			setOpacity(transform->opacity());
		}

		{
			QSize canvasSize = canvas ? canvas->size() : QSize();
			QSignalBlocker xBlocker(m_xPosSpinner);
			QSignalBlocker yBlocker(m_yPosSpinner);
			if(canvasSize.isEmpty()) {
				m_xPosSpinner->setRange(0, 0);
				m_yPosSpinner->setRange(0, 0);
			} else {
				int w = qMin(99999, canvasSize.width());
				int h = qMin(99999, canvasSize.height());
				m_xPosSpinner->setRange(-w, w * 2);
				m_yPosSpinner->setRange(-h, h * 2);
			}
		}

		m_actualScaleX = ap.scaleX;
		m_actualScaleY = ap.scaleY;

		m_rotationSlider->setEnabled(ap.valid);
		m_xPosSpinner->setEnabled(ap.valid);
		m_yPosSpinner->setEnabled(ap.valid);
		m_xPivotSpinner->setEnabled(ap.valid);
		m_yPivotSpinner->setEnabled(ap.valid);
		m_xScaleSpinner->setEnabled(ap.valid);
		m_yScaleSpinner->setEnabled(ap.valid);

		if((arrangeFlags & TransformQuad::ARRANGE_ANGLE) == 0u) {
			utils::setSpinnerValueSignalsBlocked(
				m_rotationSlider, qRound(qRadiansToDegrees(ap.angleRad)));
		}

		if((arrangeFlags & TransformQuad::ARRANGE_POS_X) == 0u) {
			utils::setSpinnerValueSignalsBlocked(
				m_xPosSpinner, qRound(ap.posX));
		}

		if((arrangeFlags & TransformQuad::ARRANGE_POS_Y) == 0u) {
			utils::setSpinnerValueSignalsBlocked(
				m_yPosSpinner, qRound(ap.posY));
		}

		if((arrangeFlags & TransformQuad::ARRANGE_PIVOT_X) == 0u) {
			utils::setSpinnerValueSignalsBlocked(
				m_xPivotSpinner, qRound(ap.pivotX * 100.0));
		}

		if((arrangeFlags & TransformQuad::ARRANGE_PIVOT_Y) == 0u) {
			utils::setSpinnerValueSignalsBlocked(
				m_yPivotSpinner, qRound(ap.pivotY * 100.0));
		}

		// Things get really freaky if the scaling crosses sign borders, even
		// when filtering out zero values. Just prevent the user from doing
		// that, it's not spectacularly useful.
		if(ap.valid) {
			if((arrangeFlags & TransformQuad::ARRANGE_SCALE_X) == 0u ||
			   (arrangeFlags & TransformQuad::ARRANGE_ASPECT_X)) {
				QSignalBlocker xScaleBlocker(m_xScaleSpinner);
				if(ap.scaleX < 0.0) {
					m_xScaleSpinner->setRange(-9999, -1);
				} else {
					m_xScaleSpinner->setRange(1, 9999);
				}
				m_xScaleSpinner->setValue(qRound(ap.scaleX * 100.0));
			}

			if((arrangeFlags & TransformQuad::ARRANGE_SCALE_Y) == 0u ||
			   (arrangeFlags & TransformQuad::ARRANGE_ASPECT_Y)) {
				QSignalBlocker yScaleBlocker(m_yScaleSpinner);
				if(ap.scaleY < 0.0) {
					m_yScaleSpinner->setRange(-9999, -1);
				} else {
					m_yScaleSpinner->setRange(1, 9999);
				}
				m_yScaleSpinner->setValue(qRound(ap.scaleY * 100.0));
			}
		} else {
			QSignalBlocker xScaleBlocker(m_xScaleSpinner);
			QSignalBlocker yScaleBlocker(m_yScaleSpinner);
			m_xScaleSpinner->setRange(0, 0);
			m_yScaleSpinner->setRange(0, 0);
		}

		if(arrangeFlags == 0u) {
			updateKeepAspect(m_keepAspectBox->isChecked());
		}

		TransformTool *tt = tool();
		m_constrainButton->setChecked(haveTransform && tt->constrain());
		m_centerButton->setChecked(haveTransform && tt->center());
		updateHandles(int(tt->mode()));

		pushSettings();

		if(haveTransform != m_hadTransform) {
			m_hadTransform = haveTransform;
			Q_EMIT requiresSelectionChanged();
		}
	}
}

void TransformSettings::updateHandles(int mode)
{
	QAbstractButton *button = m_handlesGroup->button(mode);
	if(button) {
		QSignalBlocker blocker(m_handlesGroup);
		button->setChecked(true);
		if(!m_handleButtonsVisible) {
			m_handleButtonsVisible = true;
			m_showHandlesButton->hide();
			m_scaleButton->show();
			m_distortButton->show();
		}
	} else if(m_handleButtonsVisible) {
		m_handleButtonsVisible = false;
		m_scaleButton->hide();
		m_distortButton->hide();
		m_showHandlesButton->show();
	}
}

void TransformSettings::showHandles()
{
	tool()->setMode(TransformTool::Mode::Scale);
}

void TransformSettings::updateInterpolationSettings()
{
	switch(m_interpolationCombo->currentData().toInt()) {
	case DP_MSG_TRANSFORM_REGION_MODE_BINARY:
		m_cleanEdgeLineWidthSlider->hide();
		m_binaryThresholdSlider->show();
		break;
	case DP_MSG_TRANSFORM_REGION_MODE_CLEAN_EDGE:
		m_binaryThresholdSlider->hide();
		m_cleanEdgeLineWidthSlider->show();
		break;
	default:
		m_binaryThresholdSlider->hide();
		m_cleanEdgeLineWidthSlider->hide();
		break;
	}
}

void TransformSettings::updateConstrain(bool constrain)
{
	tool()->setConstrain(constrain);
}

void TransformSettings::updateCenter(bool center)
{
	tool()->setCenter(center);
}

void TransformSettings::updateOpacity(int value)
{
	emit opacityChanged(value / 100.0);
}

void TransformSettings::setOpacity(qreal opacity)
{
	m_opacitySlider->setValue(qRound(opacity * 100.0));
}

void TransformSettings::resetPivot()
{
	tool()->resetPivot();
}

void TransformSettings::updatePosX(int x)
{
	TransformQuad::ArrangeParams ap;
	ap.posX = qreal(x);
	tool()->setArrangeParams(ap, TransformQuad::ARRANGE_POS_X);
}

void TransformSettings::updatePosY(int y)
{
	TransformQuad::ArrangeParams ap;
	ap.posY = qreal(y);
	tool()->setArrangeParams(ap, TransformQuad::ARRANGE_POS_Y);
}

void TransformSettings::updatePivotX(int x)
{
	TransformQuad::ArrangeParams ap;
	ap.pivotX = qreal(x) / 100.0;
	tool()->setArrangeParams(ap, TransformQuad::ARRANGE_PIVOT_X);
}

void TransformSettings::updatePivotY(int y)
{
	TransformQuad::ArrangeParams ap;
	ap.pivotY = qreal(y) / 100.0;
	tool()->setArrangeParams(ap, TransformQuad::ARRANGE_PIVOT_Y);
}

void TransformSettings::updateScaleX(int x)
{
	TransformQuad::ArrangeParams ap;
	unsigned int arrangeFlags = TransformQuad::ARRANGE_SCALE_X;
	ap.scaleX = qreal(x) / 100.0;
	if(!qFuzzyIsNull(m_aspectRatio)) {
		ap.scaleY = ap.scaleX / m_aspectRatio;
		arrangeFlags |=
			TransformQuad::ARRANGE_SCALE_Y | TransformQuad::ARRANGE_ASPECT_Y;
	}
	tool()->setArrangeParams(ap, arrangeFlags);
}

void TransformSettings::updateScaleY(int y)
{
	TransformQuad::ArrangeParams ap;
	unsigned int arrangeFlags = TransformQuad::ARRANGE_SCALE_Y;
	ap.scaleY = qreal(y) / 100.0;
	if(!qFuzzyIsNull(m_aspectRatio)) {
		ap.scaleX = ap.scaleY * m_aspectRatio;
		arrangeFlags |=
			TransformQuad::ARRANGE_SCALE_X | TransformQuad::ARRANGE_ASPECT_X;
	}
	tool()->setArrangeParams(ap, arrangeFlags);
}

void TransformSettings::updateRotation(int degrees)
{
	TransformQuad::ArrangeParams ap;
	ap.angleRad = qDegreesToRadians(double(degrees));
	ap.scaleX = qreal(m_xScaleSpinner->value()) / 100.0;
	ap.scaleY = qreal(m_yScaleSpinner->value()) / 100.0;
	tool()->setArrangeParams(
		ap, TransformQuad::ARRANGE_ANGLE | TransformQuad::ARRANGE_SCALE_X |
				TransformQuad::ARRANGE_SCALE_Y);
}

void TransformSettings::updateKeepAspect(bool keep)
{
	if(keep && !qFuzzyIsNull(m_actualScaleX) && !qFuzzyIsNull(m_actualScaleY)) {
		m_aspectRatio = m_actualScaleX / m_actualScaleY;
	} else {
		m_aspectRatio = 0.0;
	}
}

TransformTool *TransformSettings::tool()
{
	return static_cast<tools::TransformTool *>(
		controller()->getTool(Tool::TRANSFORM));
}

}
