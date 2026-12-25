// SPDX-License-Identifier: GPL-3.0-or-later
extern "C" {
#include <dpengine/project.h>
}
#include "cmake-config/config.h"
#include "desktop/filewrangler.h"
#include "desktop/main.h"
#include "desktop/utils/widgetutils.h"
#include "libclient/canvas/canvasmodel.h"
#include "libclient/canvas/paintengine.h"
#include "libclient/config/config.h"
#include "libclient/document.h"
#include "libclient/import/canvasloaderrunnable.h"
#include "libclient/io/pathinfo.h"
#include "libclient/utils/scopedoverridecursor.h"
#include "libshared/util/paths.h"
#include <QBuffer>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QImageReader>
#include <QLoggingCategory>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QThreadPool>
#include <dpcommon/platform_qt.h>
#if defined(Q_OS_ANDROID) || defined(__EMSCRIPTEN__)
#	include "desktop/dialogs/filetypedialog.h"
#endif

Q_LOGGING_CATEGORY(lcDpFileWrangler, "net.drawpile.filewrangler", QtWarningMsg)


FileWrangler::FileWrangler(QWidget *parent)
	: QObject{parent}
{
}

void FileWrangler::openAvatar(const ImageOpenFn &imageOpenCompleted)
{
	openImageFileContent(tr("Add Avatar"), imageOpenCompleted);
}

void FileWrangler::openMain(const MainOpenFn &onOpen) const
{
	openMainContent(
		tr("Open"), LastPath::IMAGE,
		utils::fileFormatFilterList(utils::FileFormatOption::OpenEverything),
		onOpen);
}

void FileWrangler::openPlayback(const MainOpenFn &onOpen) const
{
	openMainContent(
		tr("Open Playback"), LastPath::IMAGE,
		utils::openPlaybackFormatFilterList(), onOpen);
}

QStringList FileWrangler::openAnimationFramesImport() const
{
	QStringList paths = QFileDialog::getOpenFileNames(
		parentWidget(), tr("Import Animation Frames"),
		getLastPath(LastPath::ANIMATION_FRAMES),
		tr("%1 (%2)").arg(
			tr("Frame Images"), cmake_config::file_group::flatImage()));
	if(!paths.isEmpty()) {
		updateLastPath(LastPath::ANIMATION_FRAMES, paths.first());
	}
	return paths;
}

void FileWrangler::openAnimationLayersImport(const MainOpenFn &onOpen) const
{
	openMainContent(
		tr("Import Animation from Layers"), LastPath::IMAGE,
		{QStringLiteral("%1 (%2)").arg(
			tr("Layered Images"), cmake_config::file_group::layeredImage())},
		onOpen);
}

void FileWrangler::openDebugDump(const MainOpenFn &onOpen) const
{
	openMainContent(
		tr("Open Debug Dump"), LastPath::DEBUG_DUMP,
		utils::fileFormatFilterList(utils::FileFormatOption::OpenDebugDumps),
		onOpen);
}

void FileWrangler::openBrushPack(const MainOpenFn &onOpen) const
{
	openMainContent(
		tr("Import Brushes"), LastPath::BRUSH_PACK,
		utils::fileFormatFilterList(utils::FileFormatOption::OpenBrushPack),
		onOpen);
}

void FileWrangler::openSessionBans(const BytesOpenFn &onOpen) const
{
	openBytesContent(
		tr("Import Session Bans"), LastPath::SESSION_BANS,
		utils::fileFormatFilterList(utils::FileFormatOption::SessionBans),
		onOpen);
}

void FileWrangler::openAuthList(const BytesOpenFn &onOpen) const
{
	openBytesContent(
		tr("Import Roles"), LastPath::AUTH_LIST,
		utils::fileFormatFilterList(utils::FileFormatOption::AuthList), onOpen);
}

void FileWrangler::openSessionSettings(const BytesOpenFn &onOpen) const
{
	openBytesContent(
		tr("Import Session Settings"), LastPath::SESSION_SETTINGS,
		{tr("All Supported Files (%1)")
			 .arg(QStringLiteral("*.dphost *.dpbans *.dproles")),
		 tr("Session Settings (%1)").arg("*.dphost"),
		 tr("Session Bans (%1)").arg(QStringLiteral("*.dpbans")),
		 tr("Session Roles (%1)").arg(QStringLiteral("*.dproles"))},
		onOpen);
}

void FileWrangler::openCanvasState(
	const CanvasStateOpenBeginFn &onBegin,
	const CanvasStateOpenSuccessFn &onSuccess,
	const CanvasStateOpenErrorFn &onError) const
{
#ifdef __EMSCRIPTEN__
	OpenFn fileOpenCompleted =
		[parent = parentWidget(), onBegin, onSuccess,
		 onError](const QString &fileName, const QByteArray &fileContent) {
			onBegin(fileName);
			QString tempFileError;
			QTemporaryFile *tempFile =
				writeToTemporaryFile(fileContent, tempFileError);
			if(tempFile) {
				loadCanvasState(
					parent, tempFile->fileName(), tempFile, onSuccess, onError);
			} else {
				onError(
					tr("Error opening temporary file for %1.").arg(fileName),
					tempFileError);
			}
		};
#else
	OpenFn fileOpenCompleted = [parent = parentWidget(), onBegin, onSuccess,
								onError](const QString &fileName) {
		onBegin(fileName);
		loadCanvasState(parent, fileName, nullptr, onSuccess, onError);
	};
#endif
	showOpenFileContentDialog(
		tr("Open Image"), LastPath::IMAGE,
		utils::fileFormatFilterList(utils::FileFormatOption::OpenImages),
		fileOpenCompleted);
}

#ifdef DRAWPILE_PROJECT_INFO_DIALOG
QString FileWrangler::openProjectInfo() const
{
	return showOpenFileDialogFilters(
		tr("Project Information"), LastPath::IMAGE,
		{QStringLiteral("%1 (*.dppr)").arg(tr("Drawpile Project Files"))});
}
#endif

void FileWrangler::openBrushThumbnail(const ImageOpenFn &imageOpenCompleted)
{
	openImageFileContent(tr("Set Brush Preset Thumbnail"), imageOpenCompleted);
}

void FileWrangler::openPasteImage(const ImageOpenFn &imageOpenCompleted)
{
	openImageFileContent(tr("Paste File"), imageOpenCompleted);
}

void FileWrangler::openReferenceImage(const ImageOpenFn &imageOpenCompleted)
{
	openImageFileContent(tr("Reference Image"), imageOpenCompleted);
}


#ifndef __EMSCRIPTEN__
QStringList FileWrangler::getProjectEditImportPaths()
{
	return showOpenFileListDialogFilters(
		tr("Recordings"), LastPath::IMAGE,
		utils::openPlaybackFormatFilterList());
}

QString FileWrangler::getProjectEditExportPath()
{
	return showSaveFileDialogFilters(
		tr("Save Project"), LastPath::IMAGE, QStringLiteral(".dppr"),
		utils::saveProjectFormatFilterList());
}

