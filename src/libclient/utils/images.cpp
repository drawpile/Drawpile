// SPDX-License-Identifier: GPL-3.0-or-later

#include "libclient/utils/images.h"
#include "cmake-config/config.h"

extern "C" {
#include <dpimpex/load.h>
#include <dpimpex/save.h>
}

#include <QSize>
#include <QImageReader>
#include <QImageWriter>
#include <QGuiApplication>

namespace utils {

namespace {
struct SaveImageFormat {
	DP_SaveImageType type;
	QString title;
	QStringList extensions;
};

static void appendFormats(
	QVector<SaveImageFormat> &formats, DP_SaveImageType type, const char *title,
	const char **extensions)
{
	SaveImageFormat format{type, QString::fromUtf8(title), {}};
	for(const char **ext = extensions; *ext; ++ext) {
		format.extensions.append(QString::fromUtf8(*ext));
	}
	formats.append(format);
}

static const QVector<SaveImageFormat> &writableImageFormats()
{
	static QVector<SaveImageFormat> formats;
	if(formats.isEmpty()) {
		for(const DP_SaveFormat *sf = DP_save_supported_formats(); sf->title;
			++sf) {
			appendFormats(formats, sf->type, sf->title, sf->extensions);
		}
	}
	return formats;
}

static void appendWritableImageFormats(QStringList &filter, bool onlyCroppable)
{
	for(const SaveImageFormat &format : writableImageFormats()) {
		if(!onlyCroppable || format.type != DP_SAVE_IMAGE_PROJECT) {
			QStringList extensions;
			for(const QString &extension : format.extensions) {
				extensions.append(QStringLiteral("*.%1").arg(extension));
			}
			filter.append(QStringLiteral("%1 (%2)").arg(
				format.title, extensions.join(QStringLiteral(" "))));
		}
	}
}
}

QStringList fileFormatFilterList(FileFormatOptions formats)
{
	QStringList filter;
	QString readImages, recordings;

	if(formats.testFlag(FileFormatOption::Images)) {
		if(formats.testFlag(FileFormatOption::Save)) {
			if(formats.testFlag(FileFormatOption::QtImagesOnly)) {
				for(const QByteArray &fmt : QImageWriter::supportedImageFormats()) {
					filter << QStringLiteral("%1 (*.%2)").arg(QString::fromLatin1(fmt.toUpper()), QString::fromLatin1(fmt));
				}

			} else {
				appendWritableImageFormats(filter, false);
			}

		} else {
			// A single Images filter for loading
			if(formats.testFlag(FileFormatOption::QtImagesOnly)) {
				for(QByteArray format : QImageReader::supportedImageFormats()) {
					readImages += "*." + format + " ";
				}
			} else {
				readImages = cmake_config::file_group::image();
			}

			filter << QGuiApplication::tr("Images (%1)").arg(readImages);
		}
	}

	if(formats.testFlag(FileFormatOption::Gif)) {
		filter << QGuiApplication::tr("GIF (%1)").arg("*.gif");
	}

	if(formats.testFlag(FileFormatOption::Recordings)) {
		if(formats.testFlag(FileFormatOption::Save)) {
			// Recording formats individually for saving
			filter
				<< QGuiApplication::tr("Binary Recordings (%1)").arg("*.dprec")
				<< QGuiApplication::tr("Text Recordings (%1)").arg("*.dptxt")
				;

		} else {
			// A single Recordings filter for loading
			recordings = cmake_config::file_group::recording();
			filter
				<< QGuiApplication::tr("Recordings (%1)").arg(recordings)
				;
		}
	}

	if(formats.testFlag(FileFormatOption::Profile)) {
		if(formats.testFlag(FileFormatOption::Save)) {
			filter << QGuiApplication::tr("Performance Profile (%1)").arg("*.dpperf");
		} else {
			// Can't read performance profiles.
		}
	}

	if(formats.testFlag(FileFormatOption::DebugDumps)) {
		if(formats.testFlag(FileFormatOption::Save)) {
			// Can't write debug dumps.
		} else {
			filter << QGuiApplication::tr("Debug Dumps (%1)").arg("*.drawdancedump");
		}
	}

	if(formats.testFlag(FileFormatOption::EventLog)) {
		if(formats.testFlag(FileFormatOption::Save)) {
			filter << QGuiApplication::tr("Tablet Event Log (%1)").arg("*.dplog");
		} else {
			// Can't read event logs.
		}
	}

	if(formats.testFlag(FileFormatOption::Mp4)) {
		if(formats.testFlag(FileFormatOption::Save)) {
			filter << QGuiApplication::tr("MP4 Video (%1)").arg("*.mp4");
		} else {
			// Can't read MP4 videos.
		}
	}

	if(formats.testFlag(FileFormatOption::Webm)) {
		if(formats.testFlag(FileFormatOption::Save)) {
			filter << QGuiApplication::tr("WebM Video (%1)").arg("*.webm");
		} else {
			// Can't read WebM videos.
		}
	}

	if(formats.testFlag(FileFormatOption::Text)) {
		if(formats.testFlag(FileFormatOption::Save)) {
			filter << QGuiApplication::tr("Text File (%1)").arg("*.txt");
		} else {
			// Can't read text files.
		}
	}

	if(formats.testFlag(FileFormatOption::BrushPack)) {
		filter << QGuiApplication::tr("Brush Pack (%1)").arg("*.zip");
	}

	if(formats.testFlag(FileFormatOption::SessionBans)) {
		filter << QGuiApplication::tr("Session Bans (%1)").arg("*.dpbans");
	}

	if(formats.testFlag(FileFormatOption::AuthList)) {
		filter << QGuiApplication::tr("Roles (%1)").arg("*.dproles");
	}

	if(!readImages.isEmpty() && !recordings.isEmpty()) {
		filter.prepend(
			QGuiApplication::tr("All Supported Files (%1)").arg(readImages + ' ' + recordings)
		);
	}

	// An all files filter when requested
	if(formats.testFlag(FileFormatOption::AllFiles)) {
		filter << QGuiApplication::tr("All Files (*)");
	}

	return filter;
}

QStringList openPlaybackFormatFilterList()
{
	QString projects = QStringLiteral("*.dppr");
	QString recordings =
		QString::fromUtf8(cmake_config::file_group::recording());
	return {
		QGuiApplication::tr("All Supported Files (%1)")
			.arg(projects + QStringLiteral(" ") + recordings),
		QGuiApplication::tr("Projects (%1)").arg(projects),
		QGuiApplication::tr("Recordings (%1)").arg(recordings),
		QGuiApplication::tr("All Files (*)"),
	};
}

QStringList saveProjectFormatFilterList()
{
	QString projects = QStringLiteral("*.dppr");
	return {
		QGuiApplication::tr("All Supported Files (%1)").arg(projects),
		QGuiApplication::tr("Projects (%1)").arg(projects),
		QGuiApplication::tr("All Files (*)"),
	};
}

QStringList openRepairFormatFilterList()
{
	QString projects = QStringLiteral("*.dppr");
	QString canvases = QStringLiteral("*.dpcs");
	return {
		QGuiApplication::tr("All Supported Files (%1)")
			.arg(projects + QStringLiteral(" ") + canvases),
		QGuiApplication::tr("Projects (%1)").arg(projects),
		QGuiApplication::tr("Canvases (%1)").arg(canvases),
		QGuiApplication::tr("All Files (*)"),
	};
}

QStringList saveCroppedImageFormatFilterList()
{
	QStringList filter;
	appendWritableImageFormats(filter, true);
	return filter;
}

}
