// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef DESKTOP_SCENE_HUDHANDLER_H
#define DESKTOP_SCENE_HUDHANDLER_H
#include "libclient/view/hudaction.h"
#include <QColor>
#include <QObject>
#include <QVector>

class QAction;

namespace drawingboard {
class ActionBarItem;
class BaseItem;
class BaseObject;
class CatchupItem;
class NoticeItem;
class StatusItem;
class TitleItem;
class ToggleItem;
}

class HudScene {
public:
	virtual ~HudScene() = default;

	virtual QRectF hudSceneRect() const = 0;
	virtual QPointF hudCursorPos() const = 0;
	virtual bool hudCursorOnCanvas() const = 0;

	virtual void hudAddItem(drawingboard::BaseItem *item) = 0;
	virtual void hudRemoveItem(drawingboard::BaseItem *item) = 0;

	virtual void hudAddObject(drawingboard::BaseObject *object) = 0;
	virtual void hudRemoveObject(drawingboard::BaseObject *object) = 0;
};

class HudHandler final : public QObject {
	Q_OBJECT
public:
	enum class ActionBar {
		None,
		Selection,
		Transform,
		Liquify,
		Crop,
	};

	explicit HudHandler(HudScene *scene, QObject *parent = nullptr);

	ActionBar currentActionBar() { return m_currentActionBar; }
	void setCurrentActionBar(ActionBar actionBar);

	void setActionBarLocation(int location);

	drawingboard::ActionBarItem *selectionActionBar()
	{
		return m_selectionActionBar;
	}

	drawingboard::ActionBarItem *transformActionBar()
	{
		return m_transformActionBar;
	}

	drawingboard::ActionBarItem *liquifyActionBar()
	{
		return m_liquifyActionBar;
	}

	drawingboard::ActionBarItem *cropActionBar()
	{
		return m_cropActionBar;
	}

	bool hasCatchup() const { return m_catchup != nullptr; }

	HudAction checkHover(const QPointF &scenePos);
	void removeHover();
	void activateHudAction(const HudAction &action, const QPoint &globalPos);

	void setTopOffset(int topOffset);
	void setCursorPos(const QPointF &cursorPos);
	void setCursorOnCanvas(bool cursorOnCanvas);

	bool showTransformNotice(const QString &text);
	bool showLockStatus(const QString &text, const QVector<QAction *> &actions);
	bool hideLockStatus();
	void showPopupNotice(const QString &text);
	void setToolNotice(const QString &text);
	void setCatchupProgress(int percent);
	void setStreamResetProgress(int percent);
	void setShowToggleItems(bool showToggleItems, bool leftyMode);

	void setCurrentLayerTitle(const QString &currentLayerTitle);
	void setCurrentLayerColor(const QColor &currentLayerColor);
	void showLayerTitle();
	void hideLayerTitle();

	void advanceAnimations(qreal dt);

	void updateItemsPositions();

signals:
	void currentActionBarChanged();
	void hudActionActivated(const HudAction &action, const QPoint &globalPos);

private:
	static constexpr qreal NOTICE_OFFSET = 16.0;
	static constexpr qreal NOTICE_PERSIST = 1.0;
	static constexpr qreal POPUP_PERSIST = 3.0;

	drawingboard::ActionBarItem *currentActionBarItem();

	QPointF adjustAroundActionBar(const QPointF &pos, int location);

	static QPointF
	adjustByActionBarHeight(const QPointF &pos, int location, qreal height);

	void removeActionBarHover();

	void updateTransformNoticePosition();
	void updateLockStatusPosition();
	void updateToolNoticePosition();
	void updatePopupNoticePosition();
	void updateCatchupPosition();
	void updateStreamResetNoticePosition();
	void updateActionBarPosition(drawingboard::ActionBarItem *abi);
	void updateToggleItemsPositions();
	void updateLayerTitlePosition(const QPointF &cursorPos);

	void refreshApplicationStyle();
	void refreshApplicationFont();

	static QString getStreamResetProgressText(int percent);

	HudScene *const m_scene;
	qreal m_topOffset = 0.0;
	ActionBar m_currentActionBar = ActionBar::None;
	int m_actionBarLocation;
	drawingboard::NoticeItem *m_transformNotice = nullptr;
	drawingboard::StatusItem *m_lockStatus = nullptr;
	drawingboard::NoticeItem *m_toolNotice = nullptr;
	drawingboard::NoticeItem *m_popupNotice = nullptr;
	drawingboard::CatchupItem *m_catchup = nullptr;
	drawingboard::NoticeItem *m_streamResetNotice = nullptr;
	drawingboard::ActionBarItem *m_selectionActionBar = nullptr;
	drawingboard::ActionBarItem *m_transformActionBar = nullptr;
	drawingboard::ActionBarItem *m_liquifyActionBar = nullptr;
	drawingboard::ActionBarItem *m_cropActionBar = nullptr;
	drawingboard::TitleItem *m_layerTitle = nullptr;
	QVector<drawingboard::ToggleItem *> m_toggleItems;
	QString m_currentLayerTitle;
	QColor m_currentLayerColor;
};

#endif
