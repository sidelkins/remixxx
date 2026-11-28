// [AI-generated text: the comments and user-visible texts in this file were written by Claude Code.]

#include "preferences/dialog/dlgprefstems.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSpinBox>
#include <QThread>
#include <QUrl>
#include <QVBoxLayout>

#include "library/library.h"
#include "moc_dlgprefstems.cpp"
#include "stems/stemcache.h"
#include "stems/stemseparationmanager.h"

using mixxx::stems::StemCache;
using mixxx::stems::StemSeparationPreset;
using mixxx::stems::StemSeparationSettings;

namespace {

QString presetDescription(StemSeparationPreset preset) {
    switch (preset) {
    case StemSeparationPreset::Fast:
        return QObject::tr(
                "Shortest separation time. Needs about 650 MB of memory while "
                "separating.");
    case StemSeparationPreset::Balanced:
        return QObject::tr(
                "Slightly cleaner stems, about 20% slower than Fast. Needs about "
                "650 MB of memory while separating.");
    case StemSeparationPreset::Best:
        return QObject::tr(
                "Uses the full HTDemucs model. About 50% slower than Balanced "
                "and needs about 2 GB of memory while separating: for computers "
                "with 16 GB of memory or more.");
    }
    return QString();
}

} // anonymous namespace

DlgPrefStems::DlgPrefStems(QWidget* pParent,
        UserSettingsPointer pConfig,
        std::shared_ptr<Library> pLibrary)
        : DlgPreferencePage(pParent),
          m_pConfig(std::move(pConfig)),
          m_pLibrary(std::move(pLibrary)) {
    auto* pLayout = new QVBoxLayout(this);

    auto* pIntro = new QLabel(tr(
            "Mixxx can split any track into drums, bass, vocals and other "
            "instruments, and play the result in a stem deck. Choose \"Analyze > "
            "Generate Stems\" in the track context menu. Separation runs in the "
            "background, the stems are used the next time the track is loaded."));
    pIntro->setWordWrap(true);
    pLayout->addWidget(pIntro);

    auto* pPlaybackBox = new QGroupBox(tr("Playback"));
    auto* pPlaybackLayout = new QVBoxLayout(pPlaybackBox);
    m_pPlaybackEnabled = new QCheckBox(tr("Play generated stems in stem decks"));
    m_pPlaybackEnabled->setToolTip(tr(
            "When disabled, decks play the original file even if stems have "
            "been generated."));
    pPlaybackLayout->addWidget(m_pPlaybackEnabled);
    pLayout->addWidget(pPlaybackBox);

    auto* pSeparationBox = new QGroupBox(tr("Separation"));
    auto* pForm = new QFormLayout(pSeparationBox);
    m_pPreset = new QComboBox();
    m_pPreset->addItem(tr("Fast"), static_cast<int>(StemSeparationPreset::Fast));
    m_pPreset->addItem(tr("Balanced"), static_cast<int>(StemSeparationPreset::Balanced));
    m_pPreset->addItem(tr("Best quality"), static_cast<int>(StemSeparationPreset::Best));
    pForm->addRow(tr("Quality"), m_pPreset);
    m_pPresetDescription = new QLabel();
    m_pPresetDescription->setWordWrap(true);
    pForm->addRow(QString(), m_pPresetDescription);

    m_pThreads = new QSpinBox();
    m_pThreads->setRange(0, QThread::idealThreadCount());
    m_pThreads->setSpecialValueText(tr("Automatic (all cores but one)"));
    m_pThreads->setToolTip(tr(
            "CPU cores used for separating. Fewer cores keep the computer more "
            "responsive while separating, but take longer."));
    pForm->addRow(tr("CPU cores"), m_pThreads);

    auto* pModelRow = new QHBoxLayout();
    m_pModelDirectory = new QLineEdit();
    auto* pBrowse = new QPushButton(tr("Browse..."));
    pModelRow->addWidget(m_pModelDirectory);
    pModelRow->addWidget(pBrowse);
    pForm->addRow(tr("Model folder"), pModelRow);
    m_pModelStatus = new QLabel();
    m_pModelStatus->setWordWrap(true);
    m_pModelStatus->setTextInteractionFlags(Qt::TextSelectableByMouse);
    pForm->addRow(QString(), m_pModelStatus);
    pLayout->addWidget(pSeparationBox);

    auto* pCacheBox = new QGroupBox(tr("Generated stems"));
    auto* pCacheLayout = new QHBoxLayout(pCacheBox);
    m_pCacheStatus = new QLabel();
    m_pCacheStatus->setWordWrap(true);
    auto* pOpenCache = new QPushButton(tr("Open Folder"));
    auto* pClearCache = new QPushButton(tr("Delete All"));
    pCacheLayout->addWidget(m_pCacheStatus, 1);
    pCacheLayout->addWidget(pOpenCache);
    pCacheLayout->addWidget(pClearCache);
    pLayout->addWidget(pCacheBox);
    pLayout->addStretch();

    connect(m_pPreset,
            &QComboBox::currentIndexChanged,
            this,
            &DlgPrefStems::updateStatus);
    connect(m_pModelDirectory, &QLineEdit::textChanged, this, &DlgPrefStems::updateStatus);
    connect(pBrowse, &QPushButton::clicked, this, &DlgPrefStems::slotBrowseModelDirectory);
    connect(pOpenCache, &QPushButton::clicked, this, &DlgPrefStems::slotOpenCacheDirectory);
    connect(pClearCache, &QPushButton::clicked, this, &DlgPrefStems::slotClearCache);

    setScrollSafeGuardForAllInputWidgets(this);
    slotUpdate();
}

