// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef TIMELINE_DOCK_H
#define TIMELINE_DOCK_H
#include "desktop/docks/dockbase.h"
#include "desktop/widgets/groupedtoolbutton.h"
#include "desktop/widgets/timelinewidget.h"

class QAction;
class QPushButton;
class KisSliderSpinBox;

namespace canvas {
class CanvasModel;
}

namespace net {
class Message;
}

namespace widgets {
class GroupedToolButton;
class TimelineWidget;
}

namespace docks {

class TitleWidget;

class Timeline final : public DockBase {
	Q_OBJECT
public:
	Timeline(QWidget *parent);

	void setCanvas(canvas::CanvasModel *canvas);

	void setActions(
		const widgets::TimelineWidget::Actions &actions,
		QAction *layerViewCurrentFrame, QAction *showFlipbook);

	int currentTrackId() const;
	int currentFrame() const;

	// Used in the layer list dock to create layers.
	QVector<widgets::TimelineWidget::SelectedFrame>
	selectedNonKeyFrames() const;

	// Returns whether the user has a reasonably contiguous frame range
	// selected. The flipbook uses this to open itself on that range.
	bool guessContiguousSelectedFrameRange(int &outFirst, int &outLast) const;

	void updateKeyFrameColorMenuIcon();

	void setCurrentLayer(int layerId);
	void setFeatureAccess(bool access);

signals:
	void timelineEditCommands(int count, const net::Message *msgs);
	void trackSelected(int frame);
	void frameSelected(int frame);
	void layerSelected(int layerId);
	void blankLayerSelected();
	void layersChecked(const QSet<int> &layerIds);
	void trackHidden(int trackId, bool hidden);
	void trackOnionSkinEnabled(int trackId, bool onionSkin);
	void trackMoveLockEnabled(int trackId, bool moveLock);
	void frameViewModeRequested();

private:
	void setLocked(bool locked);
	void setUpTitleWidget(
		const widgets::TimelineWidget::Actions &actions,
		QAction *layerViewCurrentFrame, QAction *showFlipbook);

	static void addTitleButton(
		docks::TitleWidget *titlebar, QAction *action,
		widgets::GroupedToolButton::GroupPosition position);

	void updateControlsEnabled(bool access, bool locked);
	void updateFramerateText(double framerate);

	widgets::TimelineWidget *m_widget;
	QPushButton *m_propertiesButton = nullptr;
	KisSliderSpinBox *m_zoomSlider = nullptr;
	bool m_featureAccessEnabled = true;
	bool m_locked = false;
};

}

#endif
