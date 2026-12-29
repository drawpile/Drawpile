// SPDX-License-Identifier: GPL-3.0-or-later
#include "libclient/utils/wasmpersistence.h"
#include "libclient/wasmsupport.h"
#include <QTimer>

static QTimer *syncPersistentFileSystemTimer;

namespace browser {

void scheduleSyncPersistentFileSystem()
{
	if(syncPersistentFileSystemTimer) {
		syncPersistentFileSystemTimer->start();
	}
}

void syncPersistentFileSystemNow()
{
	if(syncPersistentFileSystemTimer) {
		syncPersistentFileSystemTimer->stop();
		if(!browser::syncPersistentFileSystem()) {
			browser::scheduleSyncPersistentFileSystem();
		}
	} else {
		browser::syncPersistentFileSystem();
	}
}

}

extern "C" void drawpileInitScheduleSyncPersistentFileSystem()
{
	if(!syncPersistentFileSystemTimer) {
		syncPersistentFileSystemTimer = new QTimer;
		syncPersistentFileSystemTimer->setTimerType(Qt::CoarseTimer);
		syncPersistentFileSystemTimer->setSingleShot(true);
		syncPersistentFileSystemTimer->setInterval(500);
		QObject::connect(
			syncPersistentFileSystemTimer, &QTimer::timeout,
			syncPersistentFileSystemTimer, []() {
				if(!browser::syncPersistentFileSystem()) {
					browser::scheduleSyncPersistentFileSystem();
				}
			});
	}
}