void DlgPrefStems::slotUpdate() {
    m_pPlaybackEnabled->setChecked(
            m_pConfig->getValue(StemSeparationSettings::kPlaybackEnabled, true));
    m_pPreset->setCurrentIndex(m_pPreset->findData(
            static_cast<int>(StemSeparationSettings::preset(m_pConfig))));
    m_pThreads->setValue(m_pConfig->getValue(StemSeparationSettings::kThreads, 0));
    m_pModelDirectory->setText(QDir::toNativeSeparators(
            StemSeparationSettings::modelDirectory(m_pConfig)));
    updateStatus();
}

void DlgPrefStems::slotApply() {
    m_pConfig->setValue(StemSeparationSettings::kPlaybackEnabled,
            m_pPlaybackEnabled->isChecked());
    m_pConfig->setValue(StemSeparationSettings::kPreset, m_pPreset->currentData().toInt());
    m_pConfig->setValue(StemSeparationSettings::kThreads, m_pThreads->value());
    m_pConfig->setValue(StemSeparationSettings::kModelDirectory,
            QDir::fromNativeSeparators(m_pModelDirectory->text()));
    if (m_pLibrary && m_pLibrary->stemSeparationManager()) {
        m_pLibrary->stemSeparationManager()->reloadSettings();
    }
}

void DlgPrefStems::slotResetToDefaults() {
    m_pPlaybackEnabled->setChecked(true);
    m_pPreset->setCurrentIndex(m_pPreset->findData(static_cast<int>(StemSeparationPreset::Fast)));
    m_pThreads->setValue(0);
    m_pModelDirectory->setText(QDir::toNativeSeparators(
            QDir(m_pConfig->getSettingsPath()).filePath(QStringLiteral("models/stems"))));
}

void DlgPrefStems::slotShow() {
    updateStatus();
}

void DlgPrefStems::slotBrowseModelDirectory() {
    const QString dir = QFileDialog::getExistingDirectory(
            this, tr("Choose the stem separation model folder"), m_pModelDirectory->text());
    if (!dir.isEmpty()) {
        m_pModelDirectory->setText(QDir::toNativeSeparators(dir));
    }
}

void DlgPrefStems::slotOpenCacheDirectory() {
    const QString dir = StemSeparationSettings::cacheDirectory(m_pConfig);
    QDir().mkpath(dir);
    QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

void DlgPrefStems::slotClearCache() {
    if (QMessageBox::question(this,
                tr("Delete generated stems"),
                tr("Delete the stems generated for all tracks? Tracks loaded in a "
                   "deck keep playing their stems until they are unloaded.")) !=
            QMessageBox::Yes) {
        return;
    }
    QDirIterator it(StemSeparationSettings::cacheDirectory(m_pConfig),
            {QStringLiteral("*.stem.mp4"), QStringLiteral("*.stem.mp4.part")},
            QDir::Files);
    while (it.hasNext()) {
        QFile::remove(it.next());
    }
    StemCache::rescan();
    if (m_pLibrary && m_pLibrary->stemSeparationManager()) {
        m_pLibrary->stemSeparationManager()->reloadSettings(); // refreshes the icons
    }
    updateStatus();
}

void DlgPrefStems::updateStatus() {
    const auto preset = static_cast<StemSeparationPreset>(m_pPreset->currentData().toInt());
    m_pPresetDescription->setText(presetDescription(preset));

    const QString modelFile = QDir(QDir::fromNativeSeparators(m_pModelDirectory->text()))
                                      .filePath(StemSeparationSettings::modelFileName(preset));
    if (QFileInfo::exists(modelFile)) {
        m_pModelStatus->setText(tr("Model found: %1")
                        .arg(QDir::toNativeSeparators(modelFile)));
    } else {
        m_pModelStatus->setText(
                kWarningIconHtmlString +
                tr("Model missing: %1<br>Create it with "
                   "<code>tools/stems/export_htdemucs.py</code> from the Mixxx "
                   "source code and copy it into this folder.")
                        .arg(QDir::toNativeSeparators(modelFile).toHtmlEscaped()));
    }

    qint64 bytes = 0;
    int count = 0;
    QDirIterator it(StemSeparationSettings::cacheDirectory(m_pConfig),
            {QStringLiteral("*.stem.mp4")},
            QDir::Files);
    while (it.hasNext()) {
        bytes += it.nextFileInfo().size();
        ++count;
    }
    m_pCacheStatus->setText(tr("%n track(s), %1 MB", nullptr, count)
                    .arg(bytes / (1024 * 1024)));
}

// [End of AI-generated text.]
