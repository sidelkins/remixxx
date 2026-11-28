// [AI-generated text: the comments in this file were written by Claude Code.]

#include "stems/stemseparationmanager.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <algorithm>

#include "control/controlobject.h"
#include "control/controlpushbutton.h"
#include "library/trackcollectionmanager.h"
#include "mixer/playerinfo.h"
#include "moc_stemseparationmanager.cpp"
#include "stems/stemcache.h"
#include "stems/stemmodel.h"
#include "stems/stemseparator.h"
#include "track/track.h"
#include "util/logger.h"

namespace mixxx {
namespace stems {

namespace {

const Logger kLogger("StemSeparationManager");

// Emit progress at most this often.
constexpr qint64 kProgressIntervalMs = 500;

} // anonymous namespace

const QString StemSeparationSettings::kGroup = QStringLiteral("[Stem Separation]");
const ConfigKey StemSeparationSettings::kPlaybackEnabled(kGroup, QStringLiteral("PlaybackEnabled"));
const ConfigKey StemSeparationSettings::kPreset(kGroup, QStringLiteral("Preset"));
const ConfigKey StemSeparationSettings::kThreads(kGroup, QStringLiteral("Threads"));
const ConfigKey StemSeparationSettings::kModelDirectory(kGroup, QStringLiteral("ModelDirectory"));
const ConfigKey StemSeparationSettings::kCacheDirectory(kGroup, QStringLiteral("CacheDirectory"));

QString StemSeparationSettings::modelDirectory(const UserSettingsPointer& pConfig) {
    const QString dir = pConfig->getValueString(kModelDirectory);
    return dir.isEmpty()
            ? QDir(pConfig->getSettingsPath()).filePath(QStringLiteral("models/stems"))
            : dir;
}

QString StemSeparationSettings::cacheDirectory(const UserSettingsPointer& pConfig) {
    const QString dir = pConfig->getValueString(kCacheDirectory);
    return dir.isEmpty() ? StemCache::defaultDirectory(pConfig->getSettingsPath()) : dir;
}

StemSeparationPreset StemSeparationSettings::preset(const UserSettingsPointer& pConfig) {
    const int value = pConfig->getValue(kPreset, static_cast<int>(StemSeparationPreset::Fast));
    return static_cast<StemSeparationPreset>(std::clamp(value,
            static_cast<int>(StemSeparationPreset::Fast),
            static_cast<int>(StemSeparationPreset::Best)));
}

int StemSeparationSettings::threadCount(const UserSettingsPointer& pConfig) {
    const int value = pConfig->getValue(kThreads, 0);
    if (value > 0) {
        return value;
    }
    // Leave one core for the audio engine and the GUI.
    return std::max(1, QThread::idealThreadCount() - 1);
}

QString StemSeparationSettings::modelFileName(StemSeparationPreset preset) {
    switch (preset) {
    case StemSeparationPreset::Fast:
    case StemSeparationPreset::Balanced:
        return QStringLiteral("htdemucs-3.9s-int8.onnx");
    case StemSeparationPreset::Best:
        return QStringLiteral("htdemucs-7.8s.onnx");
    }
    return QString();
}

QString StemSeparationSettings::modelPath(const UserSettingsPointer& pConfig) {
    return QDir(modelDirectory(pConfig)).filePath(modelFileName(preset(pConfig)));
}

double StemSeparationSettings::overlap(StemSeparationPreset preset) {
    return preset == StemSeparationPreset::Fast ? 0.1 : 0.25;
}

StemSeparationManager::StemSeparationManager(UserSettingsPointer pConfig,
        TrackCollectionManager* pTrackCollectionManager,
        QObject* pParent)
        : QObject(pParent),
          m_pConfig(std::move(pConfig)),
          m_pTrackCollectionManager(pTrackCollectionManager),
          m_pProgressControl(std::make_unique<ControlObject>(
                  ConfigKey(StemSeparationSettings::kGroup, QStringLiteral("progress")))),
          m_pQueuedControl(std::make_unique<ControlObject>(
                  ConfigKey(StemSeparationSettings::kGroup, QStringLiteral("queued")))),
          m_pThread(QThread::create([this] { run(); })) {
    m_pProgressControl->setReadOnly();
    m_pQueuedControl->setReadOnly();
    m_pProgressControl->forceSet(-1.0);
    connect(this,
            &StemSeparationManager::progress,
            this,
            [this](TrackPointer, double value, int queued) {
                m_pProgressControl->forceSet(value);
                m_pQueuedControl->forceSet(queued);
            });
    connect(this,
            &StemSeparationManager::finished,
            this,
            [this](TrackPointer, bool, const QString&) {
                const int queued = queuedCount();
                m_pQueuedControl->forceSet(queued);
                if (queued == 0) {
                    m_pProgressControl->forceSet(-1.0);
                }
                emit statusChanged();
            });

    // Deck controls. Created for the 4 decks skins and controllers commonly
    // address; more decks can be added here if needed.
    for (int deck = 1; deck <= 4; ++deck) {
        DeckControls controls;
        controls.group = QStringLiteral("[Channel%1]").arg(deck);
        controls.pGenerate = std::make_unique<ControlPushButton>(
                ConfigKey(controls.group, QStringLiteral("stems_generate")));
        controls.pStatus = std::make_unique<ControlObject>(
                ConfigKey(controls.group, QStringLiteral("stems_status")));
        controls.pStatus->setReadOnly();
        connect(controls.pGenerate.get(),
                &ControlObject::valueChanged,
                this,
                &StemSeparationManager::slotGenerate);
        m_deckControls.push_back(std::move(controls));
    }
    connect(&PlayerInfo::instance(),
            &PlayerInfo::trackChanged,
            this,
            &StemSeparationManager::updateDeckStatus);
    connect(this,
            &StemSeparationManager::statusChanged,
            this,
            &StemSeparationManager::updateDeckStatus);

    reloadSettings();
    m_pThread->setObjectName(QStringLiteral("StemSeparation"));
    m_pThread->start(QThread::LowestPriority);
}

StemSeparationManager::~StemSeparationManager() {
    {
        QMutexLocker locker(&m_mutex);
        m_stopping = true;
        m_queue.clear();
        m_queueNotEmpty.wakeAll();
    }
    m_pThread->wait();
    delete m_pThread;
}

void StemSeparationManager::reloadSettings() {
    StemCache::setDirectory(StemSeparationSettings::cacheDirectory(m_pConfig));
    StemCache::setPlaybackEnabled(
            m_pConfig->getValue(StemSeparationSettings::kPlaybackEnabled, true));
    emit statusChanged();
}

void StemSeparationManager::separate(const TrackIdList& trackIds) {
    QList<TrackPointer> tracks;
    for (const auto& trackId : trackIds) {
        TrackPointer pTrack = m_pTrackCollectionManager->getTrackById(trackId);
        if (pTrack) {
            tracks.append(pTrack);
        }
    }
    separate(tracks);
}

void StemSeparationManager::separate(const QList<TrackPointer>& tracks) {
    {
        QMutexLocker locker(&m_mutex);
        for (const auto& pTrack : tracks) {
            if (!StemCache::canGenerateFor(pTrack) || pTrack->getId() == m_currentTrackId) {
                continue;
            }
            const bool queued = std::any_of(m_queue.cbegin(), m_queue.cend(), [&](const auto& p) {
                return p->getId() == pTrack->getId();
            });
            if (!queued) {
                m_queue.enqueue(pTrack);
                StemCache::setPending(pTrack->getLocation(), true);
            }
        }
        m_pQueuedControl->forceSet(static_cast<double>(m_queue.size()));
        m_queueNotEmpty.wakeAll();
    }
    emit statusChanged();
}

void StemSeparationManager::cancelAll() {
    {
        QMutexLocker locker(&m_mutex);
        for (const auto& pTrack : std::as_const(m_queue)) {
            StemCache::setPending(pTrack->getLocation(), false);
        }
        m_queue.clear();
        m_cancelCurrent = true;
    }
    emit statusChanged();
}

int StemSeparationManager::queuedCount() const {
    QMutexLocker locker(&m_mutex);
    return static_cast<int>(m_queue.size());
}

void StemSeparationManager::slotGenerate(double value) {
    if (value <= 0) {
        return; // button released
    }
    const auto* pControl = qobject_cast<ControlObject*>(sender());
    for (const auto& controls : m_deckControls) {
        if (controls.pGenerate.get() != pControl) {
            continue;
        }
        TrackPointer pTrack = PlayerInfo::instance().getTrackInfo(controls.group);
        if (!pTrack) {
            return;
        }
        if (!QFileInfo::exists(StemSeparationSettings::modelPath(m_pConfig))) {
            emit finished(pTrack,
                    false,
                    tr("The stem separation model is missing. See "
                       "Preferences > Stem Separation."));
            return;
        }
        separate(QList<TrackPointer>{pTrack});
        return;
    }
}

void StemSeparationManager::updateDeckStatus() {
    for (const auto& controls : m_deckControls) {
        const TrackPointer pTrack = PlayerInfo::instance().getTrackInfo(controls.group);
        double status = 0;
        if (pTrack) {
            switch (StemCache::status(pTrack->getLocation())) {
            case StemCache::Status::Pending:
                status = 1;
                break;
            case StemCache::Status::Ready:
                status = 2;
                break;
            case StemCache::Status::None:
                // Stem files have stems of their own.
                status = pTrack->hasStem() ? 2 : 0;
                break;
            }
        }
        controls.pStatus->forceSet(status);
    }
}

void StemSeparationManager::run() {
    std::unique_ptr<StemModel> pModel;
    QString loadedModelFile;
    int loadedThreads = 0;

    while (true) {
        TrackPointer pTrack;
        int remaining = 0;
        {
            QMutexLocker locker(&m_mutex);
            m_currentTrackId = TrackId();
            if (m_queue.isEmpty() && !m_stopping) {
                // Release the model's memory while idle.
                locker.unlock();
                pModel.reset();
                loadedModelFile.clear();
                locker.relock();
            }
            while (m_queue.isEmpty() && !m_stopping) {
                m_queueNotEmpty.wait(&m_mutex);
            }
            if (m_stopping) {
                return;
            }
            pTrack = m_queue.dequeue();
            m_currentTrackId = pTrack->getId();
            remaining = static_cast<int>(m_queue.size());
            m_cancelCurrent = false;
        }
        const QString location = pTrack->getLocation();
        auto done = [&](bool success, const QString& message) {
            if (!success && !message.isEmpty()) {
                kLogger.warning() << "Separating" << location << "failed:" << message;
            }
            StemCache::setPending(location, false);
            if (success) {
                StemCache::setReady(location, true);
            }
            emit finished(pTrack, success, message);
        };

        const StemSeparationPreset preset = StemSeparationSettings::preset(m_pConfig);
        const int threads = StemSeparationSettings::threadCount(m_pConfig);
        const QString modelFile = StemSeparationSettings::modelPath(m_pConfig);
        if (!pModel || loadedModelFile != modelFile || loadedThreads != threads) {
            pModel.reset();
            if (!QFileInfo::exists(modelFile)) {
                done(false,
                        tr("The stem separation model %1 is missing. See "
                           "Preferences > Stem Separation.")
                                .arg(QDir::toNativeSeparators(modelFile)));
                continue;
            }
            QString error;
            pModel = StemModel::load(modelFile, threads, &error);
            if (!pModel) {
                done(false, error);
                continue;
            }
            loadedModelFile = modelFile;
            loadedThreads = threads;
        }

        const QString outputFile = StemCache::fileNameForTrack(pTrack);
        if (outputFile.isEmpty()) {
            done(false, tr("No stem cache directory configured"));
            continue;
        }
        QDir().mkpath(QFileInfo(outputFile).absolutePath());
        // Write to a temporary file first, so that a deck never opens a
        // half-written stem file.
        const QString partFile = outputFile + QStringLiteral(".part");

        kLogger.info() << "Separating" << location << "with" << modelFile;
        QElapsedTimer timer;
        timer.start();
        QElapsedTimer progressTimer;
        progressTimer.start();
        emit progress(pTrack, 0.0, remaining);
        StemSeparator separator(pModel.get(), StemSeparationSettings::overlap(preset));
        const bool ok = separator.separate(pTrack, partFile, [&](double value) {
            if (progressTimer.elapsed() >= kProgressIntervalMs) {
                progressTimer.restart();
                emit progress(pTrack, value, queuedCount());
            }
            return !m_cancelCurrent && !m_stopping;
        });
        if (!ok) {
            QFile::remove(partFile);
            // An empty message means cancelled, which is not an error.
            done(false, m_cancelCurrent || m_stopping ? QString() : separator.errorString());
            continue;
        }
        QFile::remove(outputFile);
        if (!QFile::rename(partFile, outputFile)) {
            QFile::remove(partFile);
            done(false, tr("Failed to store the stems"));
            continue;
        }
        kLogger.info() << "Separated" << location << "in" << timer.elapsed() / 1000.0 << "s";
        done(true, QString());
    }
}

} // namespace stems
} // namespace mixxx

// [End of AI-generated text.]