QString FileWrangler::getRepairOpenPath()
{
	return showOpenFileDialogFilters(
		tr("Repairable Files"), LastPath::IMAGE,
		utils::openRepairFormatFilterList());
}

QStringList FileWrangler::getImportCertificatePaths(const QString &title) const
{
	QString nameFilter = getEffectiveFilter({
		tr("Certificates (%1)").arg("*.pem *.crt *.cer"),
		QApplication::tr("All files (*)"),
	});

	// TODO: QFileDialog static methods do not create sheet dialogs on macOS
	// when appropriate, nor do they allow setting the accept button label, nor
	// do they set the appropriate file mode to prevent selecting non-existing
	// files, so this code should be abstracted out to get rid of those areas
	// that use static methods where they do not do the right thing.
	QFileDialog dialog(parentWidget(), title, QString(), nameFilter);
	dialog.setLabelText(QFileDialog::Accept, tr("Import"));
	dialog.setFileMode(QFileDialog::ExistingFiles);
	dialog.setOption(QFileDialog::ReadOnly);
	dialog.setWindowModality(Qt::WindowModal);
	dialog.setSupportedSchemes({QStringLiteral("file")});
	if(dialog.exec() == QDialog::Accepted) {
		return dialog.selectedFiles();
	} else {
		return {};
	}
}

QString FileWrangler::saveImage(Document *doc, bool exported) const
{
	QString path = exported ? doc->exportPath() : doc->currentPath();
	DP_SaveImageType type = exported ? doc->exportType() : doc->currentType();
	qCDebug(
		lcDpFileWrangler, "saveImage exported=%d, path='%s', type=%d",
		int(exported), qUtf8Printable(path), int(type));
	if(path.isEmpty() || type == DP_SAVE_IMAGE_UNKNOWN) {
		return saveImageAs(doc, exported, DP_SAVE_IMAGE_UNKNOWN, false);
	} else if(exported || confirmFlatten(doc, path, type)) {
		doc->saveCanvasAs(
			path, type, exported, true,
			canCopyPrevious(path, doc->projectPath(), type));
		return path;
	} else {
		return QString();
	}
}

QString FileWrangler::saveImageAs(
	Document *doc, bool exported, DP_SaveImageType requestedType,
	bool forceRequestedType) const
{
	qCDebug(
		lcDpFileWrangler, "saveImageAs exported=%d requestedFormat=%d",
		int(exported), requestedType);
	QString selectedFilter;
	QStringList filters =
		utils::fileFormatFilterList(utils::FileFormatOption::SaveImages);

	QString extension;
	if(requestedType == DP_SAVE_IMAGE_UNKNOWN) {
		if(exported) {
			extension = preferredExportExtension();
		} else {
			extension = preferredSaveExtension(doc->isProjectRecording());
		}
	} else if(exported) {
		extension = preferredExportExtensionFor(requestedType);
	} else {
		extension = preferredSaveExtensionFor(requestedType);
	}
	updateSelectedFilter(selectedFilter, filters, extension);

	if(forceRequestedType && !selectedFilter.isEmpty()) {
		filters = QStringList({selectedFilter});
	}

	QString lastPath = getCurrentPathOrAutoTitle(doc, extension);
	if(exported && !lastPath.isEmpty()) {
		replaceExtension(lastPath, extension);
	}

	while(true) {
		QString intendedName;
		QString filename = showSaveFileDialogFilters(
			exported ? tr("Export Image") : tr("Save Image"), LastPath::IMAGE,
			extension, filters, &selectedFilter, lastPath, &intendedName,
			false);
		bool haveFilename = !filename.isEmpty();
		DP_SaveImageType type =
			haveFilename ? guessType(intendedName) : DP_SAVE_IMAGE_UNKNOWN;

		if(haveFilename && (exported || confirmFlatten(doc, filename, type))) {
			switch(confirmOverwrite(filename, type)) {
			case OverwriteAction::Cancel:
				continue;
			case OverwriteAction::Replace:
				qCDebug(
					lcDpFileWrangler, "Saving canvas as '%s'",
					qUtf8Printable(filename));
				doc->saveCanvasAs(
					filename, type, exported, false,
					canCopyPrevious(filename, doc->projectPath(), type));
				return filename;
			case OverwriteAction::Append:
				qCDebug(
					lcDpFileWrangler, "Appending canvas to '%s'",
					qUtf8Printable(filename));
				doc->saveCanvasAs(filename, type, exported, true, false);
				return filename;
			}
		} else {
			qCDebug(lcDpFileWrangler, "Not saving canvas");
			return QString{};
		}
	}
}

QString FileWrangler::savePreResetImageAs(
	Document *doc, const drawdance::CanvasState &canvasState) const
{
	QString selectedFilter;
	QString intendedName;
	QString extension = preferredSaveExtension(false);
	QString path = showSaveFileDialog(
		tr("Save Pre-Reset Image"), LastPath::IMAGE, extension,
		utils::FileFormatOption::SaveImages, &selectedFilter,
		getCurrentPathOrAutoTitle(doc, extension), &intendedName);
	DP_SaveImageType type = guessType(intendedName);

	if(!path.isEmpty() && confirmFlatten(doc, path, type)) {
		doc->saveCanvasStateAs(
			path, type, canvasState, false, false, false, false);
		return path;
	} else {
		return QString{};
	}
}

QString FileWrangler::saveSelectionAs(Document *doc) const
{
	QString selectedFilter = QStringLiteral("PNG (*.png)");
	QString intendedName;
	QString filename = showSaveFileDialogFilters(
		tr("Save Selection"), LastPath::IMAGE, QStringLiteral(".png"),
		utils::saveCroppedImageFormatFilterList(), &selectedFilter, QString(),
		&intendedName);

	if(!filename.isEmpty()) {
		utils::ScopedOverrideCursor waitCursor;
		DP_SaveImageType type = guessType(intendedName);
		doc->saveSelection(filename, type);
		return filename;
	} else {
		return QString{};
	}
}
#endif

QString FileWrangler::getSaveRecordingPath() const
{
	// Recordings and images use the same last path setting, since they're
	// opened from the same dialog too. Just saving them works differently.
	return showSaveFileDialog(
		tr("Record Session"), LastPath::IMAGE, ".dprec",
		utils::FileFormatOption::SaveRecordings);
}

QString FileWrangler::getSaveTemplatePath() const
{
	return showSaveFileDialog(
		tr("Save Session Template"), LastPath::IMAGE, ".dprec",
		utils::FileFormatOption::SaveRecordings);
}

QString FileWrangler::getSaveAnimationFramesPath() const
{
	QString dirname = QFileDialog::getExistingDirectory(
		parentWidget(), tr("Save Animation Frames"),
		getLastPath(LastPath::ANIMATION_FRAMES));
	if(dirname.isEmpty()) {
		return QString{};
	} else {
		setLastPath(LastPath::ANIMATION_FRAMES, dirname);
		return dirname;
	}
}

QString FileWrangler::getSaveAnimationGifPath() const
{
	return showSaveFileDialog(
		tr("Export Animated GIF"), LastPath::IMAGE, ".gif",
		utils::FileFormatOption::SaveGif);
}

