// [AI-generated text: the comments in this file were written by Claude Code.]

#include "stems/stemcache.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QMutex>
#include <QObject>
#include <QSet>
#include <atomic>

#include "track/steminfoimporter.h"
#include "track/track.h"

namespace mixxx {
namespace stems {

namespace {

QMutex s_mutex;
QString s_directory;
std::atomic<bool> s_playbackEnabled{true};
// Keys of the usable stem files in s_directory, valid if s_scanned.
QSet<QString> s_readyKeys;
QSet<QString> s_pendingKeys;
bool s_scanned = false;

const QString kSuffix = QStringLiteral(".stem.mp4");

// Requires s_mutex.
void scanLocked() {
    if (s_scanned) {
        return;
    }
    s_scanned = true;
    s_readyKeys.clear();
    if (s_directory.isEmpty()) {
        return;
    }
    const auto files = QDir(s_directory).entryInfoList({QStringLiteral("*") + kSuffix}, QDir::Files);
    for (const auto& fileInfo : files) {
        // Files written before the stem manifest was added are not playable
        // as stems: treat them as missing, so they get generated again.
        if (StemInfoImporter::hasStemAtom(fileInfo.filePath())) {
            s_readyKeys.insert(fileInfo.fileName().chopped(kSuffix.size()));
        }
    }
}

// Same defaults as StemInfoImporter, in the order HTDemucs outputs the stems.
const QColor kColors[] = {
        QColor(0x00, 0x9E, 0x73),
        QColor(0xD5, 0x5E, 0x00),
        QColor(0xCC, 0x79, 0xA7),
        QColor(0x56, 0xB4, 0xE9),
};

} // anonymous namespace

QString StemCache::defaultDirectory(const QString& settingsPath) {
    return QDir(settingsPath).filePath(QStringLiteral("stems"));
}

void StemCache::setDirectory(const QString& directory) {
    QMutexLocker locker(&s_mutex);
    if (s_directory != directory) {
        s_directory = directory;
        s_scanned = false;
    }
}

QString StemCache::directory() {
    QMutexLocker locker(&s_mutex);
    return s_directory;
}

void StemCache::setPlaybackEnabled(bool enabled) {
    s_playbackEnabled.store(enabled);
}

bool StemCache::isPlaybackEnabled() {
    return s_playbackEnabled.load();
}

QString StemCache::fileNameForTrack(const TrackPointer& pTrack) {
    const QString dir = directory();
    if (!pTrack || dir.isEmpty()) {
        return QString();
    }
    return QDir(dir).filePath(keyForLocation(pTrack->getFileInfo().location()) + kSuffix);
}

QString StemCache::keyForLocation(const QString& location) {
    // Only the path: the file's size and modification time change whenever
    // Mixxx writes tags into it. A replaced file is detected by its duration
    // when the stems are opened (SoundSourceProxy).
    return QString::fromLatin1(
            QCryptographicHash::hash(location.toUtf8(), QCryptographicHash::Sha1).toHex());
}

StemCache::Status StemCache::status(const QString& location) {
    if (location.isEmpty()) {
        return Status::None;
    }
    const QString key = keyForLocation(location);
    QMutexLocker locker(&s_mutex);
    if (s_pendingKeys.contains(key)) {
        return Status::Pending;
    }
    scanLocked();
    return s_readyKeys.contains(key) ? Status::Ready : Status::None;
}

void StemCache::setPending(const QString& location, bool pending) {
    const QString key = keyForLocation(location);
    QMutexLocker locker(&s_mutex);
    if (pending) {
        s_pendingKeys.insert(key);
    } else {
        s_pendingKeys.remove(key);
    }
}

void StemCache::setReady(const QString& location, bool ready) {
    const QString key = keyForLocation(location);
    QMutexLocker locker(&s_mutex);
    scanLocked();
    if (ready) {
        s_readyKeys.insert(key);
    } else {
        s_readyKeys.remove(key);
    }
}

void StemCache::rescan() {
    QMutexLocker locker(&s_mutex);
    s_scanned = false;
}

QString StemCache::existingFileForTrack(const TrackPointer& pTrack) {
    if (!canGenerateFor(pTrack)) {
        return QString();
    }
    const QString fileName = fileNameForTrack(pTrack);
    if (fileName.isEmpty() || !QFileInfo::exists(fileName)) {
        return QString();
    }
    return fileName;
}

bool StemCache::canGenerateFor(const TrackPointer& pTrack) {
    // Stem files have their own stems.
    return pTrack && !StemInfoImporter::maybeStemFile(pTrack->getLocation());
}

QList<StemInfo> StemCache::stemInfos() {
    return {
            StemInfo(QObject::tr("Drums"), kColors[0]),
            StemInfo(QObject::tr("Bass"), kColors[1]),
            StemInfo(QObject::tr("Other"), kColors[2]),
            StemInfo(QObject::tr("Vocals"), kColors[3]),
    };
}

} // namespace stems
} // namespace mixxx

// [End of AI-generated text.]
