// SPDX-License-Identifier: GPL-3.0-or-later
#include "desktop/toolwidgets/cropsettings.h"
#include "desktop/dialogs/colordialog.h"
#include "desktop/main.h"
#include "desktop/utils/widgetutils.h"
#include "desktop/widgets/groupedtoolbutton.h"
#include "desktop/widgets/noscroll.h"
#include "libclient/canvas/canvasmodel.h"
#include "libclient/config/config.h"
#include "libclient/tools/crop.h"
#include "libclient/tools/toolcontroller.h"
#include <QActionGroup>
#include <QButtonGroup>
#include <QCheckBox>
#include <QCoreApplication>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QMenu>
#include <QPushButton>
#include <QSignalBlocker>
#include <QStyle>
#include <QWidget>

namespace tools {

namespace props {
static const ToolProperties::Value<bool> grow{QStringLiteral("grow"), false};
}

CropSettings::CropSettings(ToolController *ctrl, QObject *parent)
	: ToolSettings(ctrl, parent)
{
}

void CropSettings::pushSettings()
{
	CropTool::Properties props;
	props.grow = !m_constrainToCanvasBox->isChecked();
	props.constrain = m_constrainButton->isChecked();
	props.center = m_centerButton->isChecked();
	controller()->cropTool()->setProperties(props);
}

ToolProperties CropSettings::saveToolSettings()
{
	ToolProperties cfg(toolType());
	cfg.setValue(props::grow, !m_constrainToCanvasBox->isChecked());
	return cfg;
}

void CropSettings::restoreToolSettings(const ToolProperties &cfg)
{
	utils::setButtonCheckedSignalsBlocked(
		m_constrainToCanvasBox, !cfg.value(props::grow));
	updatePositionRanges();
}

void CropSettings::setActions(const CropActions &actions)
{
	Q_ASSERT(actions.cropSelect);
	Q_ASSERT(!m_actions.cropSelect);
	Q_ASSERT(m_headerMenuButton);

	m_actions = actions;

	m_headerMenu = new QMenu(m_headerMenuButton);
	m_headerMenuButton->setMenu(m_headerMenu);

	m_headerMenu->addAction(m_actions.cropColor);
	connect(
		m_actions.cropColor, &QAction::triggered, this,
		&CropSettings::showCropColorDialog);

	m_defaultsMenu = m_headerMenu->addMenu(
		QCoreApplication::translate("MainWindow", "Default action", "crop"));
	for(QAction *defaultAction : m_actions.cropDefaultsGroup->actions()) {
		m_defaultsMenu->addAction(defaultAction);
	}
	connect(
		m_actions.cropDefaultsGroup, &QActionGroup::triggered, this,
		&CropSettings::updateCropDefaultAction);

	m_guidesMenu = m_headerMenu->addMenu(
		QCoreApplication::translate("MainWindow", "Guides", "cropguides"));
	for(QAction *guideAction : m_actions.cropGuidesGroup->actions()) {
		m_guidesMenu->addAction(guideAction);
	}
	connect(
		m_actions.cropGuidesGroup, &QActionGroup::triggered, this,
		&CropSettings::updateCropGuides);

	m_headerMenu->addSeparator();
	m_headerMenu->addAction(m_actions.cropCopy);
	m_headerMenu->addAction(m_actions.cropPaste);

	m_cropMenu = new QMenu(getUi());
	m_cropMenu->addAction(m_actions.cropSelect);
	m_cropMenu->addAction(m_actions.cropCanvas);
	m_cropMenu->addAction(m_actions.cropLayers);
	m_cropMenu->addAction(m_actions.cropExport);
	m_cropMenu->addAction(m_actions.cropFlipbook);
#ifdef DRAWPILE_TIMELAPSE_DIALOG
	m_cropMenu->addAction(m_actions.cropTimelapse);
#endif
	m_cropMenu->addSeparator();
	m_cropMenu->addAction(m_actions.cropColor);
	m_cropMenu->addMenu(m_defaultsMenu);
	m_cropMenu->addMenu(m_guidesMenu);
	m_cropMenu->addSeparator();
	m_cropMenu->addAction(m_actions.cropCopy);
	m_cropMenu->addAction(m_actions.cropPaste);
	m_cropMenu->addSeparator();
	m_cropMenu->addAction(m_actions.cancelAction);

	m_noCropMenu = new QMenu(getUi());
	m_noCropMenu->addAction(m_actions.cropUseSelection);
	m_noCropMenu->addAction(m_actions.cropUseLayerBounds);
	m_noCropMenu->addAction(m_actions.cropUsePrevious);
	m_noCropMenu->addSeparator();
	m_noCropMenu->addAction(m_actions.cropColor);
	m_noCropMenu->addMenu(m_defaultsMenu);
	m_noCropMenu->addMenu(m_guidesMenu);
	m_noCropMenu->addSeparator();
	m_noCropMenu->addAction(m_actions.cropCopy);
	m_noCropMenu->addAction(m_actions.cropPaste);
	m_noCropMenu->addSeparator();
	m_noCropMenu->addAction(m_actions.cancelAction);

	m_applyMenu = new QMenu(m_applyButton);
	m_applyMenu->addAction(m_actions.cropSelect);
	m_applyMenu->addAction(m_actions.cropCanvas);
	m_applyMenu->addAction(m_actions.cropLayers);
	m_applyMenu->addAction(m_actions.cropExport);
	m_applyMenu->addAction(m_actions.cropFlipbook);
#ifdef DRAWPILE_TIMELAPSE_DIALOG
	m_applyMenu->addAction(m_actions.cropTimelapse);
#endif
	m_applyButton->setMenu(m_applyMenu);
	connect(
		m_applyMenu, &QMenu::aboutToShow, this,
		&CropSettings::prepareApplyMenu);

	utils::setPushButtonAction(
		m_useSelectionButton, m_actions.cropUseSelection);
	utils::setPushButtonAction(
		m_useLayerBoundsButton, m_actions.cropUseLayerBounds);
	utils::setPushButtonAction(m_usePreviousButton, m_actions.cropUsePrevious);

	config::Config *cfg = dpAppConfig();
	CFG_BIND_SET(
		cfg, CropDefaultAction, this, CropSettings::setCropDefaultAction);
	CFG_BIND_SET(cfg, CropGuides, this, CropSettings::setCropGuides);
}

void CropSettings::showCropMenu(QPoint globalPos)
{
	QMenu *menu = m_enabled ? m_cropMenu : m_noCropMenu;
	if(menu) {
		menu->popup(globalPos);
	}
}

QWidget *CropSettings::createUiWidget(QWidget *parent)
{
	m_headerWidget = new QWidget(parent);
	m_headerGroup = new QButtonGroup(m_headerWidget);

	QHBoxLayout *headerLayout = new QHBoxLayout(m_headerWidget);
	headerLayout->setContentsMargins(0, 0, 0, 0);
	headerLayout->setSpacing(0);

	m_headerMenuButton =
		new widgets::GroupedToolButton(widgets::GroupedToolButton::NotGrouped);
	headerLayout->addWidget(m_headerMenuButton);
	m_headerMenuButton->setIcon(
		QIcon::fromTheme(QStringLiteral("application-menu")));
	m_headerMenuButton->setPopupMode(QToolButton::InstantPopup);

	headerLayout->addStretch(1);

	widgets::GroupedToolButton *replaceButton =
		new widgets::GroupedToolButton(widgets::GroupedToolButton::GroupLeft);
	replaceButton->setIcon(
		QIcon::fromTheme(QStringLiteral("drawpile_selection_replace")));
	replaceButton->setStatusTip(
		QCoreApplication::translate(
			"tools::SelectionSettings", "Replace selection"));
	replaceButton->setToolTip(replaceButton->statusTip());
	replaceButton->setCheckable(true);
	replaceButton->setChecked(true);
	headerLayout->addWidget(replaceButton, 3);
	m_headerGroup->addButton(replaceButton, DP_MSG_SELECTION_PUT_OP_REPLACE);

	widgets::GroupedToolButton *uniteButton =
		new widgets::GroupedToolButton(widgets::GroupedToolButton::GroupCenter);
	uniteButton->setIcon(
		QIcon::fromTheme(QStringLiteral("drawpile_selection_unite")));
	uniteButton->setStatusTip(
		QCoreApplication::translate(
			"tools::SelectionSettings", "Add to selection"));
	uniteButton->setToolTip(uniteButton->statusTip());
	uniteButton->setCheckable(true);
	headerLayout->addWidget(uniteButton, 3);
	m_headerGroup->addButton(uniteButton, DP_MSG_SELECTION_PUT_OP_UNITE);

	widgets::GroupedToolButton *intersectButton =
		new widgets::GroupedToolButton(widgets::GroupedToolButton::GroupCenter);
	intersectButton->setIcon(
		QIcon::fromTheme(QStringLiteral("drawpile_selection_intersect")));
	intersectButton->setStatusTip(
		QCoreApplication::translate(
			"tools::SelectionSettings", "Intersect with selection"));
	intersectButton->setToolTip(intersectButton->statusTip());
	intersectButton->setCheckable(true);
	headerLayout->addWidget(intersectButton, 3);
	m_headerGroup->addButton(
		intersectButton, DP_MSG_SELECTION_PUT_OP_INTERSECT);

	widgets::GroupedToolButton *m_excludeButton =
		new widgets::GroupedToolButton(widgets::GroupedToolButton::GroupRight);
	m_excludeButton->setIcon(
		QIcon::fromTheme(QStringLiteral("drawpile_selection_exclude")));
	m_excludeButton->setStatusTip(
		QCoreApplication::translate(
			"tools::SelectionSettings", "Remove from selection"));
	m_excludeButton->setToolTip(m_excludeButton->statusTip());
	m_excludeButton->setCheckable(true);
	headerLayout->addWidget(m_excludeButton, 3);
	m_headerGroup->addButton(m_excludeButton, DP_MSG_SELECTION_PUT_OP_EXCLUDE);

	headerLayout->addStretch(1);

	connect(
		m_headerGroup,
		QOverload<QAbstractButton *>::of(&QButtonGroup::buttonClicked), this,
		&CropSettings::pushSelectionOp);

	QWidget *widget = new QWidget(parent);
	QFormLayout *form = new QFormLayout(widget);
	form->setContentsMargins(3, 3, 3, 3);
	form->setSpacing(3);

	QHBoxLayout *positionLayout = new QHBoxLayout;
	positionLayout->setContentsMargins(0, 0, 0, 0);
	positionLayout->setSpacing(3);
	form->addRow(tr("Position:"), positionLayout);

	m_xSpinner = new widgets::NoScrollKisSliderSpinBox;
	m_xSpinner->setIndeterminate(true);
	positionLayout->addWidget(m_xSpinner, 1);
	connect(
		m_xSpinner, QOverload<int>::of(&KisSliderSpinBox::valueChanged), this,
		&CropSettings::pushCropArea);

	m_ySpinner = new widgets::NoScrollKisSliderSpinBox;
	m_ySpinner->setIndeterminate(true);
	positionLayout->addWidget(m_ySpinner, 1);
	connect(
		m_ySpinner, QOverload<int>::of(&KisSliderSpinBox::valueChanged), this,
		&CropSettings::pushCropArea);

	m_centerButton =
		new widgets::GroupedToolButton(widgets::GroupedToolButton::NotGrouped);
	m_centerButton->setToolButtonStyle(Qt::ToolButtonIconOnly);
	m_centerButton->setIcon(
		QIcon::fromTheme(QStringLiteral("drawpile_center")));
	m_centerButton->setToolTip(
		QCoreApplication::translate("tools::TransformSettings", "Center"));
	m_centerButton->setStatusTip(m_centerButton->toolTip());
	m_centerButton->setCheckable(true);
	positionLayout->addWidget(m_centerButton);
	connect(
		m_centerButton, &widgets::GroupedToolButton::clicked, this,
		&CropSettings::pushSettings);

	QHBoxLayout *sizeLayout = new QHBoxLayout;
	sizeLayout->setContentsMargins(0, 0, 0, 0);
	sizeLayout->setSpacing(3);
	form->addRow(tr("Size:"), sizeLayout);

	m_widthSpinner = new widgets::NoScrollKisSliderSpinBox;
	m_widthSpinner->setIndeterminate(true);
	sizeLayout->addWidget(m_widthSpinner, 1);
	connect(
		m_widthSpinner, QOverload<int>::of(&KisSliderSpinBox::valueChanged),
		this, &CropSettings::updateWidth);

	m_heightSpinner = new widgets::NoScrollKisSliderSpinBox;
	m_heightSpinner->setIndeterminate(true);
	sizeLayout->addWidget(m_heightSpinner, 1);
	connect(
		m_heightSpinner, QOverload<int>::of(&KisSliderSpinBox::valueChanged),
		this, &CropSettings::updateHeight);

	m_constrainButton =
		new widgets::GroupedToolButton(widgets::GroupedToolButton::NotGrouped);
	m_constrainButton->setToolButtonStyle(Qt::ToolButtonIconOnly);
	m_constrainButton->setIcon(
		QIcon::fromTheme(QStringLiteral("zoom-original")));
	m_constrainButton->setToolTip(
		QCoreApplication::translate("tools::TransformSettings", "Constrain"));
	m_constrainButton->setStatusTip(m_constrainButton->toolTip());
	m_constrainButton->setCheckable(true);
	sizeLayout->addWidget(m_constrainButton);
	connect(
		m_constrainButton, &widgets::GroupedToolButton::clicked, this,
		&CropSettings::pushSettings);

	m_constrainToCanvasBox = new QCheckBox(tr("Keep inside canvas"));
	m_constrainToCanvasBox->setToolTip(
		tr("Keep the crop area on the canvas. Disable to allow growing."));
	m_constrainToCanvasBox->setStatusTip(m_constrainToCanvasBox->toolTip());
	form->addRow(m_constrainToCanvasBox);
	connect(
		m_constrainToCanvasBox, &QCheckBox::clicked, this,
		&CropSettings::updatePositionRanges);

	m_applyButton = new QPushButton(
		widget->style()->standardIcon(QStyle::SP_DialogApplyButton),
		QCoreApplication::translate("QPlatformTheme", "Apply"));
	m_applyButton->setStatusTip(tr("Apply the crop"));
	m_applyButton->setToolTip(m_applyButton->statusTip());
	m_applyButton->setEnabled(false);
	form->addRow(m_applyButton);

	m_cancelButton = new QPushButton(
		widget->style()->standardIcon(QStyle::SP_DialogCancelButton),
		QCoreApplication::translate("QPlatformTheme", "Cancel"));
	m_cancelButton->setStatusTip(tr("Discard the crop"));
	m_cancelButton->setToolTip(m_cancelButton->statusTip());
	m_cancelButton->setEnabled(false);
	connect(
		m_cancelButton, &QPushButton::clicked, controller(),
		&ToolController::cancelMultipartDrawing);
	form->addRow(m_cancelButton);

	m_useSelectionButton = new QPushButton;
	m_useSelectionButton->hide();
	form->addRow(m_useSelectionButton);

	m_useLayerBoundsButton = new QPushButton;
	m_useLayerBoundsButton->hide();
	form->addRow(m_useLayerBoundsButton);

	m_usePreviousButton = new QPushButton;
	m_usePreviousButton->hide();
	form->addRow(m_usePreviousButton);

	connect(
		controller(), &ToolController::cropAreaChanged, this,
		&CropSettings::setCropArea);
	connect(
		controller(), &ToolController::selectionDefaultOpChanged, this,
		&CropSettings::updateSelectionOp);
	setCropArea(QRect());

	return widget;
}

void CropSettings::pushSelectionOp()
{
	controller()->setSelectionDefaultOp(m_headerGroup->checkedId());
}

void CropSettings::updateSelectionOp(int op)
{
	utils::clickButtonGroupSignalsBlocked(m_headerGroup, op);
}

void CropSettings::showCropColorDialog()
{
	QString objectName = QStringLiteral("cropcolordialog");
	color_widgets::ColorDialog *dlg = findChild<color_widgets::ColorDialog *>(
		objectName, Qt::FindDirectChildrenOnly);
	if(dlg) {
		dlg->activateWindow();
		dlg->raise();
	} else {
		config::Config *cfg = dpAppConfig();
		dlg =
			dialogs::newDeleteOnCloseColorDialog(cfg->getCropColor(), getUi());
		dialogs::setColorDialogResetColor(
			dlg, config::Config::defaultCropColor());
		dlg->setObjectName(objectName);
		dlg->setAlphaEnabled(true);
		utils::showWindow(dlg);
		connect(
			dlg, &color_widgets::ColorDialog::colorSelected, cfg,
			&config::Config::setCropColor);
	}
}

void CropSettings::prepareApplyMenu()
{
	// The menu pops up left-aligned by default, requiring extra mouse motion if
	// the button was clicked on the right side. Make the menu take up at least
	// the width of the button to avoid that.
	m_applyMenu->setMinimumWidth(m_applyButton->width());
}

void CropSettings::updatePositionRanges()
{
	if(m_enabled) {
		QSignalBlocker xBlocker(m_xSpinner);
		QSignalBlocker yBlocker(m_ySpinner);
		QRect positionRange =
			getPositionRange(m_widthSpinner->value(), m_heightSpinner->value());
		m_xSpinner->setRange(positionRange.left(), positionRange.right());
		m_ySpinner->setRange(positionRange.top(), positionRange.bottom());
	}
	pushSettings();
}

void CropSettings::setCropDefaultAction(const QString &name)
{
	controller()->cropTool()->setDefaultActionName(name);
	if(m_actions.cropDefaultsGroup) {
		for(QAction *action : m_actions.cropDefaultsGroup->actions()) {
			if(action->property("drawpile_cropdefault").toString() == name) {
				action->setChecked(true);
				break;
			}
		}
	}
}

void CropSettings::setCropGuides(int cropGuides)
{
	if(m_actions.cropGuidesGroup) {
		for(QAction *action : m_actions.cropGuidesGroup->actions()) {
			if(action->property("drawpile_cropguides").toInt() == cropGuides) {
				action->setChecked(true);
				break;
			}
		}
	}
}

void CropSettings::updateCropDefaultAction(QAction *action)
{
	config::Config *cfg = dpAppConfig();
	cfg->setCropDefaultAction(
		action->property("drawpile_cropdefault").toString());
}

void CropSettings::updateCropGuides(QAction *action)
{
	config::Config *cfg = dpAppConfig();
	cfg->setCropGuides(action->property("drawpile_cropguides").toInt());
}

void CropSettings::updateWidth(int width)
{
	qreal aspectRatio = getTargetAspectRatio();
	if(aspectRatio > 0.0) {
		utils::setSpinnerValueSignalsBlocked(
			m_heightSpinner, qRound(qreal(width) / aspectRatio));
	}
	pushCropArea();
}

void CropSettings::updateHeight(int height)
{
	qreal aspectRatio = getTargetAspectRatio();
	if(aspectRatio > 0.0) {
		utils::setSpinnerValueSignalsBlocked(
			m_widthSpinner, qRound(qreal(height) * aspectRatio));
	}
	pushCropArea();
}

qreal CropSettings::getTargetAspectRatio()
{
	if(m_constrainButton->isChecked()) {
		return controller()->cropTool()->aspectRatio();
	} else {
		return 0.0;
	}
}

void CropSettings::setCropArea(QRect cropArea)
{
	m_enabled = !cropArea.isEmpty();
	m_applyButton->setEnabled(m_enabled);
	m_cancelButton->setEnabled(m_enabled);
	if(m_enabled) {
		QRect positionRange =
			getPositionRange(cropArea.width(), cropArea.height());
		setSpinner(
			m_xSpinner, true, cropArea.x(), positionRange.left(),
			positionRange.right());
		setSpinner(
			m_ySpinner, true, cropArea.y(), positionRange.top(),
			positionRange.bottom());
		setSpinner(
			m_widthSpinner, true, cropArea.width(), SIZE_SPINNER_MIN,
			SIZE_SPINNER_MAX);
		setSpinner(
			m_heightSpinner, true, cropArea.height(), SIZE_SPINNER_MIN,
			SIZE_SPINNER_MAX);
		m_useSelectionButton->hide();
		m_useLayerBoundsButton->hide();
		m_usePreviousButton->hide();
		m_applyButton->show();
		m_cancelButton->show();
	} else {
		setSpinner(m_xSpinner, false, 0, 0, 0);
		setSpinner(m_ySpinner, false, 0, 0, 0);
		setSpinner(m_widthSpinner, false, 0, 0, 0);
		setSpinner(m_heightSpinner, false, 0, 0, 0);
		m_applyButton->hide();
		m_cancelButton->hide();
		m_useSelectionButton->show();
		m_useLayerBoundsButton->show();
		m_usePreviousButton->show();
	}
}

void CropSettings::pushCropArea()
{
	controller()->cropTool()->setCropArea(QRect(
		m_xSpinner->value(), m_ySpinner->value(), m_widthSpinner->value(),
		m_heightSpinner->value()));
}

QRect CropSettings::getPositionRange(int width, int height)
{
	if(m_constrainToCanvasBox->isChecked()) {
		QSize canvasSize = getCanvasSize();
		return QRect(
			0, 0, canvasSize.width() - width + 1,
			canvasSize.height() - height + 1);
	} else {
		return QRect(
			QPoint(POSITION_SPINNER_MIN, POSITION_SPINNER_MIN),
			QPoint(POSITION_SPINNER_MAX, POSITION_SPINNER_MAX));
	}
}

QSize CropSettings::getCanvasSize()
{
	canvas::CanvasModel *canvas = controller()->model();
	if(canvas) {
		return canvas->size();
	} else {
		return QSize();
	}
}

void CropSettings::setSpinner(
	KisSliderSpinBox *spinner, bool enabled, int value, int min, int max)
{
	spinner->setEnabled(enabled);
	QSignalBlocker blocker(spinner);
	spinner->setRange(min, max);
	spinner->setValue(value);
}

}