QString FileWrangler::getSaveAnimationZipPath() const
{
	return showSaveFileDialogFilters(
		tr("Export Frames in ZIP"), LastPath::IMAGE, ".zip",
		{QStringLiteral("ZIP (*.zip)")});
}

QString FileWrangler::getSaveAnimationMp4Path() const
{
	return showSaveFileDialogFilters(
		tr("Export MP4 Video"), LastPath::IMAGE, ".mp4",
		{QStringLiteral("MP4 (*.mp4)")});
}

QString FileWrangler::getSaveAnimationWebmPath() const
{
	return showSaveFileDialogFilters(
		tr("Export WEBM Video"), LastPath::IMAGE, ".webm",
		{QStringLiteral("WEBM (*.webm)")});
}

QString FileWrangler::getSaveAnimationWebpPath() const
{
	return showSaveFileDialogFilters(
		tr("Export Animated WEBP"), LastPath::IMAGE, ".webp",
		{QStringLiteral("WEBP (*.webp)")});
}

QString FileWrangler::getSaveAnimationApngPath() const
{
	return showSaveFileDialogFilters(
		tr("Export Animated PNG"), LastPath::IMAGE, ".png",
		{QStringLiteral("APNG (*.png, *.apng)")});
}

QString FileWrangler::getSaveAnimationSpritesheetPath() const
{
	return showSaveFileDialogFilters(
		tr("Export PNG Spritesheet"), LastPath::IMAGE, ".png",
		{QStringLiteral("PNG (*.png)")});
}

QString FileWrangler::getSavePerformanceProfilePath() const
{
	return showSaveFileDialog(
		tr("Performance Profile"), LastPath::PERFORMANCE_PROFILE, ".dpperf",
		utils::FileFormatOption::SaveProfile);
}

QString FileWrangler::getSaveTabletEventLogPath() const
{
	return showSaveFileDialog(
		tr("Tablet Event Log"), LastPath::TABLET_EVENT_LOG, ".dplog",
		utils::FileFormatOption::SaveEventLog);
}

#ifdef __EMSCRIPTEN__
void FileWrangler::downloadImage(Document *doc) const
{
	withFileTypeDialog(
		getDownloadNameOrAutoTitle(doc),
		utils::fileFormatFilterList(utils::FileFormatOption::SaveImages),
		preferredSaveExtension(doc->isProjectRecording()), doc,
		[doc](const QString &name, const QString &type) {
			doc->setDownloadName(name);
			QString selectedExt = guessExtension(
				type, preferredSaveExtension(doc->isProjectRecording()));
			QString filename = name;
			replaceExtension(filename, selectedExt);

			QTemporaryDir *tempDir = new QTemporaryDir;
			doc->downloadCanvas(filename, guessType(filename), tempDir);
		});
}

bool FileWrangler::downloadPreResetImage(
	Document *doc, const drawdance::CanvasState &canvasState) const
{
	withFileTypeDialog(
		getDownloadNameOrAutoTitle(doc),
		utils::fileFormatFilterList(utils::FileFormatOption::SaveImages),
		preferredSaveExtension(false), doc,
		[doc, canvasState](const QString &name, const QString &type) {
			doc->setDownloadName(name);
			QString selectedExt =
				guessExtension(type, preferredSaveExtension(false));
			QString filename = name;
			replaceExtension(filename, selectedExt);

			QTemporaryDir *tempDir = new QTemporaryDir;
			doc->downloadCanvasState(
				filename, guessType(filename), false, tempDir, canvasState);
		});
	return true;
}

void FileWrangler::downloadSelection(Document *doc)
{
	withFileTypeDialog(
		getDownloadNameOrAutoTitle(doc),
		utils::saveCroppedImageFormatFilterList(), preferredExportExtension(),
		doc, [doc](const QString &name, const QString &type) {
			doc->setDownloadName(name);
			QString selectedExt =
				guessExtension(type, preferredExportExtension());
			QString filename = name;
			replaceExtension(filename, selectedExt);

			QTemporaryDir *tempDir = new QTemporaryDir;
			doc->downloadSelection(filename, guessType(filename), tempDir);
		});
}

void FileWrangler::saveFileContent(
	const QString &defaultName, const QByteArray &bytes) const
{
	QFileDialog::saveFileContent(bytes, defaultName, parentWidget());
}
#else
QString FileWrangler::getAutosaveExportPath(
	const QString &defaultDirectory, const QString &defaultName) const
{
	const QString ext = QStringLiteral(".dppr");

	QString directory;
	if(defaultDirectory.isEmpty()) {
		QFileInfo fileInfo(getLastPath(LastPath::IMAGE, ext));
		directory = fileInfo.path();
	} else {
		directory = defaultDirectory;
	}

	updateLastPath(
		LastPath::AUTOSAVE, directory + QDir::separator() + defaultName);

	QString path = showSaveFileDialogFilters(
		tr("Export Autorecovery File"), LastPath::AUTOSAVE, ext,
		{QStringLiteral("%1 (*.dppr)").arg(tr("Drawpile Project"))});
	if(!path.isEmpty()) {
		updateLastPath(LastPath::IMAGE, path);
	}
	return path;
}

QString FileWrangler::getRepairExportPath(
	const QString &defaultName, const QString &ext) const
{
	updateLastPath(
		LastPath::REPAIR, QFileInfo(getLastPath(LastPath::IMAGE, ext)).path() +
							  QDir::separator() + defaultName);

	QString path = showSaveFileDialogFilters(
		tr("Save Repaired File"), LastPath::REPAIR, ext,
		{QStringLiteral("%1 (*%2)").arg(tr("Repaired File"), ext)});
	if(!path.isEmpty()) {
		updateLastPath(LastPath::IMAGE, path);
	}
	return path;
}
#endif


void FileWrangler::saveBrushPack(const PathSaveFn &onSave) const
{
	savePathContent(
		tr("Export Brushes"), LastPath::BRUSH_PACK, QStringLiteral(".zip"),
		QStringLiteral("dpbrushes.zip"),
		utils::fileFormatFilterList(utils::FileFormatOption::SaveBrushPack),
		onSave);
}

bool FileWrangler::saveSessionBans(
	const QByteArray &bytes, QString *outError) const
{
	return saveBytesContent(
		tr("Export Session Bans"), LastPath::SESSION_BANS,
		QStringLiteral(".dpbans"), QStringLiteral("bans.dpbans"),
		utils::fileFormatFilterList(utils::FileFormatOption::SaveSessionBans),
		bytes, outError);
}

bool FileWrangler::saveAuthList(
	const QByteArray &bytes, QString *outError) const
{
	return saveBytesContent(
		tr("Export Roles"), LastPath::AUTH_LIST, QStringLiteral(".dproles"),
		QStringLiteral("roles.dproles"),
		utils::fileFormatFilterList(utils::FileFormatOption::SaveAuthList),
		bytes, outError);
}

bool FileWrangler::saveSessionSettings(
	const QByteArray &bytes, QString *outError) const
{
	return saveBytesContent(
		tr("Export Session Settings"), LastPath::AUTH_LIST,
		QStringLiteral(".dphost"), QStringLiteral("session.dphost"),
		{tr("Session Settings (%1)").arg("*.dphost")}, bytes, outError);
}

bool FileWrangler::saveLogFile(
	const QString &defaultName, const QByteArray &bytes,
	QString *outError) const
{
	return saveBytesContent(
		tr("Log File"), LastPath::LOG_FILE, QStringLiteral(".txt"), defaultName,
		utils::fileFormatFilterList(utils::FileFormatOption::SaveText), bytes,
		outError);
}

#ifndef __EMSCRIPTEN__
bool FileWrangler::confirmFlatten(
	Document *doc, QString &path, DP_SaveImageType &type) const
{
#	ifdef Q_OS_ANDROID
	// We're not allowed to change the file extension on Android, all we could
	// do at this point is continue or cancel. So we'll just keep going.
	Q_UNUSED(doc);
	Q_UNUSED(path);
	Q_UNUSED(type);
	return true;
#	else
	// If the image can be flattened without losing any information, we don't
	// need to confirm anything.
	bool needsBetterFormat = type != DP_SAVE_IMAGE_ORA &&
							 type != DP_SAVE_IMAGE_PROJECT_CANVAS &&
							 type != DP_SAVE_IMAGE_PROJECT &&
							 !doc->canvas()->paintEngine()->isFlatImage();
	if(!needsBetterFormat) {
		return true;
	}

	QMessageBox box(
		QMessageBox::Information, tr("Save Image"),
		type == DP_SAVE_IMAGE_PSD
			? tr("The PSD format lacks support for annotations, the animation "
				 "timeline and some blend modes. If you want those to be "
				 "retained properly, you must save a different format.")
			: tr("The selected format will save a merged image. If you want to "
				 "retain layers, annotations and the animation timeline, you "
				 "must save a different format."),
		QMessageBox::Cancel, parentWidget());
	utils::disableNativeMessageBox(box);

	QString format;
	switch(type) {
	case DP_SAVE_IMAGE_UNKNOWN:
	case DP_SAVE_IMAGE_ORA:
	case DP_SAVE_IMAGE_PROJECT_CANVAS:
	case DP_SAVE_IMAGE_PROJECT:
		break;
	case DP_SAVE_IMAGE_PSD:
		format = QStringLiteral("PSD");
		break;
	case DP_SAVE_IMAGE_PNG:
		format = QStringLiteral("PNG");
		break;
	case DP_SAVE_IMAGE_WEBP:
		format = QStringLiteral("WEBP");
		break;
	case DP_SAVE_IMAGE_JPEG:
		format = QStringLiteral("JPEG");
		break;
	case DP_SAVE_IMAGE_QOI:
		format = QStringLiteral("QOI");
		break;
	}
	box.addButton(
		format.isEmpty() ? tr("Save as Selected Format")
						 : tr("Save as %1").arg(format),
		QMessageBox::AcceptRole);

	DP_SaveImageType replacementType =
		preferredSaveType(doc->isProjectRecording());
	QString replacementExtension = preferredSaveExtensionFor(replacementType);
	QPushButton *saveReplacementButton = box.addButton(
		tr("Save as %1").arg(replacementExtension.mid(1).toUpper()),
		QMessageBox::ActionRole);

	if(box.exec() == QMessageBox::Cancel) {
		// Cancel saving altogether.
		return false;
	} else if(box.clickedButton() == saveReplacementButton) {
		replaceExtension(path, replacementExtension);
		setLastPath(LastPath::IMAGE, path);
		type = replacementType;
		return true;
	} else {
		// Save the file as-is.
		return true;
	}
#	endif
}

FileWrangler::OverwriteAction
FileWrangler::confirmOverwrite(const QString &path, DP_SaveImageType type) const
{
	io::PathInfo pathInfo(path);
	if(pathInfo.hasContent()) {
		if(canAppend(path, type)) {
			QMessageBox box(
				QMessageBox::Question, tr("Replace Project"),
				tr("The project file %1 already exists. Do you want to append "
				   "to it or replace it?")
					.arg(pathInfo.basename()),
				QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
				parentWidget());
			box.setInformativeText(
				tr("If you replace the file, any data it contains from past "
				   "sessions will be lost."));
			box.button(QMessageBox::Save)->setText(tr("Append"));
			box.button(QMessageBox::Discard)->setText(tr("Replace"));

			switch(box.exec()) {
			case int(QMessageBox::Save):
				return OverwriteAction::Append;
			case int(QMessageBox::Discard):
				return OverwriteAction::Replace;
			default:
				return OverwriteAction::Cancel;
			}

		} else {
			QMessageBox box(
				QMessageBox::Question, tr("Replace Image"),
				tr("The file %1 already exists, do you want to replace it?")
					.arg(pathInfo.basename()),
				QMessageBox::Yes | QMessageBox::No, parentWidget());
			box.button(QMessageBox::Yes)->setText(tr("Yes, replace"));
			box.button(QMessageBox::No)->setText(tr("No, keep"));

			if(box.exec() == int(QMessageBox::Yes)) {
				return OverwriteAction::Replace;
			} else {
				return OverwriteAction::Cancel;
			}
		}
	} else {
		return OverwriteAction::Replace;
	}
}

bool FileWrangler::canAppend(const QString &path, DP_SaveImageType type) const
{
	if(type == DP_SAVE_IMAGE_PROJECT) {
		// Project files can be overwritten or appended to, but we should only
		// ask the user whether they want to append to the project if there is
		// any existing data that could be appended to. If there's only
		// non-persistent snapshots in there, they'll be deleted when
		// "appending", so it's effectively the same as just ovewriting it. If
		// an error occurs, we ask the user whether they want to append, since
		// we can't be sure what the project contains currently.
		DP_ProjectAppendStatus append_status =
			DP_project_append_status(path.toUtf8().constData());

		switch(append_status) {
		case DP_PROJECT_APPEND_STATUS_APPEND:
			return true;
		case DP_PROJECT_APPEND_STATUS_OVERWRITE:
			return false;
		case DP_PROJECT_APPEND_STATUS_ERROR:
			qCWarning(
				lcDpFileWrangler, "Error checking append status of '%s': %s",
				qUtf8Printable(path), DP_error());
			return true;
		}

		qCWarning(
			lcDpFileWrangler, "Error checking append status of '%s': %s",
			qUtf8Printable(path), DP_error());
		return true;

	} else {
		// Other file types are always overwritten.
		return false;
	}
}

bool FileWrangler::canCopyPrevious(
	const QString &path, const QString &prevPath, DP_SaveImageType type) const
{
	if(type == DP_SAVE_IMAGE_PROJECT && !prevPath.isEmpty()) {
		// With project files it makes sense that if the user saves to a new
		// file, they want to carry over the entire project, not just the
		// current session.
		io::PathInfo prevPathInfo(prevPath);
		return !prevPathInfo.isSamePath(path) &&
			   prevPathInfo.looksLikeProjectFile();
	} else {
		// Other file types just save the current session anyway.
		return false;
	}
}
#endif

QString FileWrangler::guessExtension(
	const QString &selectedFilter, const QString &fallbackExt)
{
	QRegularExpressionMatch match =
		QRegularExpression{"\\*(\\.\\w+)"}.match(selectedFilter);
	if(match.hasMatch()) {
		return match.captured(1);
	} else {
		return fallbackExt;
	}
}

void FileWrangler::replaceExtension(QString &filename, const QString &ext)
{
	qCDebug(
		lcDpFileWrangler, "replaceExtension of '%s' with '%s'",
		qUtf8Printable(filename), qUtf8Printable(ext));
	QRegularExpressionMatch match =
		QRegularExpression{"\\.\\w*\\z"}.match(filename);
	if(match.hasMatch()) {
		filename = filename.left(match.capturedStart()) + ext;
		qCDebug(
			lcDpFileWrangler, "Match; replaced to result in '%s'",
			qUtf8Printable(filename));
	} else {
		filename += ext;
		qCDebug(
			lcDpFileWrangler, "No match; appended to result in '%s'",
			qUtf8Printable(filename));
	}
}

void FileWrangler::updateSelectedFilter(
	QString &selectedFilter, const QStringList &filters,
	const QString &extension)
{
	QRegularExpression re(
		QStringLiteral("\\*%1\\b").arg(QRegularExpression::escape(extension)));
	for(const QString &filter : filters) {
		if(re.match(filter).hasMatch()) {
			selectedFilter = filter;
			return;
		}
	}
	qWarning() << "updateSelectedFilter: no match for extension" << extension
			   << "in" << filters;
}

DP_SaveImageType FileWrangler::guessType(const QString &intendedName)
{
	DP_SaveImageType type =
		DP_save_image_type_guess(qUtf8Printable(intendedName));
	qCDebug(
		lcDpFileWrangler, "Guessed type %d for '%s'", int(type),
		qUtf8Printable(intendedName));
	return type;
}

DP_SaveImageType FileWrangler::preferredSaveType(bool isProjectRecording)
{
	QString format = dpAppConfig()->getPreferredSaveFormat();
	if(format.isEmpty()) {
		if(isProjectRecording) {
			return DP_SAVE_IMAGE_PROJECT;
		} else {
			return DP_SAVE_IMAGE_PROJECT_CANVAS;
		}
	} else if(format == QStringLiteral("ora")) {
		return DP_SAVE_IMAGE_ORA;
	} else if(format == QStringLiteral("dpcs")) {
		return DP_SAVE_IMAGE_PROJECT_CANVAS;
	} else if(format == QStringLiteral("dppr")) {
		return DP_SAVE_IMAGE_PROJECT;
	} else {
		DP_warn("Unknown preferred save format '%s'", qUtf8Printable(format));
		return DP_SAVE_IMAGE_ORA;
	}
}

DP_SaveImageType FileWrangler::preferredExportType()
{
	QString format = dpAppConfig()->getPreferredExportFormat();
	if(format.isEmpty() || format == QStringLiteral("png")) {
		return DP_SAVE_IMAGE_PNG;
	} else if(format == QStringLiteral("jpg")) {
		return DP_SAVE_IMAGE_JPEG;
	} else if(format == QStringLiteral("qoi")) {
		return DP_SAVE_IMAGE_QOI;
	} else if(format == QStringLiteral("webp")) {
		return DP_SAVE_IMAGE_WEBP;
	} else if(format == QStringLiteral("ora")) {
		return DP_SAVE_IMAGE_ORA;
	} else if(format == QStringLiteral("dpcs")) {
		return DP_SAVE_IMAGE_PROJECT_CANVAS;
	} else if(format == QStringLiteral("dppr")) {
		return DP_SAVE_IMAGE_PROJECT;
	} else if(format == QStringLiteral("psd")) {
		return DP_SAVE_IMAGE_PSD;
	} else {
		DP_warn("Unknown preferred export format '%s'", qUtf8Printable(format));
		return DP_SAVE_IMAGE_PNG;
	}
}

QString FileWrangler::preferredSaveExtension(bool isProjectRecording)
{
	return preferredSaveExtensionFor(preferredSaveType(isProjectRecording));
}

QString FileWrangler::preferredSaveExtensionFor(DP_SaveImageType type)
{
	switch(type) {
	case DP_SAVE_IMAGE_ORA:
		return QStringLiteral(".ora");
	case DP_SAVE_IMAGE_PROJECT_CANVAS:
		return QStringLiteral(".dpcs");
	case DP_SAVE_IMAGE_PROJECT:
		return QStringLiteral(".dppr");
	default:
		DP_warn("Unhandled preferred save format '%d'", int(type));
		return QStringLiteral(".ora");
	}
}

QString FileWrangler::preferredExportExtension()
{
	return preferredExportExtensionFor(preferredExportType());
}

QString FileWrangler::preferredExportExtensionFor(DP_SaveImageType type)
{
	switch(type) {
	case DP_SAVE_IMAGE_ORA:
		return QStringLiteral(".ora");
	case DP_SAVE_IMAGE_PNG:
		return QStringLiteral(".png");
	case DP_SAVE_IMAGE_JPEG:
		return QStringLiteral(".jpg");
	case DP_SAVE_IMAGE_QOI:
		return QStringLiteral(".qoi");
	case DP_SAVE_IMAGE_WEBP:
		return QStringLiteral(".webp");
	case DP_SAVE_IMAGE_PSD:
		return QStringLiteral(".psd");
	case DP_SAVE_IMAGE_PROJECT_CANVAS:
		return QStringLiteral(".dpcs");
	case DP_SAVE_IMAGE_PROJECT:
		return QStringLiteral(".dppr");
	default:
		DP_warn("Unhandled preferred export format '%d'", int(type));
		return QStringLiteral(".png");
	}
}

QString FileWrangler::getCurrentPathOrAutoTitle(
	Document *doc, const QString &defaultExtension)
{
	qCDebug(
		lcDpFileWrangler, "getCurrentPathOrAutoTitle defaultExtension='%s'",
		qUtf8Printable(defaultExtension));
	QString path = doc->currentPath();
	if(path.isEmpty()) {
		qCDebug(lcDpFileWrangler, "Current path is empty");
#ifdef Q_OS_ANDROID
		return getAutoTitle(doc) + defaultExtension;
#else
		path = getLastPath(LastPath::IMAGE);
		if(!path.isEmpty()) {
			return QFileInfo(path).absoluteDir().filePath(
				getAutoTitle(doc) + defaultExtension);
		}
#endif
	}
	qCDebug(
		lcDpFileWrangler, "Using document current path '%s'",
		qUtf8Printable(path));
	return path;
}

QString FileWrangler::getLastPath(LastPath type, const QString &ext)
{
	const auto paths = dpAppConfig()->getLastFileOpenPaths();
	QString key = getLastPathKey(type);
	QString filename = paths.value(key).toString();
	qCDebug(
		lcDpFileWrangler, "getLastPath type=%d ext='%s' key='%s': '%s'",
		int(type), qUtf8Printable(ext), qUtf8Printable(key),
		qUtf8Printable(filename));
	if(filename.isEmpty()) {
		return getDefaultLastPath(type, ext);
	} else {
		if(!ext.isEmpty()) {
			replaceExtension(filename, ext);
		}
		return filename;
	}
}

void FileWrangler::setLastPath(LastPath type, const QString &path)
{
	QString key = getLastPathKey(type);
	qCDebug(
		lcDpFileWrangler, "setLastPath type=%d path='%s' key='%s'", int(type),
		qUtf8Printable(path), qUtf8Printable(key));
	config::Config *cfg = dpAppConfig();
	QVariantMap paths = cfg->getLastFileOpenPaths();
	paths.insert(key, path);
	cfg->setLastFileOpenPaths(paths);
}

void FileWrangler::updateLastPath(LastPath type, const QString &path)
{
#ifdef Q_OS_ANDROID
	// On Android, the last path is really just the name of the last
	// file, since paths are weird content URIs that don't interact
	// with the native Android file picker in any kind of sensible
	// way.
	QString basename = io::PathInfo(path).basename();
	if(!basename.isEmpty()) {
		setLastPath(type, basename);
	}
#else
	setLastPath(type, path);
#endif
}

QString FileWrangler::getLastPathKey(LastPath type)
{
	switch(type) {
	case LastPath::IMAGE:
		return QStringLiteral("image");
	case LastPath::ANIMATION_FRAMES:
		return QStringLiteral("animationframes");
	case LastPath::PERFORMANCE_PROFILE:
		return QStringLiteral("performanceprofile");
	case LastPath::TABLET_EVENT_LOG:
		return QStringLiteral("tableteventlog");
	case LastPath::DEBUG_DUMP:
		return QStringLiteral("debugdump");
	case LastPath::BRUSH_PACK:
		return QStringLiteral("brushpack");
	case LastPath::SESSION_BANS:
		return QStringLiteral("sessionbans");
	case LastPath::AUTH_LIST:
		return QStringLiteral("authlist");
	case LastPath::LOG_FILE:
		return QStringLiteral("logfile");
	case LastPath::SESSION_SETTINGS:
		return QStringLiteral("sessionsettings");
	case LastPath::AUTOSAVE:
		return QStringLiteral("autosave");
	case LastPath::REPAIR:
		return QStringLiteral("repair");
	}
	return QStringLiteral("unknown");
}

QString FileWrangler::getDefaultLastPath(LastPath type, const QString &ext)
{
	QString path;
	switch(type) {
	case LastPath::ANIMATION_FRAMES:
		path =
			QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
		break;
	case LastPath::DEBUG_DUMP:
		path = utils::paths::writablePath("dumps");
		break;
	default:
		//: %1 will be a file extension, like .ora or .png or something.
		path = QDir(
				   QStandardPaths::writableLocation(
					   QStandardPaths::PicturesLocation))
				   .absoluteFilePath(tr("Untitled%1").arg(ext));
		break;
	}
	qCDebug(
		lcDpFileWrangler, "getDefaultLastPath type=%d ext='%s': '%s'",
		int(type), qUtf8Printable(ext), qUtf8Printable(path));
	return path;
}

void FileWrangler::openImageFileContent(
	const QString &title, const ImageOpenFn &imageOpenCompleted) const
{
#ifdef __EMSCRIPTEN__
	OpenFn fileOpenCompleted =
		[imageOpenCompleted](const QString &, const QByteArray &fileContent) {
			QImage img;
			QString error;
			{
				QBuffer buf;
				buf.setData(fileContent);
				QImageReader reader(&buf);
				if(!reader.read(&img)) {
					error = reader.errorString();
				}
			}
			imageOpenCompleted(img, error);
		};
#else
	OpenFn fileOpenCompleted = [imageOpenCompleted](const QString &fileName) {
		QImage img;
		QString error;
		{
			QImageReader reader(fileName);
			if(!reader.read(&img)) {
				error = reader.errorString();
			}
		}
		imageOpenCompleted(img, error);
	};
#endif
	showOpenFileContentDialog(
		title, LastPath::IMAGE,
		utils::fileFormatFilterList(utils::OpenImages | utils::QtImagesOnly),
		fileOpenCompleted);
}

void FileWrangler::openMainContent(
	const QString &title, LastPath type, const QStringList &filters,
	const MainOpenFn &onOpen) const
{
#ifdef __EMSCRIPTEN__
	OpenFn fileOpenCompleted =
		[parent = parentWidget(),
		 onOpen](const QString &fileName, const QByteArray &fileContent) {
			QString tempFileError;
			QTemporaryFile *tempFile =
				writeToTemporaryFile(fileContent, tempFileError);
			if(tempFile) {
				onOpen(tempFile->fileName(), tempFile);
			} else {
				qWarning(
					"Error opening temporary file for %s: %s",
					qUtf8Printable(fileName), qUtf8Printable(tempFileError));
			}
		};
#else
	OpenFn fileOpenCompleted = [parent = parentWidget(),
								onOpen](const QString &fileName) {
		onOpen(fileName, nullptr);
	};
#endif
	showOpenFileContentDialog(title, type, filters, fileOpenCompleted);
}

void FileWrangler::openBytesContent(
	const QString &title, LastPath type, const QStringList &filters,
	const BytesOpenFn &onOpen) const
{
#ifdef __EMSCRIPTEN__
	OpenFn fileOpenCompleted =
		[parent = parentWidget(),
		 onOpen](const QString &fileName, const QByteArray &fileContent) {
			onOpen(&fileName, &fileContent);
		};
#else
	OpenFn fileOpenCompleted = [parent = parentWidget(),
								onOpen](const QString &fileName) {
		onOpen(&fileName, nullptr);
	};
#endif
	showOpenFileContentDialog(title, type, filters, fileOpenCompleted);
}

void FileWrangler::loadCanvasState(
	QWidget *parent, const QString &path, QTemporaryFile *temporaryFileOrNull,
	const CanvasStateOpenSuccessFn &onSuccess,
	const CanvasStateOpenErrorFn &onError)
{
	CanvasLoaderRunnable *loader = new CanvasLoaderRunnable(path, false);
	loader->setAutoDelete(false);
	parent->connect(
		loader, &CanvasLoaderRunnable::loadComplete, parent,
		[=](const QString &error, const QString &detail, qint64 elapsedMsec) {
			Q_UNUSED(elapsedMsec);
			delete temporaryFileOrNull;
			const drawdance::CanvasState &canvasState = loader->canvasState();
			if(canvasState.isNull()) {
				onError(error, detail);
			} else {
				onSuccess(canvasState);
			}
			loader->deleteLater();
		},
		Qt::QueuedConnection);
	QThreadPool::globalInstance()->start(loader);
}

void FileWrangler::savePathContent(
	const QString &title, LastPath type, const QString &ext,
	const QString &defaultName, const QStringList &filters,
	const PathSaveFn &onSave) const
{
#ifdef __EMSCRIPTEN__
	Q_UNUSED(type);
	Q_UNUSED(ext);
	Q_UNUSED(filters);
	QTemporaryDir tempDir;
	if(tempDir.isValid()) {
		QString path = tempDir.filePath(defaultName);
		if(onSave(path)) {
			QFile file(path);
			if(file.open(QIODevice::ReadOnly)) {
				QFileDialog::saveFileContent(file.readAll(), defaultName);
			} else {
				qWarning(
					"%s: Error reading temporary file: %s",
					qUtf8Printable(title), qUtf8Printable(file.errorString()));
			}
		}
	} else {
		qWarning(
			"%s: Error creating temporary directory: %s", qUtf8Printable(title),
			qUtf8Printable(tempDir.errorString()));
	}
#else
	Q_UNUSED(defaultName);
	QString path = showSaveFileDialogFilters(title, type, ext, filters);
	if(!path.isEmpty()) {
		onSave(path);
	}
#endif
}

bool FileWrangler::saveBytesContent(
	const QString &title, LastPath type, const QString &ext,
	const QString &defaultName, const QStringList &filters,
	const QByteArray &bytes, QString *outError) const
{
#ifdef __EMSCRIPTEN__
	Q_UNUSED(title);
	Q_UNUSED(type);
	Q_UNUSED(ext);
	Q_UNUSED(filters);
	Q_UNUSED(outError);
	QFileDialog::saveFileContent(bytes, defaultName);
	return true;
#else
	Q_UNUSED(defaultName);
	QString path = showSaveFileDialogFilters(title, type, ext, filters);
	if(path.isEmpty()) {
		return true;
	} else {
		QFile file(path);
		bool ok = file.open(DP_QT_WRITE_FLAGS) &&
				  file.write(bytes) == bytes.size() && file.flush();
		if(!ok && outError) {
			*outError = file.errorString();
		}
		return ok;
	}
#endif
}

QString FileWrangler::showOpenFileDialog(
	const QString &title, LastPath type, utils::FileFormatOptions formats) const
{
	return showOpenFileDialogFilters(
		title, type, utils::fileFormatFilterList(formats));
}

QString FileWrangler::showOpenFileDialogFilters(
	const QString &title, LastPath type, const QStringList &filters) const
{
	QString path = QFileDialog::getOpenFileName(
		parentWidget(), title, getLastPath(type), getEffectiveFilter(filters));
	setLastOpenPath(type, path);
	return path;
}

QStringList FileWrangler::showOpenFileListDialogFilters(
	const QString &title, LastPath type, const QStringList &filters) const
{
	QStringList paths = QFileDialog::getOpenFileNames(
		parentWidget(), title, getLastPath(type), getEffectiveFilter(filters));
	if(!paths.isEmpty()) {
		setLastOpenPath(type, paths.constFirst());
	}
	return paths;
}

void FileWrangler::setLastOpenPath(LastPath type, const QString &path) const
{
	if(!path.isEmpty()) {
#ifdef Q_OS_ANDROID
		// On Android, the last path is really just the name of the last file,
		// since paths are weird content URIs that don't interact with the
		// native Android file picker in any kind of sensible way.
		QString basename = io::PathInfo(path).basename();
		if(!basename.isEmpty()) {
			setLastPath(type, basename);
		}
#else
		setLastPath(type, path);
#endif
	}
}

QString FileWrangler::showSaveFileDialog(
	const QString &title, LastPath type, const QString &ext,
	utils::FileFormatOptions formats, QString *selectedFilter,
	std::optional<QString> lastPath, QString *outIntendedName,
	bool confirmOverwrite) const
{
	return showSaveFileDialogFilters(
		title, type, ext, utils::fileFormatFilterList(formats), selectedFilter,
		lastPath, outIntendedName, confirmOverwrite);
}

QString FileWrangler::showSaveFileDialogFilters(
	const QString &title, LastPath type, const QString &ext,
	const QStringList &filters, QString *selectedFilter,
	std::optional<QString> lastPath, QString *outIntendedName,
	bool confirmOverwrite) const
{
	qCDebug(
		lcDpFileWrangler, "showSaveFileDialog type=%d ext='%s' lastPath='%s'",
		int(type), qUtf8Printable(ext),
		lastPath.has_value() ? qUtf8Printable(lastPath.value()) : "<empty>");

	QString filename;
	QString selectedNameFilter;
#ifdef Q_OS_ANDROID
	Q_UNUSED(title);
	Q_UNUSED(ext);
	Q_UNUSED(confirmOverwrite);

	QFileDialog fileDialog(parentWidget());
	fileDialog.setAcceptMode(QFileDialog::AcceptSave);

	// File handling on Android is all kinds of terrible. We can only use
	// the path that the user gave us, but have no way to restrict them to
	// sensible file extensions. If they don't provide a proper extension,
	// we aren't allowed to change it. To make matters worse, it will
	// automatically create a file of zero size that we can't delete. So we
	// ask the user for a name and file type first, using that as the
	// initial name and hope that most users will intuitively just pick a
	// directory to save the file in, rather than decide to break the path
	// after the fact.
	dialogs::FileTypeDialog nameAndTypeDialog{
		lastPath.has_value() ? lastPath.value() : getLastPath(type), filters,
		selectedFilter ? *selectedFilter : QString(), parentWidget()};
	if(nameAndTypeDialog.exec() != QDialog::Accepted) {
		return QString{};
	}

	QString initialFilename = nameAndTypeDialog.name();
	if(initialFilename.isEmpty()) {
		return QString{};
	}

	QString filter = nameAndTypeDialog.type();
	fileDialog.setNameFilter(filter);
	if(selectedFilter) {
		*selectedFilter = filter;
	}

	QString selectedExt = guessExtension(filter, ext);
	replaceExtension(initialFilename, selectedExt);

	// Hack taken from Krita: on Android, the dialog title will be used as
	// the initial filename for some reason. So we set that to our basename.
	fileDialog.setWindowTitle(initialFilename);
	// This doesn't seem to do anything useful, but let's set it anyway in
	// case a later Qt version fixes the window title thing.
	fileDialog.selectFile(initialFilename);

	if(fileDialog.exec() == QDialog::Accepted &&
	   !fileDialog.selectedFiles().isEmpty()) {
		filename = fileDialog.selectedFiles().first().trimmed();
		selectedNameFilter = fileDialog.selectedNameFilter();
	}
#else
	if(selectedFilter) {
		selectedNameFilter = *selectedFilter;
	}

	{
		QString dir =
			lastPath.has_value() ? lastPath.value() : getLastPath(type, ext);

		QFileDialog::Options options;
		if(!confirmOverwrite) {
			options.setFlag(QFileDialog::DontConfirmOverwrite);
		}

		filename =
			QFileDialog::getSaveFileName(
				parentWidget(), title, dir, filters.join(QStringLiteral(";;")),
				&selectedNameFilter, options)
				.trimmed();
	}
#endif

	if(filename.isEmpty()) {
		return QString{};
	}

	// We're neither allowed to edit the chosen file name on Android, nor does
	// the URI necessarily contain a sensible extension to begin with. So we
	// just live with the user providing a bogus or missing extension.
#ifndef Q_OS_ANDROID
	bool emptySuffix = QFileInfo{filename}.completeSuffix().isEmpty();
	if(emptySuffix) {
		filename += guessExtension(selectedNameFilter, ext);
	}
#endif

#ifdef Q_OS_ANDROID
	setLastPath(type, initialFilename);
	if(outIntendedName) {
		*outIntendedName = initialFilename;
	}
#else
	setLastPath(type, filename);
	if(selectedFilter) {
		*selectedFilter = selectedNameFilter;
	}
	if(outIntendedName) {
		*outIntendedName = filename;
	}
#endif

	return filename;
}

void FileWrangler::showOpenFileContentDialog(
	const QString &title, LastPath type, const QStringList &filters,
	const OpenFn &fileOpenCompleted) const
{
	QString nameFilter = getEffectiveFilter(filters);
#ifdef __EMSCRIPTEN__
	Q_UNUSED(title);
	Q_UNUSED(type);
	QFileDialog::getOpenFileContent(
		nameFilter,
		[fileOpenCompleted](
			const QString &fileName, const QByteArray &fileContent) {
			if(!fileName.isEmpty() || !fileContent.isEmpty()) {
				fileOpenCompleted(fileName, fileContent);
			}
		});
#elif defined(Q_OS_ANDROID)
	// QFileDialog to open files just doesn't work in Android, it doesn't emit
	// the signals it's supposed to and trying to read selected files crashes.
	QString fileName = QFileDialog::getOpenFileName(
		parentWidget(), title, getLastPath(type), nameFilter);
	if(!fileName.isEmpty()) {
		updateLastPath(type, fileName);
		fileOpenCompleted(fileName);
	}
#else
	QFileDialog *dialog =
		new QFileDialog(parentWidget(), title, getLastPath(type), nameFilter);
	dialog->setAttribute(Qt::WA_DeleteOnClose);
	dialog->setWindowModality(Qt::WindowModal);
	dialog->setFileMode(QFileDialog::ExistingFile);

	std::function<void(const QString &)> fileSelected =
		[=](const QString &fileName) {
			if(!fileName.isNull()) {
				updateLastPath(type, fileName);
				fileOpenCompleted(fileName);
			}
		};
	connect(dialog, &QFileDialog::fileSelected, parentWidget(), fileSelected);

	dialog->show();
#endif
}

QString FileWrangler::getEffectiveFilter(const QStringList &filters)
{
#ifdef Q_OS_ANDROID
	// Name filters don't work properly on Android. They are supposed to end up
	// being mapped to MIME types internally, but that doesn't seem to actually
	// work at all, causing random types to just inexplicably get grayed out or
	// hidden altogether. So we just don't pass any filters.
	Q_UNUSED(filters);
	return QString();
#else
	return filters.join(QStringLiteral(";;"));
#endif
}

#ifdef __EMSCRIPTEN__
QString FileWrangler::getDownloadNameOrAutoTitle(Document *doc)
{
	QString name = doc->downloadName();
	if(name.isEmpty()) {
		return getAutoTitle(doc);
	} else {
		return name;
	}
}

void FileWrangler::withFileTypeDialog(
	const QString &name, const QStringList &formats, const QString &extension,
	QObject *context,
	const std::function<void(const QString &, const QString &)> fn) const
{
	QString selectedFormat;
	if(!extension.isEmpty()) {
		updateSelectedFilter(selectedFormat, formats, extension);
	}

	dialogs::FileTypeDialog *nameAndTypeDialog = new dialogs::FileTypeDialog(
		name, formats, selectedFormat, parentWidget());
	nameAndTypeDialog->setAttribute(Qt::WA_DeleteOnClose);
	connect(
		nameAndTypeDialog, &dialogs::FileTypeDialog::accepted, context,
		[nameAndTypeDialog, fn] {
			QString name = nameAndTypeDialog->name();
			if(!name.isEmpty()) {
				fn(name, nameAndTypeDialog->type());
			}
		});
	nameAndTypeDialog->show();
}
#endif

QString FileWrangler::getAutoTitle(Document *doc)
{
	QDateTime now = QDateTime::currentDateTime();
	QString sessionTitle;
	if(doc) {
		sessionTitle = doc->lastSessionTitle();
		if(!sessionTitle.isEmpty()) {
			// Turn all whitespace and dashes into underscores.
			sessionTitle.replace(
				QRegularExpression(QStringLiteral("[\\s\\-]+")),
				QStringLiteral("_"));
			// Remove all non-letter, non-digit, non-underscores according to
			// Unicode rules, i.e. not just ASCII letters/digits.
			sessionTitle.remove(QRegularExpression(
				QStringLiteral("\\W"),
				QRegularExpression::UseUnicodePropertiesOption));
			// Strip underscores from the start and end.
			sessionTitle.remove(
				QRegularExpression(QStringLiteral("\\A_+|_+\\z")));
			// Collapse multiple underscores into a single one.
			sessionTitle.replace(
				QRegularExpression(QStringLiteral("_{2,}")),
				QStringLiteral("_"));
		}
	}
	if(sessionTitle.isEmpty()) {
		sessionTitle = tr("Untitled");
	}

	QString autoTitle;
	QString tpl = dpAppConfig()->getDefaultSaveFileNameTemplate().trimmed();
	int len = tpl.length();
	for(int i = 0; i < len; ++i) {
		QChar c = tpl[i];
		if(c == QChar('%') && i < len - 1) {
			QChar t = tpl[++i];
			if(t == QChar('Y')) {
				autoTitle.append(now.toString(QStringLiteral("yyyy")));
			} else if(t == QChar('m')) {
				autoTitle.append(now.toString(QStringLiteral("MM")));
			} else if(t == QChar('d')) {
				autoTitle.append(now.toString(QStringLiteral("dd")));
			} else if(t == QChar('H')) {
				autoTitle.append(now.toString(QStringLiteral("hh")));
			} else if(t == QChar('M')) {
				autoTitle.append(now.toString(QStringLiteral("mm")));
			} else if(t == QChar('S')) {
				autoTitle.append(now.toString(QStringLiteral("ss")));
			} else if(t == QChar('T')) {
				autoTitle.append(sessionTitle);
			} else {
				autoTitle.append(c);
				autoTitle.append(t);
			}
		} else {
			autoTitle.append(c);
		}
	}

	if(autoTitle.isEmpty()) {
		autoTitle = now.toString(QStringLiteral("yyyyMMdd")) +
					QStringLiteral("_") + sessionTitle;
	}

	return autoTitle;
}

QWidget *FileWrangler::parentWidget() const
{
	return qobject_cast<QWidget *>(parent());
}

QTemporaryFile *FileWrangler::writeToTemporaryFile(
	const QByteArray &fileContent, QString &outError)
{
	QTemporaryFile *tempFile = new QTemporaryFile;
	bool tempFileOk = tempFile->open() &&
					  tempFile->write(fileContent) == fileContent.size() &&
					  tempFile->flush();
	if(tempFileOk) {
		tempFile->close();
		return tempFile;
	} else {
		outError = tempFile->errorString();
		delete tempFile;
		return nullptr;
	}
}
